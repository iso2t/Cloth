// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <memory>
#include <stdexcept>
#include <utility>

#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/stmt/statement.hpp>
#include <ast/stmt/statements.hpp>
#include <token/token.hpp>

namespace cloth {

		ElementAssignmentStatement::ElementAssignmentStatement (std::shared_ptr<const IndexExpression> target, const Token &op, ExpressionPtr value) :
		    target(std::move(target)),
		    op(op),
		    value(std::move(value)),
		    compound(compoundExpression(this->target, op, this->value)) {
		}

		StorageWriteStatement::StorageWriteStatement (ExpressionPtr target, const Token &op, ExpressionPtr value) :
		    target(std::move(target)),
		    op(op),
		    value(std::move(value)),
		    compound(compoundExpression(this->target, op, this->value)) {
		}

		std::pair<ExpressionPtr, ExpressionPtr> updateOperands (const Statement &statement) {
				if (const auto *as_assignment = dynamic_cast<const AssignmentStatement *>(&statement)) {
						const BinaryExpression *be_compound = as_assignment->getCompound();
						if (!be_compound) {
								throw std::logic_error("Expected a compound assignment.");
						}
						return { be_compound->left, be_compound->right };
				}
				if (const auto *us_update = dynamic_cast<const UpdateStatement *>(&statement)) {
						return { us_update->target, nullptr };
				}
				if (const auto *fws_write = dynamic_cast<const StorageWriteStatement *>(&statement)) {
						return { fws_write->target, fws_write->value };
				}
				if (const auto *eas_assignment = dynamic_cast<const ElementAssignmentStatement *>(&statement)) {
						return { eas_assignment->target, eas_assignment->value };
				}
				throw std::logic_error("Expected an update statement.");
		}

}
