// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/internals/diagnostics/index.rst

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#	define _POSIX_C_SOURCE 200809L
#endif

#include <cde/render.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#	include <windows.h>
#else
#	include <langinfo.h>
#	include <locale.h>
#	include <unistd.h>
#	ifdef __APPLE__
#		include <xlocale.h>
#	endif
#endif

static void configure (mu_Config *config, bool useStderrStyle) {
	mu_initconfig(config);
	config->index_type = MU_INDEX_BYTE;
	config->char_set   = mu_ascii();
	config->color      = NULL;
	const char *term   = getenv("TERM");
	if (!useStderrStyle || (term && strcmp(term, "dumb") == 0)) return;

	const char *noColor = getenv("NO_COLOR");
	bool        color   = !noColor || !*noColor;
#ifdef _WIN32
	DWORD mode;
	if (!GetConsoleMode(GetStdHandle(STD_ERROR_HANDLE), &mode)) return;
	if (GetConsoleOutputCP() == CP_UTF8) config->char_set = mu_unicode();
	color = color && (mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
#else
	if (!isatty(STDERR_FILENO)) return;
	locale_t locale = newlocale(LC_CTYPE_MASK, "", NULL);
	if (locale) {
		if (strcmp(nl_langinfo_l(CODESET, locale), "UTF-8") == 0) config->char_set = mu_unicode();
		freelocale(locale);
	}
#endif
	if (color) config->color = mu_default_color;
}

bool cdeRenderReport (const CdeReport *diagnostic, bool useStderrStyle, mu_Writer *writer, void *output) {
	mu_Report *report = mu_new(NULL, NULL);
	if (!report) return false;
	mu_Config config;
	configure(&config, useStderrStyle);
	mu_config(report, &config);
	mu_title(report, diagnostic->level, diagnostic->levelName, diagnostic->message);
	mu_code(report, diagnostic->code);
	if (diagnostic->help.p) mu_help(report, diagnostic->help);

	mu_Cache *cache    = NULL;
	bool      rendered = false;
	for (size_t i = 0; i < diagnostic->sourceCount; ++i) {
		const CdeSource *source = &diagnostic->sources[i];
		mu_Source       *entry  = mu_addmemory(&cache, source->text, source->name);
		if (!entry) goto done;
		mu_sourceoffset(entry, source->lineOffset);
	}
	// Musubi also requires an initialized cache for reports without source labels.
	if (!cache && !mu_addmemory(&cache, mu_literal(""), mu_literal(""))) goto done;
	for (size_t i = 0; i < diagnostic->labelCount; ++i) {
		const CdeLabel *label = &diagnostic->labels[i];
		mu_label(report, label->start, label->end, label->source);
		mu_message(report, label->text, 0);
		if (i == 0) mu_primary(report);
	}
	mu_writer(report, writer, output);
	rendered = mu_render(report, cache) == MU_OK;
done:
	mu_delete(report);
	mu_delcache(cache);
	return rendered;
}
