// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/expressions/Operators.rst

#include <cloth/float.h>

#include <math.h>

// Keep the libm dependency separate from the four basic operations.
// Integer powers round each product at the operand width. Fractional
// powers follow the host pow implementation at binary64 precision.
void clothRtFloatPower (void *out, const void *base, const void *exponent, uint32_t width) {
	if (clothFloatIntegerPower(out, base, exponent, width)) return;
	double a, b;
	clothRtFloatCast(&a, 64, ClothBinary, base, width, ClothBinary);
	clothRtFloatCast(&b, 64, ClothBinary, exponent, width, ClothBinary);
	double value = pow(a, b);
	clothRtFloatCast(out, width, ClothBinary, &value, 64, ClothBinary);
}
