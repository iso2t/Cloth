// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/internals/diagnostics/index.rst

#include <cde/render.h>

#include <inttypes.h>
#include <limits.h>
#include <runtime.h>
#include <stdio.h>
#include <string.h>

static int writeReport (void *output, const char *text, size_t length) {
	return fwrite(text, 1, length, output) == length ? MU_OK : MU_ERRFILE;
}

// The operation and the declaration may come from separate objects.
// When both point at the same excerpt, label it twice in a single panel.
void clothRtReportDiagnostic (const char *code, const char *message, const ClothDiagnosticSite *site, const char *label, const ClothDiagnosticSite *related,
                              const char *relatedLabel) {
	const ClothDiagnosticSite *sites[]    = { site, related };
	const char                *messages[] = { label, relatedLabel };
	CdeSource                  sources[2];
	CdeLabel                   labels[2];
	CdeReport                  report = {
		.level = MU_ERROR, .levelName = mu_literal("Error"), .code = mu_slice(code), .message = mu_slice(message), .sources = sources, .labels = labels
	};
	for (size_t i = 0; i < 2; ++i) {
		const ClothDiagnosticSite *s = sites[i];
		if (!s || !s->line || s->line > INT_MAX || s->start >= s->end || s->end > s->length) continue;
		mu_Id source = 0;
		if (!report.sourceCount || site->line != s->line || site->length != s->length || strcmp(site->file, s->file) ||
		    memcmp(site->text, s->text, s->length)) {
			source          = (mu_Id)report.sourceCount++;
			sources[source] = (CdeSource){ .name = mu_slice(s->file), .text = mu_lslice(s->text, s->length), .lineOffset = (int)(s->line - 1) };
		}
		labels[report.labelCount++] = (CdeLabel){ .source = source, .start = s->start, .end = s->end, .text = mu_slice(messages[i]) };
	}
	if (!cdeRenderReport(&report, true, writeReport, stderr)) fprintf(stderr, "[%s] Error: %s\n", code, message);
}

void clothRtReportExitAt (int32_t status, const char *code, const char *file, const char *text, size_t length, size_t line, size_t start, size_t end) {
	if (status == 0) return;
	char message[64];
	snprintf(message, sizeof(message), "std::exit requested status %" PRId32, status);
	const ClothDiagnosticSite site = { file, text, length, line, start, end };
	clothRtReportDiagnostic(code, message, &site, "exit called here", NULL, NULL);
}
