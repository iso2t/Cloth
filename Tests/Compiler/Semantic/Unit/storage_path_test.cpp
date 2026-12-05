// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <gtest/gtest.h>

#include <lexer/lexer.hpp>
#include <parser/parser.hpp>
#include <semantic/storage_path.hpp>
#include <semantic/symbol_table.hpp>

namespace cloth::semantic {
		namespace {

				TEST (SemanticStoragePath, DistinguishesWriteCoverageOverlapAndBranchJoins) {
						const SymbolTable  symbols(Parser(Lexer("typedef<struct> Row { int x; int y; }")).parse());
						const Symbol      &row = symbols.getGlobals().at("Row").front();
						const Symbol      *x = &row.members.at("x").front(), *y = &row.members.at("y").front();
						const StoragePlace zero{ .root = &row.name, .path = { IntegerValue{ 0 }, x } };
						const StoragePlace one{ .root = &row.name, .path = { IntegerValue{ 1 }, x } };
						const StoragePlace any{ .root = &row.name, .path = { UnknownIndex{}, x } };
						const StoragePlace otherField{ .root = &row.name, .path = { UnknownIndex{}, y } };
						const StoragePlace wholeRow{ .root = &row.name, .path = { IntegerValue{ 0 } } };

						EXPECT_TRUE(any.covers(zero));
						EXPECT_FALSE(zero.covers(any));
						EXPECT_TRUE(wholeRow.covers(zero, true));
						EXPECT_FALSE(zero.covers(zero, true));
						EXPECT_TRUE(overlappingPaths(zero.path, any.path));
						EXPECT_TRUE(overlappingPaths(any.path, zero.path));
						EXPECT_TRUE(overlappingPaths(zero.path, wholeRow.path));
						EXPECT_FALSE(overlappingPaths(zero.path, one.path));
						EXPECT_FALSE(overlappingPaths(zero.path, otherField.path));
						EXPECT_TRUE(zero.stable());
						EXPECT_FALSE(any.stable());

						const BorrowTarget first{ .aggregateRoot = &row.name, .path = zero.path };
						const BorrowTarget second{ .aggregateRoot = &row.name, .path = one.path };
						EXPECT_EQ(first.commonWith(second).path, any.path);
						EXPECT_EQ(first.commonWith({ .aggregateRoot = &row.name, .path = { IntegerValue{ 0 }, y } }).path, wholeRow.path);
						EXPECT_EQ(first.commonWith({ .aggregateRoot = &x->name, .path = zero.path }), BorrowTarget{});
				}

		}
}
