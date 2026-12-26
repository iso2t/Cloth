// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

typedef struct ClothDiagnosticSite ClothDiagnosticSite;

#define CLOTH_C_NAME(name)              cloth_##name
#define CLOTH_ABI_STRINGIFY_IMPL(value) #value
#define CLOTH_ABI_STRINGIFY(value)      CLOTH_ABI_STRINGIFY_IMPL(value)
#define CLOTH_RT_SYMBOL(symbol)         CLOTH_ABI_STRINGIFY(cloth_rt_##symbol)

// Keep the C spellings stable. Objects using a different ClothText layout must fail at link time.
// NOLINTBEGIN(readability-identifier-naming) -- These aliases preserve the published C function names.
#define cloth_rt_decode_utf8           cloth_rt_decode_utf8_v2
#define cloth_rt_text_join             cloth_rt_text_join_v2
#define cloth_rt_text_write            cloth_rt_text_write_v2
#define cloth_rt_text_write_error      cloth_rt_text_write_error_v2
#define cloth_rt_text_input            cloth_rt_text_input_v2
#define cloth_rt_text_integer          cloth_rt_text_integer_v2
#define cloth_rt_text_float            cloth_rt_text_float_v2
#define cloth_rt_text_char             cloth_rt_text_char_v2
#define cloth_rt_text_from_chars       cloth_rt_text_from_chars_v2
#define cloth_rt_text_case             cloth_rt_text_case_v2
#define cloth_rt_text_at               cloth_rt_text_at_v2
#define cloth_rt_text_substring        cloth_rt_text_substring_v2
#define cloth_rt_text_find             cloth_rt_text_find_v2
#define cloth_rt_text_matches          cloth_rt_text_matches_v2
#define cloth_rt_text_affix            cloth_rt_text_affix_v2
#define cloth_rt_text_trim             cloth_rt_text_trim_v2
#define cloth_rt_text_chars            cloth_rt_text_chars_v2
#define cloth_rt_text_split            cloth_rt_text_split_v2
#define cloth_rt_text_replace          cloth_rt_text_replace_v2
#define cloth_rt_path_directory_status cloth_rt_path_directory_status_v2
#define cloth_rt_path_read_directory   cloth_rt_path_read_directory_v2
#define cloth_rt_directory_open        cloth_rt_directory_open_v2
#define cloth_rt_directory_read        cloth_rt_directory_read_v2
#define cloth_rt_file_open             cloth_rt_file_open_v2
#define cloth_rt_file_open_write       cloth_rt_file_open_write_v2
#define cloth_rt_process_arguments     cloth_rt_process_arguments_v2
#define cloth_rt_release_arguments     cloth_rt_release_arguments_v2
// NOLINTEND(readability-identifier-naming)

// C clients and generated objects use cloth_rt_* symbols. Both C spellings below name
// the same function. An explicit assembler label includes the target's C symbol prefix.
#if defined(__GNUC__) || defined(__clang__)
#	define CLOTH_RT_API(result, name, symbol, ...) \
		result cloth_rt_##symbol(__VA_ARGS__);      \
		result name(__VA_ARGS__) __asm__(CLOTH_ABI_STRINGIFY(__USER_LABEL_PREFIX__) CLOTH_RT_SYMBOL(symbol))
#else
// Other C toolchains can consume the packaged runtime through its original public names.
#	define CLOTH_RT_API(result, name, symbol, ...) result cloth_rt_##symbol(__VA_ARGS__)
#endif
