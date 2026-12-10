// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <cde/render.h>
#include <inttypes.h>
#include <limits.h>
#include <runtime.h>
#include <stdio.h>
#include <string.h>

static int writeReport (void *output, const char *text, size_t length) {
	return fwrite(text, 1, length, output) == length ? MU_OK : MU_ERRFILE;
}

void clothRtReportExitAt (int32_t status, const char *code, const char *file, const char *text, size_t length, size_t line, size_t start, size_t end) {
	if (status == 0) return;
	char message[64];
	snprintf(message, sizeof(message), "std::exit called with status %" PRId32, status);
	const bool      hasSource = line && line <= INT_MAX && start < end && end <= length;
	const CdeSource source    = { .name = mu_slice(file), .text = mu_lslice(text, length), .lineOffset = hasSource ? (int)(line - 1) : 0 };
	const CdeLabel  label     = { .start = start, .end = end, .text = mu_literal("exit called here") };
	const CdeReport report    = { .level       = MU_ERROR,
	                              .levelName   = mu_literal("Error"),
	                              .code        = mu_slice(code),
	                              .message     = mu_slice(message),
	                              .sources     = &source,
	                              .sourceCount = hasSource,
	                              .labels      = &label,
	                              .labelCount  = hasSource };
	if (!cdeRenderReport(&report, true, writeReport, stderr)) fprintf(stderr, "[%s] Error: %s\n", code, message);
}
