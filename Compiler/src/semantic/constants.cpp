// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/source/Visibility.rst

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>

#include <ast/expr/expression.hpp>
#include <ast/expr/expressions.hpp>
#include <ast/expr/provider_expressions.hpp>
#include <ast/expr/struct_expressions.hpp>
#include <ast/stmt/statements.hpp>
#include <semantic/analyzer.hpp>
#include <semantic/body_checker.hpp>
#include <semantic/checked_program.hpp>
#include <semantic/checker.hpp>
#include <semantic/target_layout.hpp>
#include <token/numeric_literals.hpp>
#include <token/token.hpp>

namespace cloth {
	namespace {
		std::partial_ordering compareNumbers (const NumericConstant &left, const NumericConstant &right) {
			if (const auto *integer = std::get_if<IntegerConstant>(&left)) return semantic::compareIntegers(*integer, std::get<IntegerConstant>(right)) <=> 0;
			return std::get<double>(left) <=> std::get<double>(right);
		}
	}

	bool RangeConstant::empty () const {
		const auto order = compareNumbers(lower, upper);
		return upperInclusive ? !(order <= 0) : !(order < 0);
	}

	bool RangeConstant::contains (const NumericConstant &value) const {
		const auto end = compareNumbers(value, upper);
		return compareNumbers(lower, value) <= 0 && (upperInclusive ? end <= 0 : end < 0);
	}

	NumericConstant RangeConstant::field (std::string_view name) const {
		// The standard range declaration has exactly start, end and inclusive.
		if (name == "start") return lower;
		if (name == "end") return upper;
		return IntegerConstant{ .magnitude = { upperInclusive } };
	}
}

namespace cloth::semantic {
	namespace {
		using Words = IntegerValue;

		bool zero (const Words &left) {
			return left.size() == 1 && !left.front();
		}

		void trim (Words &left) {
			while (left.size() > 1 && !left.back()) left.pop_back();
		}

		unsigned bits (const Words &left) {
			return static_cast<unsigned>(32 * (left.size() - 1) + std::bit_width(left.back()));
		}

		int compare (const Words &left, const Words &right) {
			if (left.size() != right.size()) return left.size() > right.size() ? 1 : -1;
			for (std::size_t st_word = left.size(); st_word-- > 0;)
				if (left[st_word] != right[st_word]) return left[st_word] > right[st_word] ? 1 : -1;
			return 0;
		}

		Words add (const Words &left, const Words &right) {
			Words         v_result(std::max(left.size(), right.size()));
			std::uint64_t u64_carry = 0;
			for (std::size_t st_word = 0; st_word < v_result.size(); ++st_word) {
				u64_carry += st_word < left.size() ? left[st_word] : 0u;
				u64_carry += st_word < right.size() ? right[st_word] : 0u;
				v_result[st_word] = static_cast<std::uint32_t>(u64_carry);
				u64_carry >>= 32;
			}
			if (u64_carry) v_result.push_back(1);
			return v_result;
		}

		// The caller establishes a >= b.
		void subtract (Words &left, const Words &right) {
			std::uint64_t u64_borrow = 0;
			for (std::size_t st_word = 0; st_word < left.size(); ++st_word) {
				const std::uint64_t u64_term = u64_borrow + (st_word < right.size() ? right[st_word] : 0u);
				u64_borrow                   = left[st_word] < u64_term;
				left[st_word] -= static_cast<std::uint32_t>(u64_term);
			}
			trim(left);
		}

		IntegerConstant plus (IntegerConstant left, IntegerConstant right) {
			if (left.negative == right.negative) return { .magnitude = add(left.magnitude, right.magnitude), .negative = left.negative };
			if (compare(left.magnitude, right.magnitude) < 0) std::swap(left, right);
			subtract(left.magnitude, right.magnitude);
			return left;
		}

		Words multiply (const Words &left, const Words &right) {
			Words v_result(left.size() + right.size());
			for (std::size_t st_word = 0; st_word < left.size(); ++st_word) {
				std::uint64_t u64_carry = 0;
				for (std::size_t st_factor = 0; st_factor < right.size(); ++st_factor) {
					u64_carry += static_cast<std::uint64_t>(left[st_word]) * right[st_factor] + v_result[st_word + st_factor];
					v_result[st_word + st_factor] = static_cast<std::uint32_t>(u64_carry);
					u64_carry >>= 32;
				}
				v_result[st_word + right.size()] = static_cast<std::uint32_t>(u64_carry);
			}
			trim(v_result);
			return v_result;
		}

		bool bit (const Words &left, const unsigned index) {
			return index / 32 < left.size() && left[index / 32] >> (index % 32) & 1u;
		}

		Words divide (const Words &left, const Words &right, const bool remainder) {
			Words v_quotient(left.size());
			if (right.size() == 1) {
				std::uint64_t u64_remainder = 0;
				for (std::size_t st_word = left.size(); st_word-- > 0;) {
					u64_remainder       = (u64_remainder << 32) | left[st_word];
					v_quotient[st_word] = static_cast<std::uint32_t>(u64_remainder / right[0]);
					u64_remainder %= right[0];
				}
				if (remainder) return { static_cast<std::uint32_t>(u64_remainder) };
			} else {
				Words v_remainder{ 0 };
				for (unsigned u_bit = bits(left); u_bit-- > 0;) {
					unsigned u_carry = bit(left, u_bit);
					for (std::uint32_t &u32_word : v_remainder) {
						const unsigned u_high = u32_word >> 31;
						u32_word              = (u32_word << 1) | u_carry;
						u_carry               = u_high;
					}
					if (u_carry) v_remainder.push_back(u_carry);
					if (compare(v_remainder, right) >= 0) {
						subtract(v_remainder, right);
						v_quotient[u_bit / 32] |= 1u << (u_bit % 32);
					}
				}
				if (remainder) return v_remainder;
			}
			trim(v_quotient);
			return v_quotient;
		}

		Words powerOfTwo (const unsigned exponent) {
			Words v_result(1 + exponent / 32);
			v_result.back() = 1u << (exponent % 32);
			return v_result;
		}

		IntegerConstant wrap (IntegerConstant value, const unsigned width, const bool isUnsigned) {
			const Words v_modulus   = powerOfTwo(width);
			Words      &v_magnitude = value.magnitude;
			if (bits(v_magnitude) > width) {
				v_magnitude.resize((width + 31) / 32);
				if (width % 32) v_magnitude.back() &= (1u << (width % 32)) - 1;
				trim(v_magnitude);
			}
			if (value.negative && !zero(v_magnitude)) {
				Words v_complement = v_modulus;
				subtract(v_complement, v_magnitude);
				v_magnitude = std::move(v_complement);
			}
			value.negative = !isUnsigned && bit(v_magnitude, width - 1);
			if (value.negative) {
				Words v_complement = v_modulus;
				subtract(v_complement, v_magnitude);
				v_magnitude = std::move(v_complement);
			}
			return value;
		}

		IntegerConstant shiftInteger (IntegerConstant value, const Operator op, const unsigned count) {
			const std::size_t offset = count / 32;
			const unsigned    shift  = count % 32;
			Words            &words  = value.magnitude;
			if (op == OShiftLeft) {
				Words result(offset + words.size() + 1);
				for (std::size_t i = 0; i < words.size(); ++i) {
					const std::uint64_t moved = static_cast<std::uint64_t>(words[i]) << shift;
					result[offset + i] |= static_cast<std::uint32_t>(moved);
					result[offset + i + 1] = static_cast<std::uint32_t>(moved >> 32);
				}
				words = std::move(result);
			} else {
				// For negative -m, arithmetic right shift gives -(((m - 1) >> count) + 1).
				if (value.negative) subtract(words, { 1 });
				Words result(words.size() > offset ? words.size() - offset : 1);
				for (std::size_t i = offset; i < words.size(); ++i) {
					const std::uint64_t high = i + 1 < words.size() ? words[i + 1] : 0;
					result[i - offset]       = static_cast<std::uint32_t>(((high << 32) | words[i]) >> shift);
				}
				words = value.negative ? add(result, { 1 }) : std::move(result);
			}
			trim(words);
			return value;
		}

		double roundedFloat (const double value, const unsigned width) {
			if (width == 64) return value;
			if (width == 32) return static_cast<float>(value);
			if (!std::isfinite(value) || value == 0) return value;
			if (std::abs(value) >= 65520) return std::copysign(std::numeric_limits<double>::infinity(), value);
			const double d_step = std::ldexp(1., std::max(-24, std::ilogb(value) - 10));
			return std::nearbyint(value / d_step) * d_step;
		}

		double asFloat (const NumericConstant &constant, const unsigned width) {
			if (const double *v = std::get_if<double>(&constant)) return *v;
			const auto &[magnitude, negative] = std::get<IntegerConstant>(constant);
			const unsigned u_bits = bits(magnitude), u_precision = width == 64 ? 53 : 24;
			const unsigned u_shift      = u_bits > u_precision ? u_bits - u_precision : 0;
			std::uint64_t  u64_mantissa = 0;
			for (unsigned i = u_bits; i-- > u_shift;) u64_mantissa = (u64_mantissa << 1) | bit(magnitude, i);
			if (u_shift && bit(magnitude, u_shift - 1)) {
				bool b_sticky = false;
				for (unsigned i = 0; i + 1 < u_shift && !b_sticky; ++i) b_sticky = bit(magnitude, i);
				if (b_sticky || u64_mantissa & 1) ++u64_mantissa;
			}
			const double f = std::ldexp(static_cast<double>(u64_mantissa), static_cast<int>(u_shift));
			return negative ? -f : f;
		}

		IntegerConstant truncateFloat (const double value) {
			IntegerConstant result{ .magnitude = { 0 }, .negative = value < 0 };
			double          magnitude = std::trunc(std::abs(value));
			for (std::size_t i = 0; magnitude >= 1; ++i) {
				const auto word = static_cast<std::uint32_t>(std::fmod(magnitude, 4294967296.));
				if (i == 0)
					result.magnitude[0] = word;
				else
					result.magnitude.push_back(word);
				magnitude = std::floor(std::ldexp(magnitude, -32));
			}
			if (zero(result.magnitude)) result.negative = false;
			return result;
		}

		// Compare positive decimals by the position of the first significant digit, then by their digits.
		// This is only needed for out-of-range conversions and exact binary16 midpoint decisions.
		std::pair<std::int64_t, std::string> decimalMagnitude (std::string_view text) {
			const auto  marker = text.find_first_of("eE");
			std::string digits(text.substr(0, marker));
			const auto  point = digits.find('.');
			if (point != std::string::npos) digits.erase(point, 1);
			const auto first = digits.find_first_not_of('0');
			if (first == std::string::npos) return { 0, {} };
			const auto   position = static_cast<std::int64_t>(point == std::string::npos ? digits.size() : point) - static_cast<std::int64_t>(first);
			std::int64_t exponent = 0;
			if (marker != std::string::npos) {
				auto power = text.substr(marker + 1);
				if (power.starts_with('+')) power.remove_prefix(1);
				const auto parsed = std::from_chars(power.data(), power.data() + power.size(), exponent);
				// An exponent can exceed the host integer range. Never expand it into a string of zeros.
				constexpr auto limit = std::numeric_limits<std::int64_t>::max();
				if (parsed.ec == std::errc::result_out_of_range) return { power.starts_with('-') ? -limit : limit, {} };
				if (position > 0 && exponent > limit - position) return { limit, {} };
				if (position < 0 && exponent < -limit - position) return { -limit, {} };
			}
			digits.erase(digits.find_last_not_of('0') + 1);
			digits.erase(0, first);
			return { position + exponent, std::move(digits) };
		}

		template <typename T> T parseFloat (std::string_view text) {
			T value{};
			if (const std::from_chars_result fc_result = std::from_chars(text.data(), text.data() + text.size(), value, std::chars_format::general);
			    fc_result.ec == std::errc::result_out_of_range) {
				return decimalMagnitude(text).first <= 0 ? 0 : std::numeric_limits<T>::infinity();
			}
			return value;
		}

		// The language diagnoses a literal divisor or an integer provider, optionally signed.
		bool literalOperand (const Expression &node) {
			if (const auto *ue_unary = dynamic_cast<const UnaryExpression *>(&node)) {
				const Operator o_op = ue_unary->op.getOperator();
				return (o_op == OPlus || o_op == OMinus) && literalOperand(*ue_unary->operand);
			}
			return dynamic_cast<const IntegerLiteral *>(&node) || dynamic_cast<const ProviderAccessExpression *>(&node);
		}

		template <typename T> T arithmetic (const Operator op, T left, T right) {
			switch (op) {
				case OPlus:
					return left + right;
				case OMinus:
					return left - right;
				case OMul:
					return left * right;
				case ODiv:
					return left / right;
				case OMulMul:
					return std::pow(left, right);
				default:
					return std::fmod(left, right);
			}
		}

		double floatingArithmetic (const Operator op, const double left, const double right, const unsigned width) {
			return roundedFloat(width == 64 ? arithmetic(op, left, right) : arithmetic(op, static_cast<float>(left), static_cast<float>(right)), width);
		}

		bool numericComparison (Operator op, const ExpressionInfo &info, const NumericConstant &left, const NumericConstant &right);
	}

	NumericConstant numericStep (const NumericConstant &value, const ResolvedType &type, const Operator op, const TargetLayout layout) {
		if (const auto *integer = std::get_if<IntegerConstant>(&value))
			return wrap(plus(*integer, { .magnitude = { 1 }, .negative = op == OMinusMinus }), type.width ? type.width : layout.sizeBits,
			            type.unsignedInteger());
		if (const auto *real = std::get_if<double>(&value)) return floatingArithmetic(op == OPlusPlus ? OPlus : OMinus, *real, 1., type.width);
		return {};
	}

	int compareIntegers (const IntegerConstant &left, const IntegerConstant &right) {
		if (left.negative != right.negative) return left.negative ? -1 : 1;
		const int i_magnitude = compare(left.magnitude, right.magnitude);
		return left.negative ? -i_magnitude : i_magnitude;
	}

	double floatingLiteral (std::string_view text, const unsigned width) {
		if (width == 32) return parseFloat<float>(text);
		const auto value = parseFloat<double>(text);
		if (width == 64 || !std::isfinite(value) || value == 0 || value > 65520.) return roundedFloat(value, width);
		// A decimal can lie on either side of a half midpoint even when both round to the same double.
		if (const double d_step = std::ldexp(1., std::max(-24, std::ilogb(value) - 10)); std::fmod(value / d_step, 1.) == .5) {
			char             v_decimal[64];
			const char      *p_end = std::to_chars(v_decimal, v_decimal + sizeof(v_decimal), value, std::chars_format::fixed, 25).ptr;
			const auto       order = decimalMagnitude(text) <=> decimalMagnitude(std::string_view(v_decimal, p_end));
			if (order != 0) return roundedFloat(std::nextafter(value, order < 0 ? 0. : std::numeric_limits<double>::infinity()), width);
		}
		return roundedFloat(value, width);
	}

	NumericConstant numericLimit (const ResolvedType &type, const TargetLayout layout, const bool maximum) {
		if (type.floating()) {
			const double d_limit = type.width == 16 ? 65504. : type.width == 32 ? std::numeric_limits<float>::max() : std::numeric_limits<double>::max();
			return maximum ? d_limit : -d_limit;
		}
		const bool b_unsigned = type.unsignedInteger();
		if (!maximum && b_unsigned) return IntegerConstant{ .magnitude = { 0 } };
		Words magnitude = powerOfTwo((type.width ? type.width : layout.sizeBits) - !b_unsigned);
		if (maximum) subtract(magnitude, { 1 });
		return IntegerConstant{ .magnitude = std::move(magnitude), .negative = !maximum };
	}

	void requireFinite (const Expression &operand, const ExpressionFacts &facts, const Code code) {
		const auto it = facts.find(&operand);
		if (it == facts.end()) return;
		if (const double *f = std::get_if<double>(&it->second.numericConstant); f && !std::isfinite(*f))
			fail(code, operand.getSpan(), "A floating range requires finite values");
	}

	void checkNumeric (const Expression &node, ExpressionInfo &result, const ExpressionFacts &facts, TargetLayout layout, NumericCheck mode) {
		if (result.symbol || result.leftContext || result.rightContext || result.types.size() != 1 || !result.fallsThrough) return;
		const ResolvedType &rt_declared = result.types.front();
		const ResolvedType  type        = rt_declared.nullable() ? rt_declared.element() : rt_declared;
		if (type.dependent()) return;
		if (type == ResolvedType(KBoolean)) {
			std::optional<bool> opt_truth;
			if (const auto *be_test = dynamic_cast<const BinaryExpression *>(&node); be_test && result.booleanEquality) {
				const std::optional<bool> opt_left = facts.at(be_test->left.get()).integerTruth(), opt_right = facts.at(be_test->right.get()).integerTruth();
				if (opt_left && opt_right) opt_truth = be_test->op.getOperator() == OEqual ? *opt_left == *opt_right : *opt_left != *opt_right;
			} else if (be_test && result.comparisonType && (result.comparisonType->integer() || result.comparisonType->floating())) {
				const auto &left = facts.at(be_test->left.get()).numericConstant, &right = facts.at(be_test->right.get()).numericConstant;
				if (!std::holds_alternative<std::monostate>(left) && !std::holds_alternative<std::monostate>(right))
					opt_truth = numericComparison(be_test->op.getOperator(), result, left, right);
			} else if (const auto *ce_cast = dynamic_cast<const CastExpression *>(&node)) {
				opt_truth = facts.at(ce_cast->operand.get()).integerTruth();
			} else if (const auto *ue_not = dynamic_cast<const UnaryExpression *>(&node); ue_not && ue_not->op.getOperator() == ONot) {
				if (const std::optional<bool> opt_operand = facts.at(ue_not->operand.get()).integerTruth()) opt_truth = !*opt_operand;
			}
			if (opt_truth) result.numericConstant = IntegerConstant{ .magnitude = { *opt_truth } };
			return;
		}
		if (!type.integer() && !type.floating()) return;
		const unsigned width      = type.width ? type.width : layout.sizeBits;
		const bool     b_unsigned = type.unsignedInteger();
		if (const auto *literal = dynamic_cast<const IntegerLiteral *>(&node)) {
			const IntegerConstant value{ .magnitude = literal->value };
			result.numericConstant = type.floating() ? NumericConstant{ roundedFloat(asFloat(value, width), width) } : NumericConstant{ value };
		} else if (const auto *literalExpr = dynamic_cast<const FloatingPointLiteral *>(&node)) {
			result.numericConstant = floatingLiteral(literalExpr->value, width);
		} else if (const auto *ue_unary = dynamic_cast<const UnaryExpression *>(&node)) {
			const NumericConstant &operand = facts.at(ue_unary->operand.get()).numericConstant;
			const Operator         o_op    = ue_unary->op.getOperator();
			if (const IntegerConstant *i = std::get_if<IntegerConstant>(&operand)) {
				IntegerConstant ic_value = *i;
				if (o_op == OMinus || o_op == OTilde) ic_value.negative = !ic_value.negative;
				// In two's complement, flipping every bit gives -x - 1 at the operand's width.
				if (o_op == OTilde) ic_value = plus(std::move(ic_value), { .magnitude = { 1 }, .negative = true });
				result.numericConstant = wrap(std::move(ic_value), width, b_unsigned);
			} else if (const double *f = std::get_if<double>(&operand))
				result.numericConstant = o_op == OMinus ? -*f : *f;
		} else if (const auto *ce_cast = dynamic_cast<const CastExpression *>(&node)) {
			const NumericConstant &operand = facts.at(ce_cast->operand.get()).numericConstant;
			if (std::holds_alternative<std::monostate>(operand)) return;
			if (type.floating())
				result.numericConstant = roundedFloat(asFloat(operand, width), width);
			else if (const IntegerConstant *i = std::get_if<IntegerConstant>(&operand))
				result.numericConstant = wrap(*i, width, b_unsigned);
			else {
				if (const double value = std::get<double>(operand); std::isfinite(value)) {
					if (const IntegerConstant ic_truncated = truncateFloat(value); wrap(ic_truncated, width, b_unsigned) == ic_truncated) {
						result.numericConstant = ic_truncated;
						return;
					}
				}
				result.invalidNumericCast = true;
			}
		} else if (const auto *be_binary = dynamic_cast<const BinaryExpression *>(&node)) {
			const Operator op       = be_binary->op.getOperator();
			const bool     required = mode == NumericCheck::Required;
			if (!isNumericBinary(op) || (op == OMulMul && type.floating() && !required)) return;
			const NumericConstant &left = facts.at(be_binary->left.get()).numericConstant, &right = facts.at(be_binary->right.get()).numericConstant;
			const IntegerConstant *a = std::get_if<IntegerConstant>(&left), *b = std::get_if<IntegerConstant>(&right);
			// A known count must be checked even when the shifted value is only available at runtime.
			if (b && isShift(op) && (b->negative || b->magnitude.size() > 1 || b->magnitude.front() >= width)) {
				if (mode != NumericCheck::Deferred)
					fail(Code::ShiftCountOutOfRange, be_binary->right->getSpan(),
					     std::format("Shift count must be between 0 and {} for {}", width - 1, type.spelling()));
				return;
			}
			if (type.integer() && b && (op == ODiv || op == OMod)) {
				if (zero(b->magnitude)) {
					if (required || (mode == NumericCheck::Ordinary && literalOperand(*be_binary->right)))
						fail(Code::IntegerZeroDivisor, be_binary->right->getSpan(), "Integer divisor is zero");
					return;
				}
				if (a && !b_unsigned && *a == std::get<IntegerConstant>(numericLimit(type, layout, false)) &&
				    *b == IntegerConstant{ .magnitude = { 1 }, .negative = true }) {
					if (required || (mode == NumericCheck::Ordinary && literalOperand(*be_binary->left) && literalOperand(*be_binary->right)))
						fail(Code::IntegerDivisionOverflow, be_binary->op.getSpan(), "Signed division exceeds the result type");
					return;
				}
			}
			if (std::holds_alternative<std::monostate>(left) || std::holds_alternative<std::monostate>(right)) return;
			if (type.floating()) {
				const double x = asFloat(left, width), y = asFloat(right, width);
				result.numericConstant = floatingArithmetic(op, x, y, width);
			} else if (a && b) {
				IntegerConstant ic_computed;
				if (op == OPlus || op == OMinus)
					ic_computed = plus(*a, { .magnitude = b->magnitude, .negative = b->negative != (op == OMinus) });
				else if (op == OMul)
					ic_computed = { .magnitude = multiply(a->magnitude, b->magnitude), .negative = a->negative != b->negative };
				else if (op == OMulMul) {
					// A computed negative exponent outside a required constant is checked at runtime.
					if (b->negative && !required) return;
					if (b->negative) fail(Code::NegativeExponent, be_binary->right->getSpan(), "An integer exponent must be nonnegative");
					// Work modulo the declared width so intermediate powers never outgrow the type.
					const auto product = [&] (const IntegerConstant &x, const IntegerConstant &y) {
						return wrap({ .magnitude = multiply(x.magnitude, y.magnitude), .negative = x.negative != y.negative }, width, b_unsigned);
					};
					IntegerConstant base = *a;
					ic_computed          = { .magnitude = { 1 } };
					for (unsigned i = 0, count = bits(b->magnitude); i < count; ++i) {
						if (bit(b->magnitude, i)) ic_computed = product(ic_computed, base);
						base = product(base, base);
					}
				} else if (isShift(op)) {
					ic_computed = shiftInteger(*a, op, b->magnitude.front());
				} else if (isBitwiseMask(op)) {
					// Combine the width-limited bit patterns, then restore signedness below.
					ic_computed   = wrap(*a, width, true);
					Words  v_mask = wrap(*b, width, true).magnitude;
					Words &v_bits = ic_computed.magnitude;
					v_bits.resize(std::max(v_bits.size(), v_mask.size()));
					v_mask.resize(v_bits.size());
					for (std::size_t i = 0; i < v_bits.size(); ++i) {
						if (op == OAmpersand)
							v_bits[i] &= v_mask[i];
						else if (op == OPipe)
							v_bits[i] |= v_mask[i];
						else
							v_bits[i] ^= v_mask[i];
					}
					trim(v_bits);
				} else
					ic_computed = { .magnitude = divide(a->magnitude, b->magnitude, op == OMod),
					                .negative  = op == OMod ? a->negative : a->negative != b->negative };
				result.numericConstant = wrap(std::move(ic_computed), width, b_unsigned);
			}
		}
	}

	void BodyChecker::checkConstantMetadataReceiver (const Expression &node) {
		const auto &program = analyzer.program;
		if (const auto *access = dynamic_cast<const ProviderAccessExpression *>(&node)) {
			const ProviderSelection *provider = program.providerFor(*access);
			if (provider &&
			    (provider->kind == ProviderKind::Type || provider->kind == ProviderKind::EnumValues || provider->metadata == MetadataQuery::Element)) {
				if (!provider->typeReceiver) checkConstantMetadataReceiver(*access->receiver);
				return;
			}
		}
		if (const auto *cast = dynamic_cast<const CastExpression *>(&node)) {
			const auto &info = program.expressions.at(cast);
			if (!info.symbol && info.representedType && info.types == program.expressions.at(cast->operand.get()).types) {
				checkConstantMetadataReceiver(*cast->operand);
				return;
			}
		}
		// A value's type can be known even when computing the value requires a call.
		evaluateConstant(node);
	}

	namespace {
		bool comparison (const Operator op, std::partial_ordering order) {
			switch (op) {
				case OEqual:
					return order == 0;
				case ONotEqual:
					return order != 0;
				case OLess:
					return order < 0;
				case OLessEqual:
					return order <= 0;
				case OGreater:
					return order > 0;
				case OGreaterEqual:
					return order >= 0;
				default:
					return false;
			}
		}

		bool numericComparison (Operator op, const ExpressionInfo &info, const NumericConstant &left, const NumericConstant &right) {
			if (info.comparisonType && info.comparisonType->floating()) {
				const unsigned width = info.comparisonType->width;
				return comparison(op, roundedFloat(asFloat(left, width), width) <=> roundedFloat(asFloat(right, width), width));
			}
			return comparison(op, compareIntegers(std::get<IntegerConstant>(left), std::get<IntegerConstant>(right)) <=> 0);
		}
	}

	bool isPrimitiveLiteral (const Expression &node) {
		return dynamic_cast<const NumberLiteral *>(&node) || dynamic_cast<const BooleanLiteral *>(&node) || dynamic_cast<const CharacterLiteral *>(&node) ||
		       dynamic_cast<const StringLiteral *>(&node);
	}

	ConstantValue BodyChecker::evaluateConstant (const Expression &node, std::optional<RangeOperation> parentRange) {
		auto           &program = analyzer.program;
		ExpressionInfo &info   = program.expressions.at(&node);
		const auto      reject = [&] { fail(Code::InvalidConstant, node.getSpan(), "A constant initializer requires a compile-time value"); };
		if (info.symbol && isDeclarationName(node)) {
			if (info.symbol->kind == SymbolKind::Constant) return program.constants.at(info.symbol);
			if (info.symbol->kind == SymbolKind::EnumCase) return info.numericConstant;
		}
		const bool payload = info.symbol && std::holds_alternative<const EnumFieldDeclaration *>(info.symbol->declaration);
		const bool rangeField = program.rangeStruct && info.symbol && info.symbol->kind == SymbolKind::Field &&
		                        program.declarations.at(info.symbol).owner == program.rangeStruct;
		if ((info.symbol && !info.testedType && !payload && !rangeField) || info.leftContext || info.rightContext || info.types.size() != 1 ||
		    !info.fallsThrough || !program.supportsConstant(info.types.front()))
			reject();
		if (const auto *literal = dynamic_cast<const StringLiteral *>(&node)) return literal->value;
		const auto truth = [&] (const Expression &operand) {
			evaluateConstant(operand);
			const std::optional<bool> value = program.expressions.at(&operand).integerTruth();
			if (!value) reject();
			return *value;
		};
		const auto forward = [&] (const Expression &initializer) -> ConstantValue {
			const auto &source = program.expressions.at(&initializer);
			if (!source.fallsThrough || source.types.size() != 1) reject();
			if (info.types.front().convertsIntegerToBool(source.types.front())) {
				info.numericConstant = IntegerConstant{ .magnitude = { truth(initializer) } };
				return info.numericConstant;
			}
			ConstantValue result = evaluateConstant(initializer);
			if (const auto *number = std::get_if<NumericConstant>(&result)) info.numericConstant = *number;
			return result;
		};
		if (rangeField) {
			const auto *field = dynamic_cast<const FieldAccessExpression *>(&node);
			if (!field) reject();
			const auto receiver  = evaluateConstant(*field->receiver);
			info.numericConstant = std::get<RangeConstant>(receiver).field(info.symbol->name.getNameKey());
			return info.numericConstant;
		}
		if (payload) {
			const auto *field = dynamic_cast<const FieldAccessExpression *>(&node);
			if (!field) reject();
			evaluateConstant(*field->receiver);
			const auto *tag = std::get_if<IntegerConstant>(&program.expressions.at(field->receiver.get()).numericConstant);
			if (!tag) reject();
			return forward(enumFieldInitializer(*info.symbol, tag->magnitude.front()));
		}
		if (const auto *conditional = dynamic_cast<const IfExpression *>(&node)) {
			const auto *selected = conditional->otherwise ? &conditional->otherwise->statements : nullptr;
			for (const auto &branch : conditional->branches) {
				if (!truth(*branch.condition)) continue;
				selected = &branch.statements;
				break;
			}
			// All arms were type checked. Only a single expression can supply the selected constant.
			const auto *arm = selected && selected->size() == 1 ? dynamic_cast<const ExpressionStatement *>(selected->front().get()) : nullptr;
			if (!arm) reject();
			return forward(*arm->expression);
		}
		if (program.rangeEndpoint(info.types.front())) {
			const auto endpoint = [&] (const Expression &bound) {
				// Preserve the membership diagnostic for a literal bound already known during type checking.
				const bool membership = parentRange == RangeOperation::Membership && info.range == RangeOperation::Construct &&
				                        std::holds_alternative<double>(program.expressions.at(&bound).numericConstant);
				auto number = evaluateConstant(bound);
				requireFinite(bound, program.expressions, membership ? Code::InvalidRangeMembership : Code::InvalidRangeValue);
				return std::get<NumericConstant>(std::move(number));
			};
			if (const auto *range = dynamic_cast<const BinaryExpression *>(&node); range && info.range == RangeOperation::Construct)
				return RangeConstant{ .lower          = endpoint(*range->left),
				                      .upper          = endpoint(*range->right),
				                      .upperInclusive = range->op.getOperator() == ORangeInclusive };
			if (const auto *literal = dynamic_cast<const StructLiteral *>(&node))
				return RangeConstant{ .lower          = endpoint(*literal->fields[0]),
				                      .upper          = endpoint(*literal->fields[1]),
				                      .upperInclusive = truth(*literal->fields[2]) };
		}
		if (const auto *index = dynamic_cast<const IndexExpression *>(&node)) {
			const auto *access   = dynamic_cast<const ProviderAccessExpression *>(index->array.get());
			const auto *provider = access ? program.providerFor(*access) : nullptr;
			if (!provider || provider->kind != ProviderKind::EnumValues || info.indexed) reject();
			// The built-in values array contains consecutive tags in declaration order.
			evaluateConstant(*index->index);
			const auto *tag = std::get_if<IntegerConstant>(&program.expressions.at(index->index.get()).numericConstant);
			if (!tag) reject();
			const auto count = program.expressions.at(access).types.front().arrayExtent().value();
			if (tag->negative || tag->magnitude.size() != 1 || tag->magnitude.front() >= count)
				fail(Code::InvalidIndex, index->index->getSpan(), "Constant index is outside the enum's case list");
			info.numericConstant = *tag;
		} else if (const auto *test = dynamic_cast<const TypeCheckExpression *>(&node)) {
			if (const auto value = program.valueTests.find(test); value != program.valueTests.end()) return forward(*value->second);
			if (!info.testedType) reject();
			// A built-in test may name a declaration as its target. Its operand must still be a constant.
			evaluateConstant(*test->operand);
			const ResolvedType &source  = program.expressions.at(test->operand.get()).types.front();
			const ResolvedType &target  = *info.testedType;
			const bool          matches = info.primitiveMatchesTest || source == (target.nullable() ? target.element() : target);
			info.numericConstant        = IntegerConstant{ .magnitude = { matches } };
		} else if (const auto *binary = dynamic_cast<const BinaryExpression *>(&node)) {
			const Operator op = binary->op.getOperator();
			if (op == OAnd || op == OOr) {
				const bool left      = truth(*binary->left);
				const bool result    = op == OAnd ? left && truth(*binary->right) : left || truth(*binary->right);
				info.numericConstant = IntegerConstant{ .magnitude = { result } };
				return info.numericConstant;
			}
			if (info.comparisonType == ResolvedType(KTypeinfo) && (op == OEqual || op == ONotEqual)) {
				checkConstantMetadataReceiver(*binary->left);
				checkConstantMetadataReceiver(*binary->right);
				const auto &left  = program.expressions.at(binary->left.get()).representedType;
				const auto &right = program.expressions.at(binary->right.get()).representedType;
				if (!left || !right) reject();
				const bool result    = op == OEqual ? *left == *right : *left != *right;
				info.numericConstant = IntegerConstant{ .magnitude = { result } };
				return info.numericConstant;
			}
			ConstantValue       left  = evaluateConstant(*binary->left, info.range);
			const ConstantValue right = evaluateConstant(*binary->right, info.range);
			if (info.range == RangeOperation::Membership || info.range == RangeOperation::Equal) {
				bool matches;
				if (info.range == RangeOperation::Equal)
					matches = std::get<RangeConstant>(left) == std::get<RangeConstant>(right);
				else if (const auto *range = std::get_if<RangeConstant>(&left))
					matches = range->contains(std::get<NumericConstant>(right));
				else
					matches = std::get<RangeConstant>(right).contains(std::get<NumericConstant>(left));
				info.numericConstant = IntegerConstant{ .magnitude = { op == ONotEqual ? !matches : matches } };
			} else if (auto *text = std::get_if<std::string>(&left)) {
				const auto *other = std::get_if<std::string>(&right);
				if (!other) reject();
				if (op == OPlus) return std::move(*text) + *other;
				if (op != OEqual && op != ONotEqual) reject();
				info.numericConstant = IntegerConstant{ .magnitude = { comparison(op, *text <=> *other) } };
			} else if (isComparison(op) && op != OIdentity && !info.booleanEquality) {
				const bool result    = numericComparison(op, info, std::get<NumericConstant>(left), std::get<NumericConstant>(right));
				info.numericConstant = IntegerConstant{ .magnitude = { result } };
			} else {
				checkNumeric(node, info, program.expressions, program.layout, NumericCheck::Required);
			}
		} else if (const auto *unary = dynamic_cast<const UnaryExpression *>(&node)) {
			evaluateConstant(*unary->operand);
			checkNumeric(node, info, program.expressions, program.layout, NumericCheck::Required);
		} else if (const auto *cast = dynamic_cast<const CastExpression *>(&node)) {
			ConstantValue operand = evaluateConstant(*cast->operand);
			if (info.types == program.expressions.at(cast->operand.get()).types) {
				if (const auto *number = std::get_if<NumericConstant>(&operand)) info.numericConstant = *number;
				return operand;
			}
			checkNumeric(node, info, program.expressions, program.layout, NumericCheck::Required);
			if (info.invalidNumericCast) fail(Code::InvalidCast, node.getSpan(), "Constant conversion is outside the destination type");
		} else if (const auto *access = dynamic_cast<const ProviderAccessExpression *>(&node)) {
			const ProviderSelection *provider = program.providerFor(*access);
			if (!provider) reject();
			if (provider->kind == ProviderKind::EnumName) {
				evaluateConstant(*access->receiver);
				if (auto name = constantEnumName(program.expressions.at(access->receiver.get()))) return std::move(*name);
				reject();
			}
			if (provider->kind == ProviderKind::StringSize) {
				// Even when all arms yield the same text, the guard must be a constant too.
				const ConstantValue text = evaluateConstant(*access->receiver);
				info.numericConstant     = constantStringSize(std::get<std::string>(text));
			} else if (!provider->typeReceiver) {
				// A known size or limit must not hide a runtime call in the receiver.
				checkConstantMetadataReceiver(*access->receiver);
			}
		} else if (!isPrimitiveLiteral(node))
			reject();
		if (std::holds_alternative<std::monostate>(info.numericConstant)) reject();
		return info.numericConstant;
	}
}
