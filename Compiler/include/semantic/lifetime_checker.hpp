// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include <ast/expr/class_expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/stmt/loop_control.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/lifetime_path.hpp>

namespace cloth::semantic::lifetime {

		enum class ListOperation { Append, Get, Remove, Clear, Size, Foreach };

		// Resolve exact standard-library overloads once for all lifetime bodies in a program.
		class OwningListMethods {
		public:
				OwningListMethods (const Analyzer &analyzer, const Symbol *listType);
				[[nodiscard]] std::optional<ListOperation> lookup (const Symbol *method) const;
				const Symbol *const                        owner;

		private:
				std::map<const Symbol *, ListOperation> operations;
		};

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

				Handle fresh (const ResolvedType &type);
				Values typedValues (const ExpressionInfo &info);

				void join (OptionalPath &paths, const Path &other) {
						joinPaths(paths, other, id_next);
				}

				void                              access (const Handle &handle, const Path &path, const TokenSpan &span, bool permit, bool &runtime) const;
				[[nodiscard]] const TypeDispatch *table (const ResolvedType &type) const;
				[[nodiscard]] const ResolvedType &stateHost (const Expression &receiver) const;
				void                              changeState (Path &path, Handle handle, const Symbol &selection, const ResolvedType &host, bool leave = false) const;
				void                       selectState (const ExpressionInfo &call, Handle receiver, bool self, const Token &name, Path &path, ReceiverChecks &checks);
				void                       defaults (const ExpressionInfo &call, Path &path) const;
				Handle                     scalar (const Expression &node, Path &path);
				Handle                     projectedOperand (const Expression &source, const std::optional<OperatorSelection> &projection, Path &path, bool &runtime);
				Values                     expression (const Expression &node, Path &path);
				Values                     conditional (const IfExpression &node, Path &path);
				Values                     guardedAccess (const GuardedAccessExpression &node, Path &path);
				void                       binary (const BinaryExpression &node, const ExpressionInfo &info, Path &path, ReceiverChecks &checks);
				Branches                   condition (const Expression &node, Path &path);
				void                       statements (const std::vector<StatementPtr> &body, Path &path);
				void                       statement (const Statement &node, Path &path);
				void                       loop (const LoopStatement &node, Path &path);
				FieldOwner                 arguments (const CallSite &call, Path &path, bool *formatCheck = nullptr, const ExpressionInfo *contract = nullptr);
				void                       formatText (const Expression &operand, Path &path, bool &runtime);
				void                       store (const Token &name, Handle handle, Path &path, bool bindReference = false);
				void                       accessField (FieldOwner field, const Path &path, const TokenSpan &span) const;
				Values                     runDeferred (const FunctionBlockExpression &block, Path &path);
				void                       checkDeferred (const FunctionBlockExpression &block, Path path);
				[[nodiscard]] const Token *binding (const Token &name) const;
				[[nodiscard]] StorageOwner storageOwner (const Expression &target) const;
				void   write (const Statement &node, const Expression &target, const ExpressionPtr &value, const ExpressionPtr &compound, Path &path);
				Values call (const CallSite &node, const ExpressionInfo &info, Path &path, ReceiverChecks &checks, FieldOwner &resultOwner);
				// The visitor evaluates operands and defaults before applying ownership effects.
				Values listCall (ListOperation operation, Identity list, Handle argument, const CallSite &call, const ExpressionInfo &info, Path &path);
				std::optional<std::uint64_t> constantIndex (const Expression &index) const;
				void                         appendOwned (Identity list, Handle item, const CallSite &call, Path &path) const;
				Handle                       readOwned (Identity list, std::optional<std::uint64_t> index, const ResolvedType &type, Path &path);
				void                         destroyOwned (Identity list, const Token &site, Path &path) const;
				void                         deleteObject (Handle handle, const ClassDeletionExpression &deletion, Path &path) const;
		};

}
