// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <algorithm>
#include <set>
#include <utility>

#include <semantic/analyzer.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/resolved_type.hpp>

namespace cloth::semantic {

		// Visit a nominal type and its substituted ancestors until one matches.
		template <typename Matches> bool hasTypeView (const Analyzer &analyzer, const ResolvedType &actual, Matches matches) {
				std::set<ResolvedType> s_seen;
				ResultTypes            v_pending{ actual };
				while (!v_pending.empty()) {
						const ResolvedType rt_type = std::move(v_pending.back());
						v_pending.pop_back();
						if (!s_seen.insert(rt_type).second) continue;
						if (matches(rt_type)) return true;
						const Substitutions m_arguments = analyzer.argumentsOf(rt_type);
						for (const ResolvedType &rt_pattern : analyzer.declarations.at(rt_type.declaration).parents) {
								ResolvedType rt_parent = analyzer.substitute(rt_pattern, m_arguments);
								if (rt_parent.declaration) v_pending.push_back(std::move(rt_parent));
						}
				}
				return false;
		}

		// A symbolic type argument can take on a concrete type when the class is instantiated.
		inline bool possibleView (const ResolvedType &expected, const ResolvedType &view) {
				if (!expected.dependent() && !view.dependent()) return expected == view;
				if (expected.parameter || view.parameter) return true;
				return expected.declaration == view.declaration && expected.name == view.name && expected.width == view.width && expected.suffixes == view.suffixes &&
				       std::ranges::equal(expected.arguments(), view.arguments(), possibleView);
		}
}
