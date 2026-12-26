// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "cloth/abi.h"

struct CLOTH_C_NAME(text);

void clothRtInvalidateArrayBorrows (const void *data);

// A disposer may call back into the runtime. Keep the descriptor inaccessible
// to mutation until every cell from its old buffer has been disposed.
typedef struct ClothArrayCleanupFrame {
	const void                    *descriptor;
	struct ClothArrayCleanupFrame *previous;
} ClothArrayCleanupFrame;

void clothRtArrayCheckMutation (const void *descriptor);
void clothRtArrayBeginCleanup (ClothArrayCleanupFrame *frame, const void *descriptor);
void clothRtArrayEndCleanup (ClothArrayCleanupFrame *frame);

// Writes at most 32 bytes, without a terminator. The value is widened from the supplied IEEE width.
size_t clothRtFormatFloat (char *buffer, double value, int32_t width);

// Internal word operations. The caller validates all three buffers against
// its own capacity. Decimal conversion can need more than two operand widths.
void clothMultiplyWords (uint32_t *product, const uint32_t *left, const uint32_t *right, size_t count);
void clothDivideWords (uint32_t *dividend, uint32_t *divisor, uint32_t *remainder, size_t count, uint32_t signedOperands);

CLOTH_RT_API(_Noreturn void, clothRtError, error, const char *message);
CLOTH_RT_API(_Noreturn void, clothRtErrorBytes, error_bytes, const unsigned char *message, size_t length);

// Offsets are relative to the excerpt, with an exclusive end.
struct ClothDiagnosticSite {
	const char *file, *text;
	size_t      length, line, start, end;
};

void clothRtReportDiagnostic (const char *code, const char *message, const ClothDiagnosticSite *site, const char *label, const ClothDiagnosticSite *related,
                              const char *relatedLabel);
CLOTH_RT_API(const ClothDiagnosticSite *, clothRtGuardSite, precondition_site, const ClothDiagnosticSite *site);
CLOTH_RT_API(_Noreturn void, clothRtInvariantFailed, invariant_failed_at, const char *code, const char *message, const ClothDiagnosticSite *site,
             const ClothDiagnosticSite *guard);
CLOTH_RT_API(_Noreturn void, clothRtPreconditionFailed, precondition_failed_at, const char *code, const char *message, const ClothDiagnosticSite *caller,
             const ClothDiagnosticSite *guard);
CLOTH_RT_API(_Noreturn void, clothRtDivideByZero, divide_by_zero, void);
CLOTH_RT_API(_Noreturn void, clothRtSignedDivisionOverflow, signed_division_overflow, void);
CLOTH_RT_API(_Noreturn void, clothRtNegativeIntegerExponent, negative_integer_exponent, void);
CLOTH_RT_API(_Noreturn void, clothRtShiftCountOutOfRange, shift_count_out_of_range, void);
CLOTH_RT_API(_Noreturn void, clothRtInvalidFloatToInteger, invalid_float_to_integer, void);
CLOTH_RT_API(_Noreturn void, clothRtNonFiniteRangeEndpoint, non_finite_range_endpoint, void);
CLOTH_RT_API(_Noreturn void, clothRtNonFiniteRangeStep, non_finite_range_step, void);
CLOTH_RT_API(_Noreturn void, clothRtAmbiguousEquality, ambiguous_equality, void);
CLOTH_RT_API(_Noreturn void, clothRtArrayIndexOutOfBounds, array_index_out_of_bounds, void);
CLOTH_RT_API(_Noreturn void, clothRtArrayLengthMismatch, array_length_mismatch, void);
CLOTH_RT_API(_Noreturn void, clothRtArrayCapacityOverflow, array_capacity_overflow, void);
CLOTH_RT_API(_Noreturn void, clothRtIdentityExhausted, identity_exhausted, void);
CLOTH_RT_API(_Noreturn void, clothRtArrayAllocationFailed, array_allocation_failed, void);
CLOTH_RT_API(_Noreturn void, clothRtStalledRange, stalled_range, void);

CLOTH_RT_API(size_t, clothRtIntegerZeros, integer_zeros, const unsigned char *bits, uint32_t width, uint8_t leading);
CLOTH_RT_API(void, clothRtMulWords, mul_words, uint32_t *product, const uint32_t *left, const uint32_t *right, uint32_t wordCount);
CLOTH_RT_API(void, clothRtDivmodWords, divmod_words, uint32_t *dividend, uint32_t *divisor, uint32_t *remainder, const uint32_t wordCount,
             const uint32_t signedOperands);

CLOTH_RT_API(struct CLOTH_C_NAME(text) *, clothRtProcessArguments, process_arguments, int argc, char **argv, size_t *count);
CLOTH_RT_API(void, clothRtReleaseArguments, release_arguments, struct CLOTH_C_NAME(text) * arguments, size_t count);

CLOTH_RT_API(void, clothRtReportExit, report_exit, int32_t status, const unsigned char *report, size_t length);
CLOTH_RT_API(void, clothRtReportExitAt, report_exit_at, int32_t status, const char *code, const char *file, const char *text, size_t length, size_t line,
             size_t start, size_t end);
CLOTH_RT_API(_Noreturn void, clothRtExit, exit, int32_t status);
CLOTH_RT_API(_Noreturn void, clothRtExitMessage, exit_message, int32_t status, const unsigned char *data, size_t length);
