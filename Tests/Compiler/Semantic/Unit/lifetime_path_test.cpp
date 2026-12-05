// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <gtest/gtest.h>

#include <semantic/lifetime_path.hpp>
#include <token/token.hpp>

namespace cloth::semantic::lifetime {
		namespace {

				TEST (SemanticLifetimePath, PreservesAliasesAndCommonOwnershipAcrossAJoin) {
						const Token a("a", TokenType::Identifier, {}), b("b", TokenType::Identifier, {});
						Path        left, right;
						left.bindings[&a] = left.bindings[&b] = { .identity = 1, .presence = Presence::Present };
						right.bindings[&a] = right.bindings[&b] = { .identity = 2, .presence = Presence::Unknown };
						left.objects[1].ownership = right.objects[2].ownership = Ownership{ .list = 3, .acquiredAt = nullptr };
						left.objects[1].lifetime                               = Lifetime::Live;

						OptionalPath joined = left;
						Identity     next   = 4;
						joinPaths(joined, right, next);
						const Handle merged = joined->bindings.at(&a);
						EXPECT_EQ(merged.identity, 4u);
						EXPECT_EQ(joined->bindings.at(&b), merged);
						EXPECT_EQ(merged.presence, Presence::Unknown);
						EXPECT_EQ(object(merged.identity, *joined).ownership, left.objects.at(1).ownership);
						EXPECT_EQ(object(merged.identity, *joined).lifetime, Lifetime::Unknown);

						OptionalPath renamed = left;
						joinPaths(renamed, right, next);
						EXPECT_NE(merged.identity, renamed->bindings.at(&a).identity);
						EXPECT_TRUE(equivalentAtLoopHeader(*joined, *renamed, {}));
						renamed->bindings.at(&b).identity = 0;
						EXPECT_FALSE(equivalentAtLoopHeader(*joined, *renamed, {}));
				}

		}
}
