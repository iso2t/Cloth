// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstddef>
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
				std::vector<std::size_t> destinations;
				std::vector<std::size_t> omitted;
		};

		enum class CallRank { Exact, Assignable, Contextual };

		struct CallMatch {
				// The overload group passed to bindCall owns the candidate through argument replay and instantiation.
				const Candidate  *candidate;
				ArgumentPlacement placement;
				ResultTypes       parameters;
				Substitutions     substitutions;
				CallRank          rank                  = CallRank::Exact;
				bool              convertsIntegerToBool = false;
				bool              resultUsesDefault     = false;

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
