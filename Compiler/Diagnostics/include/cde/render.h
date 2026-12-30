// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/internals/diagnostics/index.rst

#pragma once

#include <musubi.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
	mu_Slice name, text;
	int      lineOffset; // Number of source lines preceding this excerpt.
} CdeSource;

typedef struct {
	mu_Id    source;
	size_t   start, end; // Byte offsets into the source, with an exclusive end.
	mu_Slice text;
} CdeLabel;

typedef struct {
	mu_Level         level;
	mu_Slice         levelName, code, message, help;
	const CdeSource *sources;
	size_t           sourceCount;
	const CdeLabel  *labels;
	size_t           labelCount;
} CdeReport;

// The first label is primary. Source and label slices are borrowed for this call.
bool cdeRenderReport (const CdeReport *diagnostic, bool useStderrStyle, mu_Writer *writer, void *output);

#ifdef __cplusplus
}
#endif
