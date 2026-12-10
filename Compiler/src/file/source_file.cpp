// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/compiler/Flags.rst

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <ios>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <diagnostics.hpp>
#include <file/source_file.hpp>
#include <util/utf8.hpp>

namespace cloth {

	std::string pathUtf8 (const std::filesystem::path &path) {
		const std::u8string s_utf8 = path.u8string();
		return { s_utf8.begin(), s_utf8.end() };
	}

	std::string_view SourceFile::getLine (std::size_t number) const & noexcept {
		std::string_view remaining = s_contents;
		for (std::size_t current = 1; current < number; ++current) {
			const auto end = remaining.find_first_of("\r\n");
			if (end == remaining.npos) return {};
			remaining.remove_prefix(end + (remaining.substr(end).starts_with("\r\n") ? 2 : 1));
		}
		return number ? remaining.substr(0, remaining.find_first_of("\r\n")) : std::string_view{};
	}

	SourceFile::SourceFile (std::filesystem::path path) :
	    p_path(std::move(path)),
	    s_name(sourceName(p_path)),
	    e_extension(sourceExtension(p_path)),
	    s_contents(readSource(p_path)) {
	}

	SourceFile::SourceFile (std::filesystem::path path, std::string contents, Extension extension) :
	    p_path(std::move(path)),
	    s_name(sourceName(p_path)),
	    e_extension(extension),
	    s_contents(std::move(contents)) {
	}

	/**
	 * The two supported file types are dictated here.
	 * All other file types are rejected.
	 */
	std::string_view toString (const Extension type) {
		switch (type) {
			case ClothObject:
				return "co";
			case Library:
				return "clib";
			default:
				return "UNKNOWN";
		}
	}

	std::string SourceFile::sourceName (const std::filesystem::path &path) {
		const std::string s_name = pathUtf8(path.stem());
		if (s_name.empty() || s_name == ".")
			throw cde::ClothDiagnostic(cde::DiagnosticCode::InvalidPath,
			                           "Invalid source file name '" + pathUtf8(path) + "' (expected a nonempty stem other than '.')");
		return s_name;
	}

	std::string lowercaseExtension (const std::filesystem::path &path) {
		std::string s_suffix = pathUtf8(path.extension());
		for (char &c : s_suffix) {
			if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
		}
		return s_suffix;
	}

	Extension SourceFile::sourceExtension (const std::filesystem::path &path) {
		if (const std::string s_suffix = lowercaseExtension(path); !s_suffix.empty()) {
			const std::string_view s_spelling = std::string_view{ s_suffix }.substr(1);
			for (const auto extension : { ClothObject, Library }) {
				if (s_spelling == toString(extension)) {
					return extension;
				}
			}
		}

		throw std::invalid_argument("Unsupported extension for source file '" + pathUtf8(path) + "' (expected .co or .clib)");
	}

	std::string SourceFile::readSource (const std::filesystem::path &path) {
		std::error_code                    ec;
		const std::filesystem::file_status status = std::filesystem::status(path, ec);
		if (!std::filesystem::is_regular_file(status)) {
			const std::string reason = std::filesystem::status_known(status) ? "expected a regular file" : ec.message();
			throw cde::ClothDiagnostic(cde::DiagnosticCode::SourceRead, "Could not open source file '" + pathUtf8(path) + "': " + reason);
		}

		std::ifstream ifs_input(path, std::ios::binary);
		if (!ifs_input) {
			throw cde::ClothDiagnostic(cde::DiagnosticCode::SourceRead, "Could not open source file '" + pathUtf8(path) + "'");
		}

		std::string s_contents;
		char        c_buffer[4096];
		while (ifs_input.read(c_buffer, sizeof(c_buffer))) {
			s_contents.append(c_buffer, sizeof(c_buffer));
		}
		if (ifs_input.bad() || !ifs_input.eof()) {
			throw cde::ClothDiagnostic(cde::DiagnosticCode::SourceRead, "Could not read source file '" + pathUtf8(path) + "'");
		}
		s_contents.append(c_buffer, static_cast<std::size_t>(ifs_input.gcount()));

		if (const std::size_t st_valid = utf8ValidPrefixLength(s_contents); st_valid != s_contents.size()) {
			throw std::runtime_error("Invalid UTF-8 in source file '" + pathUtf8(path) + "' at byte " + std::to_string(st_valid + 1));
		}
		return s_contents;
	}

}
