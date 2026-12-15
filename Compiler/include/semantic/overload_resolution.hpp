// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

#include <ast/decl/declarations.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/flow_facts.hpp>

namespace cloth::semantic {

	struct ArgumentProbe {
		std::optional<ExpressionInfo> result;
		FlowState                     before, after;
	};

	struct ArgumentPlacement {
		struct Collection {
			std::size_t first;
			std::size_t count;
			std::size_t parameter;
			bool        formatConsoleText = false;
		};

		std::vector<std::size_t>  destinations;
		std::vector<std::size_t>  omitted;
		std::optional<Collection> collection = {};

		[[nodiscard]] ResolvedType argumentType (const ResultTypes &parameters, std::size_t source) const {
			const auto &type = parameters[destinations[source]];
			return collection && destinations[source] == collection->parameter ? type.element() : type;
		}
	};

	enum class CallRank { Exact, Assignable, Contextual };
	enum class ResultInference { Fixed, Contextual, Defaulted };

	struct CallMatch {
		struct ArgumentTrial {
			FlowState after;
			bool      continues;
		};

		// The overload group passed to bindCall owns the candidate through argument replay and instantiation.
		const Candidate                                 *candidate;
		ArgumentPlacement                                placement;
		ResultTypes                                      parameters;
		Substitutions                                    substitutions;
		const Token                                     *consumedOwner         = nullptr;
		CallRank                                         rank                  = CallRank::Exact;
		bool                                             convertsIntegerToBool = false;
		ResultInference                                  resultInference       = ResultInference::Fixed;
		std::shared_ptr<const std::vector<CallArgument>> groupedArguments      = {};
		std::optional<ArgumentTrial>                     trial                 = {};

		[[nodiscard]] const Symbol &target () const {
			return candidate->overridingMethod ? *candidate->overridingMethod->symbol : *candidate->symbol;
		}

		[[nodiscard]] std::size_t omittedCount () const {
			return placement.omitted.size();
		}

		[[nodiscard]] const ParameterDeclaration &parameterForArgument (std::size_t index) const {
			return callable(*candidate->symbol)->parameters[placement.destinations[index]];
		}
	};

	struct CallSelection {
		CallMatch                  match;
		std::vector<ArgumentProbe> probes;
		// Later arguments can still be checked on an unreachable path after an earlier argument exits.
		FlowState naturalFlow;
		bool      naturalContinues;
	};

}
