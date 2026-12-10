// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/driver/Diagnostics.rst
// See Diagnostics/README.rst

#include <algorithm>
#include <cde/render.h>
#include <cstddef>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <cde/cloth_diagnostic.hpp>
#include <cde/diagnostic_code.hpp>
#include <cde/diagnostic_reporter.hpp>
#include <file/source_file.hpp>

namespace cde {
	namespace {

		struct ReportLevel {
			mu_Level         level;
			std::string_view name;
		};

		ReportLevel reportLevel (Severity severity) {
			switch (severity) {
				case Severity::Warning:
					return { .level = MU_WARNING, .name = "Warning" };
				case Severity::Information:
					return { .level = MU_CUSTOM_LEVEL, .name = "Information" };
				case Severity::Hint:
					return { .level = MU_CUSTOM_LEVEL, .name = "Hint" };
				case Severity::Error:
					return { .level = MU_ERROR, .name = "Error" };
			}
			return { .level = MU_ERROR, .name = "Error" };
		}

		struct SourceLine {
			std::size_t offset;
			std::size_t length;
			bool        crlf;
		};

		struct DisplaySource {
			std::string             name;
			std::string             text;
			std::vector<SourceLine> lines;
			mu_Id                   id;

			DisplaySource (const cloth::SourceFile &source, mu_Id id) : id(id) {
				const auto s_path = source.getPath().u8string();
				name.assign(s_path.begin(), s_path.end());

				const std::string_view input = source.getContents();
				text.reserve(input.size());
				std::size_t start = 0;
				for (;;) {
					const auto newline = input.find_first_of("\r\n", start);
					const auto line    = input.substr(start, newline == std::string_view::npos ? newline : newline - start);
					const bool crlf    = newline != std::string_view::npos && input.substr(newline).starts_with("\r\n");
					lines.push_back({ .offset = text.size(), .length = line.size(), .crlf = crlf });
					text.append(line);

					if (newline == std::string_view::npos) {
						break;
					}
					text.push_back('\n');
					start = newline + (crlf ? 2 : 1);
				}
			}

			[[nodiscard]] std::optional<std::size_t> byteOffset (const std::size_t line, const std::size_t column) const {
				if (line == 0 || line > lines.size() || column == 0) {
					return std::nullopt;
				}
				const auto &[oft, length, crlf] = lines[line - 1];
				const auto byte                 = column - 1;
				if (byte > length + crlf) {
					return std::nullopt;
				}
				// Positions on either byte of CRLF map to the display newline.
				const auto offset = oft + std::min(byte, length);
				if (offset < text.size() && (static_cast<unsigned char>(text[offset]) & 0xc0) == 0x80) {
					return std::nullopt;
				}
				return offset;
			}
		};

		mu_Slice slice (std::string_view text) {
			return mu_lslice(text.data(), text.size());
		}

		int appendOutput (void *output, const char *text, std::size_t length) noexcept {
			try {
				static_cast<std::string *>(output)->append(text, length);
				return MU_OK;
			} catch (...) {
				return MU_ERRFILE;
			}
		}

		std::optional<std::string> render (const ClothDiagnostic &diagnostic, const std::string_view code, const ReportLevel &level, bool useStderrStyle) {
			std::unordered_map<const cloth::SourceFile *, DisplaySource> sources;
			std::vector<CdeSource>                                       excerpts;
			std::vector<CdeLabel>                                        labels;
			for (const auto &label : diagnostic.getSourceLabels()) {
				const auto &span = label.span;
				if (!span.source) {
					continue;
				}

				const auto [entry, inserted] = sources.try_emplace(span.source.get(), *span.source, static_cast<mu_Id>(sources.size()));
				const auto &source           = entry->second;
				if (inserted) excerpts.push_back({ slice(source.name), slice(source.text), 0 });

				const auto start = source.byteOffset(span.startLine, span.startCol);
				const auto end   = source.byteOffset(span.endLine, span.endCol);
				if (!start || !end || *start > *end) {
					continue;
				}
				labels.push_back({ source.id, *start, *end, slice(label.text) });
			}

			const auto     &help = diagnostic.getGuidance();
			const CdeReport report{ .level       = level.level,
			                        .levelName   = slice(level.name),
			                        .code        = slice(code),
			                        .message     = slice(diagnostic.getMessage()),
			                        .help        = help ? slice(*help) : mu_Slice{},
			                        .sources     = excerpts.data(),
			                        .sourceCount = excerpts.size(),
			                        .labels      = labels.data(),
			                        .labelCount  = labels.size() };
			std::string     output;
			if (!cdeRenderReport(&report, useStderrStyle, appendOutput, &output)) return std::nullopt;
			return output;
		}

	}

	void DiagnosticReporter::report (const ClothDiagnostic &diagnostic) const {
		const auto code  = toString(diagnostic.getCode());
		const auto level = reportLevel(diagnostic.getSeverity());
		if (const auto output = render(diagnostic, code, level, &os_output == &std::cerr)) {
			os_output << *output;
			return;
		}

		os_output << '[' << code << "] " << level.name << ": " << diagnostic.getMessage() << '\n';
		if (const auto &guidance = diagnostic.getGuidance()) {
			os_output << "Help: " << *guidance << '\n';
		}
	}

}
