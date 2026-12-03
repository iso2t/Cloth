// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/objects/Ownership.rst
// See Documentation/language/objects/States.rst

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <ast/decl/class_declaration.hpp>
#include <ast/decl/declarations.hpp>
#include <ast/decl/enum_declaration.hpp>
#include <ast/decl/state_declaration.hpp>
#include <ast/expr/class_expression.hpp>
#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/member_call_expression.hpp>
#include <ast/expr/provider_expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <ast/stmt/do_while_statement.hpp>
#include <ast/stmt/for_statement.hpp>
#include <ast/stmt/loop_control.hpp>
#include <ast/stmt/statement.hpp>
#include <ast/stmt/statements.hpp>
#include <ast/stmt/while_statement.hpp>
#include <diagnostics.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/symbol_table.hpp>
#include <token/token.hpp>

namespace cloth::semantic {
namespace {

using Identity = std::size_t;

// Identity zero denotes a value without a tracked object.
enum class Presence { Unknown, Present, Absent };

struct FieldOwner {
	Identity identity                             = 0;
	bool     directSelf                           = false;
	bool     operator==(const FieldOwner &) const = default;
};

struct Handle {
	Identity identity                         = 0;
	Presence presence                         = Presence::Unknown;
	// The owner of a field place, or the owner designated by a pointer to that field.
	FieldOwner field                            = {};
	bool     operator==(const Handle &) const = default;
};

using Values = std::vector<Handle>;
enum class Lifetime { Unknown, Live, Dead, Destroying };

struct Inactive {
	bool operator==(const Inactive &) const = default;
};

struct Activation {
	const Symbol *selection;
	ResolvedType  host;
	bool          directOnly                           = false;
	bool          operator==(const Activation &) const = default;
};

using Membership = std::variant<std::monostate, Inactive, Activation>;

struct ActiveStates {
	// Fresh objects have a closed set. On an incoming parameter, unlisted states are unknown.
	bool                                 closed = false;
	std::map<const Symbol *, Membership> members;
	bool                                 operator==(const ActiveStates &) const = default;

	Membership membership (const Symbol *state) const {
		const auto found = members.find(state);
		return found != members.end() ? found->second : closed ? Membership{ Inactive{} } : Membership{};
	}

	void set (const Symbol *state, Membership fact) {
		if (closed ? std::holds_alternative<Inactive>(fact) : std::holds_alternative<std::monostate>(fact))
			members.erase(state);
		else
			members.insert_or_assign(state, std::move(fact));
	}
};

struct Ownership {
	Identity          list;
	const Expression *acquiredAt;
	bool              operator==(const Ownership &) const = default;
};

struct ObjectFacts {
	Lifetime                 lifetime = Lifetime::Unknown;
	std::set<const Token *>  deletions;
	ActiveStates             active;
	std::optional<Ownership> ownership;
	const Symbol            *allocation                            = nullptr;
	bool                     operator==(const ObjectFacts &) const = default;
};

struct Path {
	std::map<const Token *, Handle> bindings;
	std::map<Identity, ObjectFacts> objects;
	// An absent order means the entries are unknown. An empty order proves the list is empty.
	std::map<Identity, std::vector<Identity>> entries;
	Values                                    values;
	bool                                      reachable = true;
};

using OptionalPath = std::optional<Path>;

struct Branches {
	OptionalPath yes, no;
};

struct LoopPaths {
	OptionalPath breaks, continues;
};

struct StorageOwner {
	const Expression *receiver = nullptr;
	bool              implicit = false;
};

const ObjectFacts &object (const Identity identity, const Path &path) {
	static const ObjectFacts OF_UNKNOWN;
	const auto               it_entry = path.objects.find(identity);
	return it_entry == path.objects.end() ? OF_UNKNOWN : it_entry->second;
}

ObjectFacts common (const ObjectFacts &left, const ObjectFacts &right) {
	ObjectFacts of_result;
	if (left.lifetime == right.lifetime) of_result.lifetime = left.lifetime;
	if (of_result.lifetime == Lifetime::Dead) {
		of_result.deletions = left.deletions;
		of_result.deletions.insert(right.deletions.begin(), right.deletions.end());
	}
	of_result.active.closed = left.active.closed && right.active.closed;
	for (const ActiveStates *side : { &left.active, &right.active }) {
		for (const Symbol *state : side->members | std::views::keys) {
			if (side == &right.active && left.active.members.contains(state)) continue;
			const Membership a = left.active.membership(state), b = right.active.membership(state);
			Membership       joined;
			if (a == b)
				joined = a;
			else if (const auto *first = std::get_if<Activation>(&a), *second = std::get_if<Activation>(&b);
			         first && second && first->selection == second->selection && first->host == second->host)
				joined =
				        Activation{ .selection = first->selection, .host = first->host, .directOnly = first->directOnly || second->directOnly };
			of_result.active.set(state, std::move(joined));
		}
	}
	if (left.ownership && right.ownership) {
		of_result.ownership =
		        Ownership{ .list       = left.ownership->list == right.ownership->list ? left.ownership->list : 0,
			           .acquiredAt = left.ownership->acquiredAt == right.ownership->acquiredAt ? left.ownership->acquiredAt : nullptr };
	}
	if (left.allocation == right.allocation) of_result.allocation = left.allocation;
	return of_result;
}

void unknownEffect (Path &path, bool mayChangeOwnership = true) {
	if (mayChangeOwnership) path.entries.clear();
	for (ObjectFacts &of_object : path.objects | std::views::values) {
		if (mayChangeOwnership) of_object.ownership.reset();
		of_object.active = {};
		if (of_object.lifetime == Lifetime::Live) of_object.lifetime = Lifetime::Unknown;
	}
}

enum class ListOperation { Append, Get, Remove, Clear, Size, Foreach };

struct OwningListMethods {
	const Symbol                           *owner;
	std::map<const Symbol *, ListOperation> operations;

	std::optional<ListOperation> lookup (const Symbol *method) const {
		const auto it_method = operations.find(method);
		return it_method == operations.end() ? std::nullopt : std::optional{ it_method->second };
	}
};

OwningListMethods owningListMethods (const Analyzer &analyzer, const Symbol *owner) {
	OwningListMethods olm_list{ .owner = owner, .operations = {} };
	if (!owner) return olm_list;
	const ResultTypes v_element = analyzer.ownerType(*owner).arguments();
	const ResultTypes v_index{ ResolvedType(KUsize) };
	if (v_element.size() != 1) return olm_list;
	for (const std::vector<Symbol> &v_group : owner->members | std::views::values) {
		for (const Symbol &sym_member : v_group) {
			if ((sym_member.kind != SymbolKind::Method && sym_member.kind != SymbolKind::Operator) || typeParameters(sym_member) ||
			    std::ranges::any_of(callable(sym_member)->parameters, &ParameterDeclaration::isOptional))
				continue;
			const DeclarationInfo &di_member = analyzer.declarations.at(&sym_member);
			const bool             b_read    = di_member.parameters == v_index && di_member.returns == v_element;
			if (sym_member.kind == SymbolKind::Operator) {
				if (sym_member.name.getOperator() == OIndexRead && b_read) olm_list.operations.emplace(&sym_member, ListOperation::Get);
				if (sym_member.name.getOperator() == OForeach && di_member.parameters.empty() && di_member.returns.size() == 1 &&
				    di_member.returns.front().arguments() == v_element)
					olm_list.operations.emplace(&sym_member, ListOperation::Foreach);
				continue;
			}
			const std::string                 &s_name       = sym_member.name.getNameKey();
			const std::optional<ArrayMutation> opt_mutation = arrayMutationNamed(s_name);
			if (s_name == "get" && b_read)
				olm_list.operations.emplace(&sym_member, ListOperation::Get);
			else if (s_name == provider::S_SIZE && di_member.parameters.empty() && di_member.returns == v_index)
				olm_list.operations.emplace(&sym_member, ListOperation::Size);
			else if (opt_mutation == ArrayMutation::Append && di_member.parameters == v_element && di_member.returns.empty())
				olm_list.operations.emplace(&sym_member, ListOperation::Append);
			else if (opt_mutation == ArrayMutation::RemoveAt && b_read)
				olm_list.operations.emplace(&sym_member, ListOperation::Remove);
			else if (opt_mutation == ArrayMutation::Clear && di_member.parameters.empty() && di_member.returns.empty())
				olm_list.operations.emplace(&sym_member, ListOperation::Clear);
		}
	}
	return olm_list;
}

bool distinctAllocations (const Identity left, const Identity right, const Path &path) {
	return left != right && object(left, path).allocation && object(right, path).allocation;
}

void forgetOtherOrders (const Identity list, Path &path) {
	std::erase_if(path.entries,
	              [&] (const decltype(path.entries)::value_type &entry) { return entry.first != list && !distinctAllocations(entry.first, list, path); });
}

void ownershipError (const std::string &message, const Expression &operation, const Expression *acquiredAt) {
	std::vector<cde::SourceLabel> v_labels{ { .span = operation.getSpan(), .text = "invalid ownership operation" } };
	if (acquiredAt) v_labels.push_back({ .span = acquiredAt->getSpan(), .text = "ownership acquired here" });
	throw cde::ClothDiagnostic(Code::InvalidCollectionOwnership, message, std::move(v_labels));
}

class LifetimeChecker {
    public:
	LifetimeChecker (Analyzer &analyzer, const Analyzer::LifetimeBody &body, const OwningListMethods &owningList) :
	        a_analyzer(analyzer),
	        lb_job(body),
	        bf_facts(*body.facts),
	        olm_list(owningList) {
	}

	void check ();

    private:
	Analyzer                                 &a_analyzer;
	const Analyzer::LifetimeBody             &lb_job;
	BodyFacts                                &bf_facts;
	const OwningListMethods                  &olm_list;
	std::map<const LoopTarget *, LoopPaths>   m_jumps;
	std::map<const GuardedReceiver *, Handle> m_guarded;
	// Only enclosing writes observe projected class receivers. Capture them before evaluating the RHS.
	std::map<const Expression *, Handle> m_observed;
	Identity                             id_next   = 1;
	bool                                 b_emit    = true;
	OptionalPath                        *p_returns = nullptr;

	Handle                            fresh (const ResolvedType &type);
	Values                            typedValues (const ExpressionInfo &info);
	void                              join (OptionalPath &paths, const Path &other);
	static bool                       equivalent (const Path &left, const Path &right, const Path &entry);
	void                              access (const Handle &handle, const Path &path, const TokenSpan &span, bool permit, bool &runtime) const;
	[[nodiscard]] const TypeDispatch *table (const ResolvedType &type) const;
	void                              changeState (Path &path, Handle handle, const Symbol &selection, const ResolvedType &host, bool leave = false) const;
	void     selectState (const ExpressionInfo &call, Handle receiver, bool self, const Token &name, Path &path, ReceiverChecks &checks);
	void     defaults (const ExpressionInfo &call, Path &path) const;
	Handle   scalar (const Expression &node, Path &path);
	Handle   projectedOperand (const Expression &source, const std::optional<OperatorSelection> &projection, Path &path, bool &runtime);
	Values   expression (const Expression &node, Path &path);
	Values   conditional (const IfExpression &node, Path &path);
	Values   guardedAccess (const GuardedAccessExpression &node, Path &path);
	void     binary (const BinaryExpression &node, const ExpressionInfo &info, Path &path, ReceiverChecks &checks);
	Branches condition (const Expression &node, Path &path);
	void     statements (const std::vector<StatementPtr> &body, Path &path);
	void     statement (const Statement &node, Path &path);
	void     loop (const LoopStatement &node, Path &path);
	FieldOwner                        arguments (const CallSite &call, Path &path, bool *formatCheck = nullptr, const ExpressionInfo *contract = nullptr);
	void     formatText (const Expression &operand, Path &path, bool &runtime);
	std::optional<std::uint64_t> constantIndex (const Expression &index) const;
	void                         append (Identity list, Handle item, const CallSite &call, Path &path) const;
	Handle                       readOwned (Identity list, std::optional<std::uint64_t> index, const ResolvedType &type, Path &path);
	Handle                       remove (Identity list, std::optional<std::uint64_t> index, Path &path) const;
	bool                         mayRunDestructor (const Symbol *allocation) const;
	void                         destroyOwned (Identity list, const Token &site, Path &path) const;
	void                              store (const Token &name, Handle handle, Path &path, bool bindReference = false);
	void                              accessField (FieldOwner field, const Path &path, const TokenSpan &span) const;
	Values                       runDeferred (const FunctionBlockExpression &block, Path &path);
	void                         checkDeferred (const FunctionBlockExpression &block, Path path);
	[[nodiscard]] const Token   *binding (const Token &name) const;
	[[nodiscard]] StorageOwner   storageOwner (const Expression &target) const;
	void   write (const Statement &node, const Expression &target, const ExpressionPtr &value, const ExpressionPtr &compound, Path &path);
	Values call (const CallSite &node, const ExpressionInfo &info, Path &path, ReceiverChecks &checks, FieldOwner &resultOwner);
};

Handle LifetimeChecker::fresh (const ResolvedType &type) {
	const bool b_optional  = type.nullable();
	const bool b_reference = a_analyzer.referenceType(b_optional ? type.element() : type);
	const bool b_present   = !b_optional && (b_reference || !type.parameter) && type.name != toString(KNull);
	return { .identity = b_reference ? id_next++ : 0, .presence = b_present ? Presence::Present : Presence::Unknown };
}

Values LifetimeChecker::typedValues (const ExpressionInfo &info) {
	Values v_result;
	for (const ResolvedType &rt_type : info.types) v_result.push_back(fresh(rt_type));
	return v_result;
}

void LifetimeChecker::join (OptionalPath &paths, const Path &other) {
	if (!other.reachable) return;
	if (!paths) {
		paths = other;
		return;
	}
	const Path &left = *paths;
	Path        p_joined;
	for (const std::map<Identity, ObjectFacts>::value_type &entry : left.objects) {
		if (other.objects.contains(entry.first)) p_joined.objects.emplace(entry.first, common(entry.second, object(entry.first, other)));
	}
	for (const decltype(left.entries)::value_type &entry : left.entries) {
		const auto it_order = other.entries.find(entry.first);
		if (it_order != other.entries.end() && it_order->second == entry.second) p_joined.entries.insert(entry);
	}
	// Bindings that select the same pair on both edges still alias one another after the join.
	std::map<std::pair<Identity, Identity>, Identity> m_pairs;
	const std::function                               merge = [&] (const Handle a, Handle b) {
                Identity id_object = a.identity;
                if (id_object != b.identity) {
                        const std::pair<std::map<std::pair<Identity, Identity>, Identity>::iterator, bool> it_entry =
                                m_pairs.try_emplace({ id_object, b.identity }, id_next);
                        if (it_entry.second) ++id_next;
                        id_object                   = it_entry.first->second;
                        p_joined.objects[id_object] = common(object(a.identity, left), object(b.identity, other));
                        // This identity selects between objects. It cannot prove distinct allocations.
                        p_joined.objects[id_object].allocation = nullptr;
                }
		return Handle{ .identity = id_object,
			       .presence = a.presence == b.presence ? a.presence : Presence::Unknown,
			       .field    = a.field == b.field ? a.field : FieldOwner{} };
	};
	for (const std::map<const Token *, Handle>::value_type &entry : left.bindings) {
		const auto it_entry = other.bindings.find(entry.first);
		if (it_entry != other.bindings.end()) p_joined.bindings.emplace(entry.first, merge(entry.second, it_entry->second));
	}
	if (left.values.size() == other.values.size()) {
		for (std::size_t st_index = 0; st_index < left.values.size(); ++st_index)
			p_joined.values.push_back(merge(left.values[st_index], other.values[st_index]));
	}
	paths = std::move(p_joined);
}

bool LifetimeChecker::equivalent (const Path &left, const Path &right, const Path &entry) {
	if (left.entries != right.entries) return false;
	// Compare alias partitions independently of the fresh numbers allocated for joins.
	std::map<Identity, Identity> forward, reverse;
	for (const Handle &handle : entry.bindings | std::views::values) {
		forward[handle.identity] = reverse[handle.identity] = handle.identity;
	}
	for (const auto &key : entry.objects | std::views::keys) {
		if (object(key, left) != object(key, right)) return false;
		forward[key] = reverse[key] = key;
	}
	if (left.bindings.size() != right.bindings.size()) return false;
	for (const auto &[token, handle] : left.bindings) {
		const auto it_entry = right.bindings.find(token);
		if (it_entry == right.bindings.end()) return false;
		const Handle a = handle, b = it_entry->second;
		if (a.presence != b.presence || a.field != b.field || object(a.identity, left) != object(b.identity, right)) return false;
		if (forward.try_emplace(a.identity, b.identity).first->second != b.identity ||
		    reverse.try_emplace(b.identity, a.identity).first->second != a.identity)
			return false;
	}
	return true;
}

void LifetimeChecker::access (const Handle &handle, const Path &path, const TokenSpan &span, bool permit, bool &runtime) const {
	if (!handle.identity || !path.reachable) return;
	const ObjectFacts &of_object = object(handle.identity, path);
	if (b_emit && (of_object.lifetime == Lifetime::Dead || (of_object.lifetime == Lifetime::Destroying && !permit))) {
		const std::string             s_message = of_object.lifetime == Lifetime::Dead ? "Access to a deleted class instance" :
		                                                                                 "This access is invalid while the instance is being destroyed";
		std::vector<cde::SourceLabel> v_labels{ { .span = span, .text = s_message } };
		for (const Token *t_delete : of_object.deletions) v_labels.push_back({ .span = t_delete->getSpan(), .text = "instance deleted here" });
		if (of_object.lifetime == Lifetime::Destroying)
			v_labels.push_back({ .span = lb_job.context->name.getSpan(), .text = "destructor declared here" });
		throw cde::ClothDiagnostic(Code::DeletedClassAccess, s_message, std::move(v_labels));
	}
	runtime |= of_object.lifetime == Lifetime::Unknown;
}

const TypeDispatch *LifetimeChecker::table (const ResolvedType &type) const {
	const auto it_entry = a_analyzer.program.dispatchTables.find(type);
	return it_entry == a_analyzer.program.dispatchTables.end() ? nullptr : &it_entry->second;
}

void LifetimeChecker::changeState (Path &path, Handle handle, const Symbol &selection, const ResolvedType &host, bool leave) const {
	const TypeDispatch *td_host = table(host);
	if (!td_host) {
		unknownEffect(path);
		return;
	}
	const auto it_entry = td_host->states.find(selection.name.getNameKey());
	if (it_entry == td_host->states.end() || it_entry->second.selection != &selection) {
		unknownEffect(path);
		return;
	}
	if (!leave) {
		for (const auto &group : it_entry->second.definition->members | std::views::values) {
			if (std::ranges::any_of(group, [] (const Symbol &member) { return member.kind == SymbolKind::StateInitializer; })) {
				unknownEffect(path);
				return;
			}
		}
	}
	const Symbol *state = a_analyzer.program.stateIdentity(&selection);
	// A different identity may still alias the receiver. Only this membership can change.
	for (auto &[id, facts] : path.objects) {
		if (id == handle.identity || distinctAllocations(id, handle.identity, path)) continue;
		const Membership prior = facts.active.membership(state);
		if (leave ? !std::holds_alternative<Inactive>(prior) : !std::holds_alternative<Activation>(prior)) facts.active.set(state, {});
	}
	if (handle.identity)
		path.objects[handle.identity].active.set(state,
		                                         leave ? Membership{ Inactive{} } : Membership{ Activation{ .selection = &selection, .host = host } });
}

void LifetimeChecker::selectState (const ExpressionInfo &call, Handle receiver, bool self, const Token &name, Path &path, ReceiverChecks &checks) {
	if (!path.reachable || !call.dispatch) return;
	const ActiveStates &states = object(receiver.identity, path).active;
	if (b_emit && states.closed && states.members.empty())
		fail(Code::InvalidStateDispatch, name.getSpan(), "Cannot call '" + name.getLexeme() + "' on an object with no active state",
		     &call.dispatch->contract.symbol->name);
	const auto &program = a_analyzer.program;
	if (const Symbol *qualifier = call.dispatch->qualifier) {
		const Membership fact = states.membership(program.stateIdentity(qualifier));
		if (b_emit && std::holds_alternative<Inactive>(fact))
			fail(Code::InvalidStateDispatch, name.getSpan(), "State '" + qualifier->name.getLexeme() + "' is inactive", &qualifier->name);
		const auto *active = std::get_if<Activation>(&fact);
		if (active && (!active->directOnly || self))
			checks.knownState = qualifier;
		else
			checks.activeState = true;
		return;
	}
	const Symbol *provider  = nullptr;
	const Symbol *single    = nullptr;
	bool          uncertain = !states.closed;
	for (const auto &[identity, fact] : states.members) {
		if (std::holds_alternative<Inactive>(fact)) continue;
		const auto *active = std::get_if<Activation>(&fact);
		if (!active || (active->directOnly && !self)) {
			uncertain = true;
			continue;
		}
		single = active->selection;
		for (const TypeDispatch *view : { table(active->host), table(call.dispatch->receiver) }) {
			const StateMethod *method = view ? program.stateTarget(*view, *call.dispatch) : nullptr;
			if (!method ||
			    std::ranges::none_of(method->implementations, [&] (const auto &impl) { return program.stateIdentity(impl.first) == identity; }))
				continue;
			if (provider && b_emit)
				fail(Code::InvalidStateDispatch, name.getSpan(),
				     "Multiple active states implement '" + name.getLexeme() + "'. Qualify the call with a state name",
				     &call.dispatch->contract.symbol->name);
			provider = active->selection;
			break;
		}
	}
	if (uncertain)
		checks.activeState = true;
	else if (provider)
		checks.knownState = provider;
	else if (b_emit) {
		if (single && states.members.size() == 1)
			fail(Code::InvalidStateDispatch, name.getSpan(),
			     "State '" + single->name.getLexeme() + "' does not implement '" + name.getLexeme() + "'", &single->name);
		fail(Code::InvalidStateDispatch, name.getSpan(), "No active state implements '" + name.getLexeme() + "'",
		     &call.dispatch->contract.symbol->name);
	}
}

void LifetimeChecker::defaults (const ExpressionInfo &call, Path &path) const {
	if (!path.reachable || !call.argumentContract) return;
	const BodyFacts &bf_contract = call.contractInstance ? call.contractInstance->body : static_cast<const BodyFacts &>(a_analyzer.program);
	for (const std::size_t st_index : call.omittedParameters) {
		const ParameterDeclaration &pd_default = callable(*call.argumentContract)->parameters[st_index];
		const auto                  it_entry   = bf_contract.defaultEffects.find(&pd_default);
		if (it_entry == bf_contract.defaultEffects.end() || it_entry->second.mayCallOrMutate) unknownEffect(path);
		if (it_entry != bf_contract.defaultEffects.end() && !it_entry->second.fallsThrough) {
			path.reachable = false;
			return;
		}
	}
}

const Token *LifetimeChecker::binding (const Token &name) const {
	const auto it_entry = bf_facts.references.find(&name);
	return it_entry == bf_facts.references.end() ? &name : it_entry->second;
}

void LifetimeChecker::accessField (FieldOwner field, const Path &path, const TokenSpan &span) const {
	bool runtime = false; // Native borrows carry the generation check across calls.
	access({ .identity = field.identity }, path, span, field.directSelf, runtime);
}

void LifetimeChecker::store (const Token &name, Handle handle, Path &path, bool bindReference) {
	const auto it_entry = bf_facts.localTypes.find(&name);
	if (it_entry == bf_facts.localTypes.end()) return;
	const auto prior = path.bindings.find(&name);
	FieldOwner field = handle.field;
	if (!bindReference && !it_entry->second.pointerDepth()) field = prior == path.bindings.end() ? FieldOwner{} : prior->second.field;
	if (bf_facts.aliasedAddressSlots.contains(&name)) {
		// A class reference keeps its field place while other writers can replace the handle in it.
		handle = {};
		if (it_entry->second.pointerDepth()) field = {};
		if (!field.identity) return;
	}
	if (!handle.identity && handle.presence == Presence::Unknown) handle = fresh(it_entry->second);
	handle.field = field;
	if (handle.identity || it_entry->second.nullable() || field.identity)
		path.bindings[&name] = handle;
	else
		path.bindings.erase(&name);
}

Handle LifetimeChecker::scalar (const Expression &node, Path &path) {
	const Values v_result = expression(node, path);
	const Handle h_value  = v_result.size() == 1 ? v_result.front() : Handle{};
	const auto   it_owner = m_observed.find(&node);
	if (it_owner != m_observed.end()) it_owner->second = h_value;
	return h_value;
}

FieldOwner LifetimeChecker::arguments (const CallSite &call, Path &path, bool *formatCheck, const ExpressionInfo *contract) {
	std::vector<std::pair<FieldOwner, TokenSpan>> references;
	const DeclarationInfo *signature = contract && contract->argumentContract ? &a_analyzer.declarations.at(contract->argumentContract) : nullptr;
	const auto source = signature && contract->storage ? signature->borrowResultArgument(contract->parameterForArgument) : std::nullopt;
	FieldOwner resultOwner;
	for (std::size_t i = 0; i < call.suppliedArguments.size(); ++i) {
		const auto &ca_arg = call.suppliedArguments[i];
		if (!path.reachable) break;
		if (formatCheck && bf_facts.textConversions.contains(ca_arg.expression.get()))
			formatText(*ca_arg.expression, path, *formatCheck);
		else {
			const Values values = expression(*ca_arg.expression, path);
			if (values.size() != 1 || !values.front().field.identity || !signature) continue;
			const auto &parameter = signature->parameters.at(contract->parameterForArgument.at(i));
			// A deeper pointer chain can select a different slot inside the callee.
			if (source == i && parameter.borrowDepth() == signature->returns.front().borrowDepth()) resultOwner = values.front().field;
			if (parameter.reference() && !parameter.element().pointerDepth()) references.emplace_back(values.front().field, ca_arg.getSpan());
		}
	}
	for (const auto &[owner, use] : references) accessField(owner, path, use);
	return resultOwner;
}

void LifetimeChecker::formatText (const Expression &operand, Path &path, bool &runtime) {
	const Handle h_value = scalar(operand, path);
	if (!path.reachable) return;
	if (h_value.identity) access(h_value, path, operand.getSpan(), bf_facts.isDirectReceiver(operand), runtime);
	if (const auto it_format = bf_facts.textConversions.find(&operand); it_format != bf_facts.textConversions.end() && it_format->second.callsFormatter)
		unknownEffect(path);
}

std::optional<std::uint64_t> LifetimeChecker::constantIndex (const Expression &index) const {
	const IntegerConstant *ic_value = std::get_if<IntegerConstant>(&bf_facts.expressions.at(&index).numericConstant);
	if (!ic_value || ic_value->negative || ic_value->magnitude.empty() || ic_value->magnitude.size() > 2) return {};
	std::uint64_t u64_index = ic_value->magnitude.front();
	if (ic_value->magnitude.size() == 2) u64_index |= static_cast<std::uint64_t>(ic_value->magnitude[1]) << 32;
	return u64_index;
}

void LifetimeChecker::append (Identity list, Handle item, const CallSite &call, Path &path) const {
	// The acquire intrinsic checks the argument at runtime when its liveness is unknown.
	bool b_runtime = false;
	access(item, path, call.suppliedArguments.front().getSpan(), false, b_runtime);
	if (item.identity) {
		const std::optional<Ownership> &owner = object(item.identity, path).ownership;
		if (owner) {
			if (b_emit) ownershipError("This object already belongs to an owning list", call, owner->acquiredAt);
			return;
		}
		for (Identity ancestor = list; ancestor;) {
			if (ancestor == item.identity) {
				const std::optional<Ownership> &parent = object(list, path).ownership;
				if (b_emit) ownershipError("This insertion would create an ownership cycle", call, parent ? parent->acquiredAt : nullptr);
				return;
			}
			const std::optional<Ownership> &parent = object(ancestor, path).ownership;
			ancestor                               = parent ? parent->list : 0;
		}
		path.objects[item.identity].ownership = Ownership{ .list = list, .acquiredAt = &call };
	}
	forgetOtherOrders(list, path);
	const auto it_order = path.entries.find(list);
	if (it_order == path.entries.end()) return;
	if (item.identity)
		it_order->second.push_back(item.identity);
	else
		path.entries.erase(it_order);
}

Handle LifetimeChecker::readOwned (Identity list, std::optional<std::uint64_t> index, const ResolvedType &type, Path &path) {
	const auto it_order = path.entries.find(list);
	if (it_order != path.entries.end()) {
		const std::vector<Identity> &order = it_order->second;
		if (order.empty() || (index && *index >= order.size())) return {};
		if (index) return { .identity = order[*index], .presence = Presence::Present };
	}
	const Handle h_read = fresh(type);
	if (h_read.identity) path.objects[h_read.identity].ownership = Ownership{ .list = list, .acquiredAt = nullptr };
	return h_read;
}

Handle LifetimeChecker::remove (Identity list, std::optional<std::uint64_t> index, Path &path) const {
	forgetOtherOrders(list, path);
	const auto         it_order   = path.entries.find(list);
	Identity           id_removed = 0;
	std::set<Identity> s_remaining;
	if (it_order != path.entries.end() && index && *index < it_order->second.size()) {
		id_removed = it_order->second[*index];
		it_order->second.erase(it_order->second.begin() + *index);
		s_remaining.insert(it_order->second.begin(), it_order->second.end());
	}
	// A read through a dynamic index or a joined alias may name the released entry.
	for (std::map<Identity, ObjectFacts>::value_type &entry : path.objects) {
		std::optional<Ownership> &owner = entry.second.ownership;
		if (!owner || distinctAllocations(owner->list, list, path)) continue;
		if (id_removed && (distinctAllocations(entry.first, id_removed, path) || s_remaining.contains(entry.first))) continue;
		owner.reset();
	}
	if (!id_removed) path.entries.erase(list);
	return id_removed ? Handle{ .identity = id_removed, .presence = Presence::Present } : Handle{};
}

bool LifetimeChecker::mayRunDestructor (const Symbol *allocation) const {
	if (!allocation) return true;
	while (allocation && allocation != &objectRoot()) {
		for (const std::vector<Symbol> &group : allocation->members | std::views::values)
			if (std::ranges::any_of(group, [] (const Symbol &symbol) { return symbol.kind == SymbolKind::Destructor; })) return true;
		const ResultTypes &parents = a_analyzer.declarations.at(allocation).parents;
		const auto         it_base = std::ranges::find_if(parents, [] (const ResolvedType &parent) { return asClass(parent.declaration); });
		allocation                 = it_base == parents.end() ? nullptr : it_base->declaration;
	}
	return false;
}

void LifetimeChecker::destroyOwned (Identity list, const Token &site, Path &path) const {
	if (!list || !olm_list.owner) return;
	std::map<Identity, std::vector<Identity>> m_children;
	for (const std::map<Identity, ObjectFacts>::value_type &entry : path.objects)
		if (entry.second.ownership) m_children[entry.second.ownership->list].push_back(entry.first);
	if (!m_children.contains(list)) return;
	std::vector<Identity> v_pending{ list };
	while (!v_pending.empty()) {
		const Identity id_nextChild = v_pending.back();
		v_pending.pop_back();
		const auto    it_children   = m_children.find(id_nextChild);
		const auto    it_order      = path.entries.find(id_nextChild);
		const Symbol *sym_allocated = object(id_nextChild, path).allocation;
		if (it_children == m_children.end() && it_order == path.entries.end() && sym_allocated != olm_list.owner) {
			if (mayRunDestructor(sym_allocated)) break;
			continue;
		}
		// Cleanup detaches all direct children before the first user destructor can run.
		if (it_children != m_children.end()) {
			for (Identity const child : it_children->second) {
				ObjectFacts &of_child = path.objects[child];
				of_child.lifetime     = Lifetime::Dead;
				of_child.deletions.insert(&site);
			}
		}
		if (it_order == path.entries.end()) break;
		v_pending.insert(v_pending.end(), it_order->second.rbegin(), it_order->second.rend());
	}
}

Values LifetimeChecker::call (const CallSite &node, const ExpressionInfo &info, Path &path, ReceiverChecks &checks, FieldOwner &resultOwner) {
	const auto        *mc_method  = dynamic_cast<const MemberCallExpression *>(&node);
	const auto        *sc_state   = dynamic_cast<const StateCallExpression *>(&node);
	const auto        *cc_new     = dynamic_cast<const ClassCreationExpression *>(&node);
	const Expression  *e_receiver = mc_method ? mc_method->receiver.get() :
	                                sc_state  ? &sc_state->objectReceiver(info.dispatch && info.dispatch->qualifier) :
	                                            nullptr;
	const bool         b_method   = info.symbol && info.symbol->kind == SymbolKind::Method;
	const StorageOwner arrayOwner = info.arrayMutation && e_receiver ? storageOwner(*e_receiver) : StorageOwner{};
	if (arrayOwner.receiver) m_observed.try_emplace(arrayOwner.receiver);
	const Handle h_receiver  = e_receiver ? scalar(*e_receiver, path) : b_method ? path.bindings[&lb_job.context->name] : Handle{};
	const Handle storedOwner = arrayOwner.receiver ? m_observed.at(arrayOwner.receiver) :
	                           arrayOwner.implicit ? path.bindings[&lb_job.context->name] :
	                                                 Handle{};
	if (arrayOwner.receiver) m_observed.erase(arrayOwner.receiver);
	const bool      b_self      = !e_receiver || bf_facts.isDirectReceiver(*e_receiver);
	const TokenSpan ts_receiver = e_receiver ? e_receiver->getSpan() : node.name.getSpan();
	if (path.reachable && !sc_state && b_method) access(h_receiver, path, ts_receiver, b_self, checks.beforeArguments);
	const std::optional<ListOperation> opt_operation = olm_list.lookup(info.symbol);
	Handle                             h_argument;
	if (opt_operation == ListOperation::Append)
		h_argument = scalar(*node.suppliedArguments.front().expression, path);
	else
		resultOwner = arguments(node, path, &checks.atAccess, &info);
	defaults(info, path);
	if (!path.reachable) return {};
	if (sc_state || b_method) access(h_receiver, path, ts_receiver, b_self, checks.atAccess);
	if (info.arrayMutation)
		access(storedOwner, path, ts_receiver, arrayOwner.implicit || (arrayOwner.receiver && bf_facts.isDirectReceiver(*arrayOwner.receiver)),
		       checks.atAccess);
	if (sc_state) selectState(info, h_receiver, b_self, node.name, path, checks);
	const bool b_preservesNew = cc_new && info.symbol && !info.types.empty() && a_analyzer.preservesNewReceiver(info.types.front(), *info.symbol);
	const bool b_simpleNew    = b_preservesNew && info.omittedParameters.empty() &&
	                         (a_analyzer.declarations.at(info.types.front().declaration).primaryConstructor == info.symbol ||
	                          (info.instance ? info.instance->signature : a_analyzer.declarations.at(info.symbol)).delegationPreservesOwnership);
	if (opt_operation) {
		const Identity list = h_receiver.identity;
		switch (*opt_operation) {
		case ListOperation::Append:
			append(list, h_argument, node, path);
			break;
		case ListOperation::Get:
			return { readOwned(list, constantIndex(*node.suppliedArguments.front().expression), info.types.front(), path) };
		case ListOperation::Remove: {
			const Handle h_removed = remove(list, constantIndex(*node.suppliedArguments.front().expression), path);
			if (h_removed.identity) return { h_removed };
			break;
		}
		case ListOperation::Clear:
			if (!path.entries.contains(list) || !path.entries.at(list).empty()) {
				destroyOwned(list, node.name, path);
				unknownEffect(path);
			}
			if (list) path.entries[list].clear();
			break;
		case ListOperation::Size:
		case ListOperation::Foreach:
			break;
		}
	} else if (!b_simpleNew && (info.argumentContract || info.callsLocal)) {
		unknownEffect(path);
	}
	Values v_result = typedValues(info);
	if (cc_new && !v_result.empty() && v_result.front().identity) {
		const ResolvedType &rt_host                        = info.types.front();
		path.objects[v_result.front().identity].allocation = rt_host.declaration;
		if (b_preservesNew) {
			if (olm_list.owner == rt_host.declaration && b_simpleNew && node.suppliedArguments.empty())
				path.entries.try_emplace(v_result.front().identity);
			ObjectFacts &of_new = path.objects[v_result.front().identity];
			of_new.lifetime     = Lifetime::Live;
			if (const TypeDispatch *td_host = table(rt_host)) {
				of_new.active.closed = true;
				if (td_host->initialState) changeState(path, v_result.front(), *td_host->initialState, rt_host);
			}
		}
	}
	return v_result;
}

Branches LifetimeChecker::condition (const Expression &node, Path &path) {
	if (!path.reachable) return {};
	const auto it_info = bf_facts.expressions.find(&node);
	if (const auto *ue_not = dynamic_cast<const UnaryExpression *>(&node);
	    ue_not && ue_not->op.getOperator() == ONot && it_info != bf_facts.expressions.end() && !it_info->second.argumentContract) {
		Branches br_paths = condition(*ue_not->operand, path);
		std::swap(br_paths.yes, br_paths.no);
		return br_paths;
	}
	if (const auto *be_test = dynamic_cast<const BinaryExpression *>(&node)) {
		const Operator o_operation = be_test->op.getOperator();
		if ((o_operation == OEqual || o_operation == ONotEqual || o_operation == OIdentity) && it_info != bf_facts.expressions.end() &&
		    !it_info->second.argumentContract) {
			const Expression *e_operand = dynamic_cast<const NullLiteral *>(be_test->left.get())  ? be_test->right.get() :
			                              dynamic_cast<const NullLiteral *>(be_test->right.get()) ? be_test->left.get() :
			                                                                                        nullptr;
			if (e_operand) {
				const Handle h_value = scalar(*e_operand, path);
				if (!path.reachable) return {};
				Branches      br_paths{ .yes = path, .no = path };
				OptionalPath &opt_present = o_operation == ONotEqual ? br_paths.yes : br_paths.no;
				OptionalPath &opt_absent  = o_operation == ONotEqual ? br_paths.no : br_paths.yes;
				if (h_value.presence == Presence::Absent) opt_present.reset();
				if (h_value.presence == Presence::Present) opt_absent.reset();
				const ExpressionInfo &ei_operand = bf_facts.expressions.at(e_operand);
				for (OptionalPath *opt_path : { &opt_present, &opt_absent }) {
					if (!*opt_path) continue;
					for (std::map<const Token *, Handle>::value_type &entry : (*opt_path)->bindings) {
						if (entry.first != ei_operand.binding && (!h_value.identity || entry.second.identity != h_value.identity))
							continue;
						entry.second.presence = opt_path == &opt_present ? Presence::Present : Presence::Absent;
					}
				}
				return br_paths;
			}
		}
		if (it_info != bf_facts.expressions.end() && it_info->second.shortCircuit) {
			ExpressionInfo &info    = it_info->second;
			const auto      operand = [&] (const Expression &source, const std::optional<OperatorSelection> &context, Path &incoming, bool &check) {
                                if (!context) return condition(source, incoming);
                                bool runtime = false;
                                projectedOperand(source, context, incoming, runtime);
                                if (b_emit) check |= runtime;
                                return incoming.reachable ? Branches{ .yes = incoming, .no = incoming } : Branches{};
			};
			Branches      br_left = operand(*be_test->left, info.leftContext, path, info.receiverChecks.beforeArguments);
			OptionalPath &p_next  = o_operation == OAnd ? br_left.yes : br_left.no;
			if (!p_next) return br_left;
			Branches const      br_right = operand(*be_test->right, info.rightContext, *p_next, info.receiverChecks.atAccess);
			const OptionalPath &p_short  = o_operation == OAnd ? br_right.no : br_right.yes;
			if (p_short) join(o_operation == OAnd ? br_left.no : br_left.yes, *p_short);
			p_next = o_operation == OAnd ? br_right.yes : br_right.no;
			return br_left;
		}
	}
	if (const auto *tc_test = dynamic_cast<const TypeCheckExpression *>(&node);
	    tc_test && it_info != bf_facts.expressions.end() && it_info->second.symbol &&
	    (it_info->second.symbol->kind == SymbolKind::State || it_info->second.symbol->kind == SymbolKind::StateAttachment)) {
		const Handle   h_receiver = scalar(*tc_test->operand, path);
		const bool     b_self     = bf_facts.isDirectReceiver(*tc_test->operand);
		ReceiverChecks rc_check;
		access(h_receiver, path, tc_test->operand->getSpan(), b_self, rc_check.atAccess);
		if (b_emit) it_info->second.receiverChecks.atAccess |= rc_check.atAccess;
		if (!path.reachable) return {};
		Branches         br_paths{ .yes = path, .no = path };
		const Symbol    *sym_target = it_info->second.symbol;
		const Symbol    *identity   = a_analyzer.program.stateIdentity(sym_target);
		const Membership fact       = object(h_receiver.identity, path).active.membership(identity);
		const auto      *active     = std::get_if<Activation>(&fact);
		if (active && (!active->directOnly || b_self))
			br_paths.no.reset();
		else if (std::holds_alternative<Inactive>(fact))
			br_paths.yes.reset();
		if (h_receiver.identity && br_paths.yes) {
			const ResolvedType &rt_host = lb_job.state && b_self && lb_job.host ? *lb_job.host :
			                                                                      bf_facts.expressions.at(tc_test->operand.get()).types.front();
			br_paths.yes->objects[h_receiver.identity].active.set(identity, Activation{ .selection = sym_target, .host = rt_host });
		}
		if (h_receiver.identity && br_paths.no) br_paths.no->objects[h_receiver.identity].active.set(identity, Inactive{});
		return br_paths;
	}
	expression(node, path);
	if (!path.reachable) return {};
	if (it_info != bf_facts.expressions.end()) {
		if (const std::optional<bool> opt_truth = it_info->second.integerTruth())
			return *opt_truth ? Branches{ .yes = path, .no = {} } : Branches{ .yes = {}, .no = path };
	}
	return { .yes = path, .no = path };
}

Values LifetimeChecker::conditional (const IfExpression &node, Path &path) {
	Values       v_result;
	OptionalPath remaining = path, after;
	for (const ConditionalBranch &cb_branch : node.branches) {
		if (!remaining) break;
		Branches br_paths = condition(*cb_branch.condition, *remaining);
		if (br_paths.yes) {
			statements(cb_branch.statements, *br_paths.yes);
			join(after, *br_paths.yes);
		}
		remaining = std::move(br_paths.no);
	}
	if (remaining) {
		if (node.otherwise)
			statements(*node.otherwise, *remaining);
		else
			remaining->values.clear();
		join(after, *remaining);
	}
	if (after) {
		path     = std::move(*after);
		v_result = std::move(path.values);
	} else
		path.reachable = false;
	return v_result;
}

Values LifetimeChecker::guardedAccess (const GuardedAccessExpression &node, Path &path) {
	Values v_result;
	Handle h_value = scalar(*node.getReceiver(), path);
	if (path.reachable && h_value.presence != Presence::Absent) {
		OptionalPath after;
		if (h_value.presence != Presence::Present) {
			path.values = { { .identity = 0, .presence = Presence::Absent } };
			after       = path;
		}
		h_value.presence              = Presence::Present;
		m_guarded[node.payload.get()] = h_value;
		path.values                   = expression(*node.continuation, path);
		join(after, path);
		m_guarded.erase(node.payload.get());
		if (after) {
			path     = std::move(*after);
			v_result = std::move(path.values);
		}
	} else
		v_result = { h_value };
	return v_result;
}

Handle LifetimeChecker::projectedOperand (const Expression &source, const std::optional<OperatorSelection> &projection, Path &path, bool &runtime) {
	const Handle handle = scalar(source, path);
	if (!projection || !path.reachable) return handle;
	access(handle, path, source.getSpan(), bf_facts.isDirectReceiver(source), runtime);
	unknownEffect(path);
	const DeclarationInfo &signature = projection->instance ? projection->instance->signature : a_analyzer.declarations.at(projection->symbol);
	return fresh(signature.returns.front());
}

void LifetimeChecker::binary (const BinaryExpression &node, const ExpressionInfo &info, Path &path, ReceiverChecks &checks) {
	const Operator o_operation = node.op.getOperator();
	if (info.shortCircuit) {
		Branches br_paths = condition(node, path);
		if (br_paths.no) join(br_paths.yes, *br_paths.no);
		if (br_paths.yes)
			path = std::move(*br_paths.yes);
		else
			path.reachable = false;
	} else {
		const Handle h_left  = projectedOperand(*node.left, info.leftContext, path, checks.beforeArguments);
		const bool   b_right = info.rightReceiver;
		if (info.argumentContract && !b_right && !info.liftedEquality)
			access(h_left, path, node.left->getSpan(), bf_facts.isDirectReceiver(*node.left), checks.beforeArguments);
		const Handle h_right = projectedOperand(*node.right, info.rightContext, path, checks.atAccess);
		if (info.nestedEqualityMayCall) unknownEffect(path);
		if (info.liftedEquality && (h_left.presence == Presence::Absent || h_right.presence == Presence::Absent)) return;
		if (info.argumentContract) {
			const Expression &e_operand = b_right ? *node.right : *node.left;
			access(b_right ? h_right : h_left, path, e_operand.getSpan(), bf_facts.isDirectReceiver(e_operand), checks.atAccess);
			if (isEquality(o_operation) && h_left.presence == Presence::Present && h_right.presence == Presence::Present)
				access(b_right ? h_left : h_right, path, (b_right ? node.left : node.right)->getSpan(), false, checks.atAccess);
			unknownEffect(path);
		} else if (isEquality(o_operation) && (o_operation != OIdentity || info.checkedIdentity) && h_left.presence == Presence::Present &&
		           h_right.presence == Presence::Present) {
			access(h_left, path, node.left->getSpan(), bf_facts.isDirectReceiver(*node.left), checks.atAccess);
			access(h_right, path, node.right->getSpan(), bf_facts.isDirectReceiver(*node.right), checks.atAccess);
		}
		if (info.callsClassEquality) unknownEffect(path);
	}
}

Values LifetimeChecker::expression (const Expression &node, Path &path) {
	if (!path.reachable) return {};
	const auto it_entry = bf_facts.expressions.find(&node);
	if (it_entry == bf_facts.expressions.end()) return {};
	ExpressionInfo &ei_info = it_entry->second;
	ReceiverChecks  rc_checks;
	Values          v_result;
	FieldOwner      field;
	if (const auto *ne_name = dynamic_cast<const NameExpression *>(&node)) {
		const auto it_deferred = bf_facts.deferredBindings.find(ei_info.binding);
		if (it_deferred != bf_facts.deferredBindings.end()) {
			const DeferredBinding &db_binding = it_deferred->second;
			const Values           v_values   = runDeferred(*db_binding.block, path);
			if (!ei_info.types.empty() && !v_values.empty()) v_result.push_back(v_values.at(db_binding.resultIndex));
		} else if (ei_info.binding || bf_facts.isDirectReceiver(node)) {
			const Token *t_key      = ei_info.binding ? ei_info.binding : &lb_job.context->name;
			const auto   it_binding = path.bindings.find(t_key);
			if (it_binding != path.bindings.end()) {
				Handle h_value = it_binding->second;
				field          = h_value.field;
				if (field.identity && !bf_facts.localTypes.at(t_key).pointerDepth()) accessField(field, path, ne_name->getSpan());
				if (field.identity && bf_facts.aliasedAddressSlots.contains(t_key)) h_value = fresh(bf_facts.localTypes.at(t_key));
				if (!ei_info.types.empty() && !ei_info.types.front().nullable() && !ei_info.types.front().parameter)
					h_value.presence = Presence::Present;
				v_result.push_back(h_value);
			}
		} else if (ei_info.symbol && ei_info.symbol->kind == SymbolKind::Field) {
			access(path.bindings[&lb_job.context->name], path, ne_name->getSpan(), true, rc_checks.atAccess);
			if (ei_info.symbol->classFieldIndex) field = { .identity = path.bindings[&lb_job.context->name].identity, .directSelf = true };
		}
	} else if (dynamic_cast<const NullLiteral *>(&node)) {
		v_result.push_back({ .identity = 0, .presence = Presence::Absent });
	} else if (const auto *ie_if = dynamic_cast<const IfExpression *>(&node)) {
		v_result = conditional(*ie_if, path);
	} else if (const auto *fa_field = dynamic_cast<const FieldAccessExpression *>(&node)) {
		const Handle h_value = scalar(*fa_field->receiver, path);
		if (ei_info.symbol && ei_info.symbol->kind == SymbolKind::Field) {
			access(h_value, path, node.getSpan(), bf_facts.isDirectReceiver(*fa_field->receiver), rc_checks.atAccess);
			field = ei_info.symbol->classFieldIndex ?
			                FieldOwner{ .identity = h_value.identity, .directSelf = bf_facts.isDirectReceiver(*fa_field->receiver) } :
			                h_value.field;
		}
	} else if (const auto *cd_delete = dynamic_cast<const ClassDeletionExpression *>(&node)) {
		const Handle h_value = scalar(*cd_delete->receiver, path);
		access(h_value, path, node.getSpan(), false, rc_checks.atAccess);
		if (path.reachable && h_value.presence != Presence::Absent) {
			const ObjectFacts &of_value             = object(h_value.identity, path);
			const bool         b_list               = olm_list.owner && of_value.allocation == olm_list.owner;
			const bool         b_mayChangeOwnership = olm_list.owner &&
			                                  (b_list ? !path.entries.contains(h_value.identity) || !path.entries.at(h_value.identity).empty() :
			                                            mayRunDestructor(of_value.allocation));
			if (h_value.identity && h_value.presence == Presence::Present) {
				if (b_emit && of_value.ownership)
					ownershipError("Only the owning list can delete this object", node, of_value.ownership->acquiredAt);
				destroyOwned(h_value.identity, cd_delete->keyword, path);
				ObjectFacts &of_deleted = path.objects[h_value.identity];
				of_deleted.lifetime     = Lifetime::Dead;
				of_deleted.deletions.insert(&cd_delete->keyword);
			}
			unknownEffect(path, b_mayChangeOwnership);
			path.entries.erase(h_value.identity);
		}
	} else if (const auto *cs_call = dynamic_cast<const CallSite *>(&node)) {
		v_result = call(*cs_call, ei_info, path, rc_checks, field);
	} else if (const auto *gr_value = dynamic_cast<const GuardedReceiver *>(&node)) {
		v_result = { m_guarded.at(gr_value) };
	} else if (const auto *ga_access = dynamic_cast<const GuardedAccessExpression *>(&node)) {
		v_result = guardedAccess(*ga_access, path);
	} else if (const auto *ee_expr = dynamic_cast<const ElvisExpression *>(&node)) {
		if (ei_info.argumentContract || ei_info.leftContext || ei_info.rightContext) {
			binary({ ee_expr->left, ee_expr->op, ee_expr->fallback }, ei_info, path, rc_checks);
		} else {
			const Handle h_value = scalar(*ee_expr->left, path);
			if (h_value.presence == Presence::Present)
				v_result = { h_value };
			else if (h_value.presence == Presence::Absent)
				v_result = expression(*ee_expr->fallback, path);
			else if (path.reachable) {
				Path p_present     = path;
				p_present.values   = { { .identity = h_value.identity, .presence = Presence::Present } };
				OptionalPath after = std::move(p_present);
				path.values        = expression(*ee_expr->fallback, path);
				join(after, path);
				path     = std::move(*after);
				v_result = std::move(path.values);
			}
		}
	} else if (const auto *tc_test = dynamic_cast<const TypeCheckExpression *>(&node)) {
		const auto it_value = bf_facts.valueTests.find(tc_test);
		if (it_value != bf_facts.valueTests.end())
			expression(*it_value->second, path);
		else {
			const Handle h_value = scalar(*tc_test->operand, path);
			if (ei_info.argumentContract) {
				access(h_value, path, tc_test->operand->getSpan(), bf_facts.isDirectReceiver(*tc_test->operand), rc_checks.atAccess);
				unknownEffect(path);
			} else if (ei_info.symbol && (asClass(ei_info.symbol) || asInterface(ei_info.symbol) || ei_info.symbol->kind == SymbolKind::State ||
			                              ei_info.symbol->kind == SymbolKind::StateAttachment))
				access(h_value, path, tc_test->operand->getSpan(), bf_facts.isDirectReceiver(*tc_test->operand), rc_checks.atAccess);
		}
	} else if (const auto *ce_cast = dynamic_cast<const CastExpression *>(&node)) {
		const Handle h_value = scalar(*ce_cast->operand, path);
		if (ei_info.argumentContract) {
			access(h_value, path, ce_cast->operand->getSpan(), bf_facts.isDirectReceiver(*ce_cast->operand), rc_checks.atAccess);
			unknownEffect(path);
		} else if (ei_info.symbol && (ei_info.symbol->kind == SymbolKind::State || ei_info.symbol->kind == SymbolKind::StateAttachment)) {
			access(h_value, path, ce_cast->operand->getSpan(), false, rc_checks.atAccess);
			if (path.reachable)
				changeState(path, h_value, *ei_info.symbol,
				            lb_job.state && bf_facts.isDirectReceiver(*ce_cast->operand) ?
				                    *lb_job.host :
				                    bf_facts.expressions.at(ce_cast->operand.get()).types.front());
		} else if (!ei_info.types.empty())
			v_result.push_back(h_value);
	} else if (const auto *st_enter = dynamic_cast<const StateTransitionExpression *>(&node)) {
		const Handle h_value = scalar(*st_enter->receiver, path);
		if (st_enter->payload) expression(*st_enter->payload, path);
		access(h_value, path, st_enter->receiver->getSpan(), false, rc_checks.atAccess);
		if (path.reachable && ei_info.symbol)
			changeState(path, h_value, *ei_info.symbol,
			            lb_job.state && bf_facts.isDirectReceiver(*st_enter->receiver) ?
			                    *lb_job.host :
			                    bf_facts.expressions.at(st_enter->receiver.get()).types.front(),
			            st_enter->leavesState());
	} else if (const auto *be_op = dynamic_cast<const BinaryExpression *>(&node)) {
		binary(*be_op, ei_info, path, rc_checks);
	} else if (const auto *ue_op = dynamic_cast<const UnaryExpression *>(&node)) {
		const Handle h_value = scalar(*ue_op->operand, path);
		if (ei_info.argumentContract) {
			access(h_value, path, node.getSpan(), bf_facts.isDirectReceiver(*ue_op->operand), rc_checks.atAccess);
			unknownEffect(path);
		} else if (ue_op->op.getOperator() == OMul) {
			field = h_value.field;
			accessField(field, path, node.getSpan());
		} else if (ue_op->op.getOperator() == OAmpersand) {
			const auto &storage = bf_facts.expressions.at(ue_op->operand.get()).storage;
			if (storage && !storage->type.pointerDepth()) field = h_value.field;
		}
	} else if (const auto *ie_index = dynamic_cast<const IndexExpression *>(&node)) {
		const Handle h_value = scalar(*ie_index->array, path);
		if (ei_info.storage && ei_info.storage->growableElement) field = h_value.field;
		const bool   b_self  = ei_info.argumentContract && bf_facts.isDirectReceiver(*ie_index->array);
		if (ei_info.argumentContract) access(h_value, path, ie_index->array->getSpan(), b_self, rc_checks.beforeArguments);
		expression(*ie_index->index, path);
		if (ei_info.argumentContract) {
			access(h_value, path, ie_index->array->getSpan(), b_self, rc_checks.atAccess);
			if (path.reachable && olm_list.lookup(ei_info.symbol) == ListOperation::Get && ei_info.types.size() == 1) {
				v_result = { readOwned(h_value.identity, constantIndex(*ie_index->index), ei_info.types.front(), path) };
			} else {
				if (ei_info.indexed && ei_info.indexed->validator) {
					unknownEffect(path);
					access(h_value, path, ie_index->array->getSpan(), b_self, rc_checks.atAccess);
				}
				unknownEffect(path);
			}
		}
	} else if (const auto *pa_provider = dynamic_cast<const ProviderAccessExpression *>(&node)) {
		const Handle h_value = scalar(*pa_provider->receiver, path);
		if (ei_info.argumentContract || pa_provider->name.getNameKey() == provider::S_STRING) {
			access(h_value, path, pa_provider->receiver->getSpan(), bf_facts.isDirectReceiver(*pa_provider->receiver), rc_checks.atAccess);
			if (ei_info.argumentContract || (ei_info.provider && ei_info.provider->callsFormatter)) unknownEffect(path);
		}
	} else if (const auto *rl_results = dynamic_cast<const ResultListExpression *>(&node)) {
		for (const ExpressionPtr &ep_value : rl_results->values) v_result.push_back(scalar(*ep_value, path));
	} else if (const auto *al_array = dynamic_cast<const ArrayLiteral *>(&node)) {
		for (const ExpressionPtr &ep_value : al_array->elements) expression(*ep_value, path);
	} else if (const auto *sl_value = dynamic_cast<const StructLiteral *>(&node)) {
		for (const ExpressionPtr &ep_value : sl_value->fields) expression(*ep_value, path);
	} else if (const auto *is_text = dynamic_cast<const InterpolatedString *>(&node)) {
		for (const ExpressionPtr &ep_value : is_text->parts) formatText(*ep_value, path, rc_checks.atAccess);
	}
	if (b_emit) {
		ReceiverChecks &rc_out = ei_info.receiverChecks;
		rc_out.beforeArguments |= rc_checks.beforeArguments;
		rc_out.atAccess |= rc_checks.atAccess;
		rc_out.activeState |= rc_checks.activeState;
		if (rc_checks.knownState) {
			if (rc_out.knownState && rc_out.knownState != rc_checks.knownState) rc_out.activeState = true;
			rc_out.knownState = rc_checks.knownState;
		}
		if (rc_out.activeState) rc_out.knownState = nullptr;
	}
	path.reachable &= ei_info.fallsThrough;
	if (!path.reachable) return {};
	if (v_result.empty()) v_result = typedValues(ei_info);
	if (v_result.size() == 1)
		v_result.front().field = (ei_info.storage || (!ei_info.types.empty() && ei_info.types.front().pointerDepth())) ? field : FieldOwner{};
	return v_result;
}

StorageOwner LifetimeChecker::storageOwner (const Expression &target) const {
	const auto    it_target    = bf_facts.expressions.find(&target);
	const Symbol *sym_field    = it_target == bf_facts.expressions.end() ? nullptr : it_target->second.symbol;
	const bool    b_classField = sym_field && sym_field->kind == SymbolKind::Field && asClass(a_analyzer.declarations.at(sym_field).owner);
	if (const auto *fa_field = dynamic_cast<const FieldAccessExpression *>(&target)) {
		return b_classField ? StorageOwner{ .receiver = fa_field->receiver.get() } : storageOwner(*fa_field->receiver);
	}
	if (const auto *ie_index = dynamic_cast<const IndexExpression *>(&target)) return storageOwner(*ie_index->array);
	return { .receiver = nullptr, .implicit = b_classField };
}

void LifetimeChecker::write (const Statement &node, const Expression &target, const ExpressionPtr &value, const ExpressionPtr &compound, Path &path) {
	const auto *fa_field      = dynamic_cast<const FieldAccessExpression *>(&target);
	const auto *ie_index      = dynamic_cast<const IndexExpression *>(&target);
	const bool  indirect      = dynamic_cast<const IndirectWriteStatement *>(&node);
	const auto  it_write      = bf_facts.writes.find(&node);
	const bool  b_indexUpdate = ie_index && it_write != bf_facts.writes.end() && it_write->second.indexed &&
	                           isUpdate(it_write->second.symbol->name.getOperator());
	if ((indirect && it_write != bf_facts.writes.end()) || (b_indexUpdate && a_analyzer.referenceType(bf_facts.expressions.at(&target).types.front()))) {
		const Handle   h_item = scalar(target, path);
		ReceiverChecks rc_item;
		access(h_item, path, target.getSpan(), false, rc_item.beforeArguments);
		if (value) expression(*value, path);
		access(h_item, path, target.getSpan(), false, rc_item.atAccess);
		if (b_emit) {
			bf_facts.writeChecks[&node].beforeArguments |= rc_item.beforeArguments;
			bf_facts.writeChecks[&node].atAccess |= rc_item.atAccess;
		}
		unknownEffect(path);
		return;
	}
	if (indirect) {
		FieldOwner owner;
		if (compound && bf_facts.expressions.contains(compound.get())) {
			// Visit the whole operation, including overloaded operators, and retain the slot captured by its left operand.
			m_observed.try_emplace(&target);
			expression(*compound, path);
			owner = m_observed.at(&target).field;
			m_observed.erase(&target);
		} else {
			owner = scalar(target, path).field;
			if (value) expression(*value, path);
		}
		accessField(owner, path, target.getSpan());
		return;
	}
	const Expression  &e_receiver = fa_field ? *fa_field->receiver : *ie_index->array;
	const StorageOwner so_owner   = storageOwner(target);
	if (so_owner.receiver) m_observed.try_emplace(so_owner.receiver);
	const Handle h_receiver = scalar(e_receiver, path);
	const Handle h_owner    = so_owner.receiver ? m_observed.at(so_owner.receiver) : so_owner.implicit ? path.bindings[&lb_job.context->name] : Handle{};
	if (so_owner.receiver) m_observed.erase(so_owner.receiver);
	const bool     b_ownerSelf = so_owner.implicit || (so_owner.receiver && bf_facts.isDirectReceiver(*so_owner.receiver));
	const bool     b_self      = ie_index && bf_facts.isDirectReceiver(e_receiver);
	ReceiverChecks rc_checks;
	access(h_owner, path, target.getSpan(), b_ownerSelf, rc_checks.beforeArguments);
	const bool b_setter = ie_index && it_write != bf_facts.writes.end() && it_write->second.indexed.has_value();
	if (b_setter) access(h_receiver, path, e_receiver.getSpan(), b_self, rc_checks.beforeArguments);
	if (ie_index) expression(*ie_index->index, path);
	const auto it_read  = bf_facts.expressions.find(&target);
	const bool b_getter = b_setter && it_read != bf_facts.expressions.end() && it_read->second.argumentContract;
	if (b_setter) {
		access(h_receiver, path, e_receiver.getSpan(), b_self, rc_checks.beforeArguments);
		unknownEffect(path);
	}
	if (b_getter) {
		bool b_runtime = false;
		access(h_receiver, path, e_receiver.getSpan(), b_self, b_runtime);
		if (b_emit) it_read->second.receiverChecks.atAccess |= b_runtime;
		unknownEffect(path);
	}
	const Handle h_target = it_read != bf_facts.expressions.end() && it_read->second.types.size() == 1 ? fresh(it_read->second.types.front()) : Handle{};
	const bool   b_update = it_write != bf_facts.writes.end() && !b_setter;
	const ExpressionInfo *ei_binary    = compound && bf_facts.expressions.contains(compound.get()) ? &bf_facts.expressions.at(compound.get()) : nullptr;
	const bool            b_binaryCall = ei_binary && ei_binary->argumentContract;
	const bool b_right = b_binaryCall && dynamic_cast<const MethodDeclaration &>(*callable(*ei_binary->argumentContract)).operatorMember->rightReceiver;
	if (b_update || (b_binaryCall && !b_right)) access(h_target, path, target.getSpan(), false, rc_checks.beforeArguments);
	const Handle h_rhs = value ? scalar(*value, path) : Handle{};
	if (b_binaryCall) {
		access(b_right ? h_rhs : h_target, path, target.getSpan(), false, rc_checks.atAccess);
		unknownEffect(path);
	}
	if (b_update) access(h_target, path, target.getSpan(), false, rc_checks.atAccess);
	if (b_indexUpdate) unknownEffect(path);
	if (b_setter) {
		access(h_receiver, path, e_receiver.getSpan(), b_self, rc_checks.atAccess);
		unknownEffect(path);
		access(h_receiver, path, e_receiver.getSpan(), b_self, rc_checks.atAccess);
	}
	access(h_owner, path, target.getSpan(), b_ownerSelf, rc_checks.atAccess);
	if (it_write != bf_facts.writes.end()) unknownEffect(path);
	if (b_emit) {
		ReceiverChecks &rc_write = bf_facts.writeChecks[&node];
		rc_write.beforeArguments |= rc_checks.beforeArguments;
		rc_write.atAccess |= rc_checks.atAccess;
	}
}

void LifetimeChecker::statements (const std::vector<StatementPtr> &body, Path &path) {
	path.values.clear();
	for (const StatementPtr &sp_statement : body) {
		if (!path.reachable) break;
		statement(*sp_statement, path);
	}
}

Values LifetimeChecker::runDeferred (const FunctionBlockExpression &block, Path &path) {
	OptionalPath  returned;
	OptionalPath *p_outer = std::exchange(p_returns, &returned);
	statements(std::get<BlockBody>(block.declaration.body.value).statements, path);
	p_returns = p_outer;
	join(returned, path);
	if (!returned) {
		path.reachable = false;
		return {};
	}
	path = std::move(*returned);
	return std::move(path.values);
}

void LifetimeChecker::checkDeferred (const FunctionBlockExpression &block, Path path) {
	unknownEffect(path);
	for (std::map<const Token *, Handle>::value_type &entry : path.bindings) {
		const auto it_type = bf_facts.localTypes.find(entry.first);
		if (it_type != bf_facts.localTypes.end()) entry.second = fresh(it_type->second);
	}
	runDeferred(block, path);
}

void LifetimeChecker::statement (const Statement &node, Path &path) {
	path.values.clear();
	if (const auto *es_expression = dynamic_cast<const ExpressionStatement *>(&node)) {
		path.values = expression(*es_expression->expression, path);
	} else if (const auto *rs_return = dynamic_cast<const ReturnStatement *>(&node)) {
		if (rs_return->value) path.values = expression(*rs_return->value, path);
		if (p_returns) join(*p_returns, path);
		path.reachable = false;
	} else if (const auto *bd_binding = dynamic_cast<const BindingDeclaration *>(&node)) {
		if (const auto *fb_body = dynamic_cast<const FunctionBlockExpression *>(bd_binding->initializer.get())) {
			checkDeferred(*fb_body, path);
		} else
			store(bd_binding->name, scalar(*bd_binding->initializer, path), path, bd_binding->type && bd_binding->type->isReference());
	} else if (const auto *as_assignment = dynamic_cast<const AssignmentStatement *>(&node)) {
		const Token   *t_binding = binding(as_assignment->name);
		const bool     b_field   = !bf_facts.localTypes.contains(t_binding);
		ReceiverChecks checks;
		if (b_field) access(path.bindings[&lb_job.context->name], path, as_assignment->name.getSpan(), true, checks.beforeArguments);
		if (const BinaryExpression *be_compound = as_assignment->getCompound(); be_compound && bf_facts.writes.contains(&node)) {
			const Handle h_receiver = scalar(*be_compound->left, path);
			access(h_receiver, path, be_compound->left->getSpan(), false, checks.beforeArguments);
			expression(*be_compound->right, path);
			access(h_receiver, path, be_compound->left->getSpan(), false, checks.atAccess);
			unknownEffect(path);
		} else {
			const Handle h_value = scalar(*as_assignment->value, path);
			if (b_field)
				access(path.bindings[&lb_job.context->name], path, as_assignment->name.getSpan(), true, checks.atAccess);
			else if (path.reachable) {
				if (const auto stored = path.bindings.find(t_binding);
				    stored != path.bindings.end() && !bf_facts.localTypes.at(t_binding).pointerDepth())
					accessField(stored->second.field, path, as_assignment->name.getSpan());
				store(*t_binding, h_value, path);
			}
		}
		if (b_emit && (b_field || bf_facts.writes.contains(&node))) {
			ReceiverChecks &rc_write = bf_facts.writeChecks[&node];
			rc_write.beforeArguments |= checks.beforeArguments;
			rc_write.atAccess |= checks.atAccess;
		}
	} else if (const auto *bg_group = dynamic_cast<const BindingGroupDeclaration *>(&node)) {
		if (const auto *fb_block = dynamic_cast<const FunctionBlockExpression *>(bg_group->initializer.get())) {
			checkDeferred(*fb_block, path);
			return;
		}
		const Values values = expression(*bg_group->initializer, path);
		for (std::size_t st_index = 0; path.reachable && st_index < bg_group->targets.size(); ++st_index)
			if (std::holds_alternative<ReceivingTarget::Named>(bg_group->targets[st_index].value))
				store(bg_group->targets[st_index].getToken(), values.at(values.size() == 1 ? 0 : st_index), path);
	} else if (const auto *ma_assignment = dynamic_cast<const MultiAssignmentStatement *>(&node)) {
		const Values values = expression(*ma_assignment->value, path);
		for (std::size_t st_index = 0; path.reachable && st_index < ma_assignment->targets.size(); ++st_index) {
			if (std::holds_alternative<ReceivingTarget::Discard>(ma_assignment->targets[st_index].value)) continue;
			const Token &t_name    = ma_assignment->targets[st_index].getToken();
			const Token *t_binding = binding(t_name);
			if (bf_facts.localTypes.contains(t_binding))
				store(*t_binding, values.at(values.size() == 1 ? 0 : st_index), path);
			else {
				bool b_runtime = false;
				access(path.bindings[&lb_job.context->name], path, t_name.getSpan(), true, b_runtime);
				if (b_emit) bf_facts.writeChecks[&node].atAccess |= b_runtime;
			}
		}
	} else if (const auto *storage = dynamic_cast<const StorageWriteStatement *>(&node)) {
		write(node, *storage->target, storage->value, storage->compound, path);
	} else if (const auto *ea_element = dynamic_cast<const ElementAssignmentStatement *>(&node)) {
		write(node, *ea_element->target, ea_element->value, ea_element->compound, path);
	} else if (const auto *us_update = dynamic_cast<const UpdateStatement *>(&node)) {
		const Handle h_value = scalar(*us_update->target, path);
		if (bf_facts.writes.contains(&node)) {
			ReceiverChecks checks;
			access(h_value, path, node.getSpan(), false, checks.atAccess);
			if (b_emit) bf_facts.writeChecks[&node].atAccess |= checks.atAccess;
			unknownEffect(path);
		}
	} else if (const auto *lj_jump = dynamic_cast<const LoopJumpStatement *>(&node)) {
		LoopPaths &lp_edges = m_jumps[bf_facts.jumpTargets.at(lj_jump)];
		join(lj_jump->isContinue() ? lp_edges.continues : lp_edges.breaks, path);
		path.reachable = false;
	} else if (const auto *ls_loop = dynamic_cast<const LoopStatement *>(&node))
		loop(*ls_loop, path);
}

void LifetimeChecker::loop (const LoopStatement &node, Path &path) {
	const auto                *fs_for   = dynamic_cast<const ForStatement *>(&node);
	const auto                *ws_while = dynamic_cast<const WhileStatement *>(&node);
	const auto                *ds_do    = dynamic_cast<const DoWhileStatement *>(&node);
	const LoopBody            &body     = fs_for ? fs_for->body : ws_while ? ws_while->body : ds_do->body;
	const LoopTarget          *target   = node.getLoopTarget().get();
	std::optional<Handle>      opt_first;
	std::optional<std::size_t> opt_count;
	if (fs_for) {
		const Expression &source = fs_for->source.getExpression();
		const Handle      handle = scalar(source, path);
		const auto        plan   = bf_facts.iterations.find(fs_for);
		if (plan != bf_facts.iterations.end() && plan->second.snapshot) {
			bool runtime = false;
			access(handle, path, source.getSpan(), bf_facts.isDirectReceiver(source), runtime);
			if (b_emit) plan->second.snapshot->receiverChecks.atAccess |= runtime;
			if (path.reachable && olm_list.lookup(plan->second.snapshot->symbol) == ListOperation::Foreach) {
				const auto it_order = path.entries.find(handle.identity);
				if (it_order != path.entries.end()) {
					opt_count = it_order->second.size();
					if (!*opt_count) return;
				}
				opt_first = readOwned(handle.identity, 0, plan->second.element, path);
			} else
				unknownEffect(path);
		}
	}
	if (!path.reachable) return;
	const std::function iterate = [&] (LifetimeChecker &checker, Path header, const Handle *first) {
		Branches paths = ws_while ? checker.condition(*ws_while->condition, header) :
		                            Branches{ .yes = header, .no = fs_for && !(first && opt_count) ? OptionalPath{ header } : std::nullopt };
		if (!paths.yes) return paths;
		Path p_body = std::move(*paths.yes);
		if (fs_for) checker.store(fs_for->binding.name, first ? *first : Handle{}, p_body);
		checker.statements(body.statements, p_body);
		LoopPaths lp_edges = std::move(checker.m_jumps[target]);
		checker.m_jumps.erase(target);
		checker.join(lp_edges.continues, p_body);
		if (lp_edges.continues && ds_do) {
			Branches tested    = checker.condition(*ds_do->condition, *lp_edges.continues);
			lp_edges.continues = std::move(tested.yes);
			if (tested.no) checker.join(paths.no, *tested.no);
		} else if (lp_edges.continues && fs_for && fs_for->stepper && fs_for->stepper->update()) {
			checker.expression(*fs_for->stepper->update(), *lp_edges.continues);
			if (!lp_edges.continues->reachable) lp_edges.continues.reset();
		}
		if (lp_edges.breaks) checker.join(paths.no, *lp_edges.breaks);
		return Branches{ .yes = std::move(lp_edges.continues), .no = std::move(paths.no) };
	};
	OptionalPath firstExit;
	if (opt_first) {
		// At snapshot creation its first element still belongs to the list. Earlier iterations
		// can release later elements, so their bindings must start without an owner proof.
		Branches first = iterate(*this, path, &*opt_first);
		firstExit      = std::move(first.no);
		if (!first.yes || opt_count == 1) {
			if (first.yes) join(firstExit, *first.yes);
			if (firstExit)
				path = std::move(*firstExit);
			else
				path.reachable = false;
			return;
		}
		path = std::move(*first.yes);
	}
	const Path              entry  = path;
	Path                    header = entry;
	std::optional<Branches> stable;
	while (!header.bindings.empty() || !header.objects.empty()) {
		LifetimeChecker trial = *this;
		trial.b_emit          = false;
		OptionalPath returned;
		trial.p_returns      = p_returns ? &returned : nullptr;
		Branches edges       = iterate(trial, header, nullptr);
		id_next              = trial.id_next;
		OptionalPath widened = header;
		if (edges.yes) join(widened, *edges.yes);
		if (!edges.yes || equivalent(header, *widened, entry)) {
			if (!b_emit) {
				m_jumps = std::move(trial.m_jumps);
				if (returned) join(*p_returns, *returned);
				stable = std::move(edges);
			}
			break;
		}
		header = std::move(*widened);
	}
	Branches result = stable ? std::move(*stable) : iterate(*this, std::move(header), nullptr);
	if (firstExit) join(result.no, *firstExit);
	if (result.no)
		path = std::move(*result.no);
	else
		path.reachable = false;
}

void LifetimeChecker::check () {
	const Symbol &sym_context = *lb_job.context;
	Path          p_entry;
	if (lb_job.host) {
		const Handle h_self = fresh(*lb_job.host);
		if (h_self.identity) {
			p_entry.bindings[&sym_context.name] = h_self;
			ObjectFacts &of_self                = p_entry.objects[h_self.identity];
			of_self.lifetime                    = sym_context.kind == SymbolKind::Destructor ? Lifetime::Destroying : Lifetime::Unknown;
			if (lb_job.state) {
				if (const TypeDispatch *td_host = table(*lb_job.host)) {
					const auto it_entry = td_host->states.find(lb_job.state->name.getNameKey());
					if (it_entry != td_host->states.end() && it_entry->second.definition == lb_job.state)
						of_self.active.set(a_analyzer.program.stateIdentity(it_entry->second.selection),
						                   Activation{ .selection  = it_entry->second.selection,
						                               .host       = *lb_job.host,
						                               .directOnly = sym_context.kind != SymbolKind::StateInitializer });
				}
			}
		}
	}
	if (const CallableSignature *cs_callable = callable(sym_context)) {
		for (const ParameterDeclaration &pd_parameter : cs_callable->parameters) {
			if (pd_parameter.defaultValue) {
				Path defaults = p_entry;
				expression(*pd_parameter.defaultValue, defaults);
			}
			store(pd_parameter.name, {}, p_entry);
		}
		if (const auto *cd_declaration = dynamic_cast<const ConstructorDeclaration *>(cs_callable)) {
			arguments(cd_declaration->delegation, p_entry);
			unknownEffect(p_entry);
		}
		if (const FunctionBody *fb_body = cs_callable->executableBody()) {
			if (const BlockBody *bb_body = std::get_if<BlockBody>(&fb_body->value)) statements(bb_body->statements, p_entry);
			if (const ExpressionBody *eb_body = std::get_if<ExpressionBody>(&fb_body->value)) expression(*eb_body->expression, p_entry);
		}
	} else if (sym_context.kind == SymbolKind::StateInitializer) {
		const FunctionBody &fb_body = std::get<const StateInitializerDeclaration *>(sym_context.declaration)->body;
		statements(std::get<BlockBody>(fb_body.value).statements, p_entry);
	} else if (sym_context.kind == SymbolKind::State || sym_context.kind == SymbolKind::StateAttachment) {
		const StateSelectionDeclaration *ss_selection =
		        sym_context.kind == SymbolKind::StateAttachment ?
		                static_cast<const StateSelectionDeclaration *>(std::get<const StateAttachmentDeclaration *>(sym_context.declaration)) :
		                dynamic_cast<const NestedStateDeclaration *>(std::get<const StateBodyDeclaration *>(sym_context.declaration));
		if (ss_selection && ss_selection->initial && ss_selection->initial->payload) expression(*ss_selection->initial->payload, p_entry);
	} else if (sym_context.kind == SymbolKind::Field) {
		if (const ClassFieldDeclaration *const *cf_field = std::get_if<const ClassFieldDeclaration *>(&sym_context.declaration)) {
			if (const ClassDeclaration *cd_declaration = asClass(a_analyzer.declarations.at(&sym_context).owner))
				for (const ClassParameterDeclaration &cp_parameter : cd_declaration->parameters)
					store(cp_parameter.parameter.name, {}, p_entry);
			expression(*(*cf_field)->initializer, p_entry);
		} else if (const EnumFieldDeclaration *const *ef_field = std::get_if<const EnumFieldDeclaration *>(&sym_context.declaration);
		           ef_field && (*ef_field)->defaultValue)
			expression(*(*ef_field)->defaultValue, p_entry);
	} else if (sym_context.kind == SymbolKind::EnumCase) {
		for (const ExpressionPtr &ep_value : std::get<const EnumCaseDeclaration *>(sym_context.declaration)->values) expression(*ep_value, p_entry);
	} else if (const ClassDeclaration *cd_declaration = asClass(&sym_context)) {
		for (const ClassParameterDeclaration &cp_parameter : cd_declaration->parameters) store(cp_parameter.parameter.name, {}, p_entry);
		for (const ClassParentClause &parent : cd_declaration->parents)
			if (parent.constructorArguments)
				for (const CallArgument &arg : *parent.constructorArguments) expression(*arg.expression, p_entry);
	}
}

}

void Analyzer::recordLifetimeBody (LifetimeBody body, bool initializationMayCall) {
	if (initializationMayCall && body.host) m_initializationEffects[*body.host].insert(body.context);
	v_lifetimeBodies.push_back(std::move(body));
}

bool Analyzer::preservesNewReceiver (const ResolvedType &host, const Symbol &constructor) const {
	if (!asClass(host.declaration)) return false;
	// A base constructor may invoke code on the derived instance before its own constructor body starts.
	if (std::ranges::any_of(declarations.at(host.declaration).parents,
	                        [] (const ResolvedType &parent) { return parent.declaration != &objectRoot() && asClass(parent.declaration); }))
		return false;
	const auto it_effects = m_initializationEffects.find(host);
	if (it_effects == m_initializationEffects.end()) return true;
	const auto    it_host     = program.dispatchTables.find(host);
	const Symbol *sym_initial = it_host == program.dispatchTables.end() ? nullptr : it_host->second.initialState;
	return std::ranges::none_of(it_effects->second, [&] (const Symbol *declaration) {
		return declaration == &constructor || declaration == sym_initial || declaration->kind == SymbolKind::Field;
	});
}

void Analyzer::checkLifetimes () {
	// Overloads, generic bodies, state tables, and declaration-site defaults are all available here.
	const OwningListMethods olm_list = owningListMethods(*this, sym_owningList);
	for (const LifetimeBody &lb_body : v_lifetimeBodies) {
		rt_activeAttachment = lb_body.state && !declarations.at(lb_body.state).owner && lb_body.host ? &*lb_body.host : nullptr;
		LifetimeChecker(*this, lb_body, olm_list).check();
	}
	rt_activeAttachment = nullptr;
}

}
