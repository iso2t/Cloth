# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# See Documentation/contributing/Testing.rst
test_root := Compiler/Tests
llvm_query = $(shell "$(LLVM_CONFIG)" $(1))
llvm_libdir := $(call llvm_query,--libdir)
ifneq ($(findstring -msvc,$(call llvm_query,--host-target)),)
llvm_link_flags := "$(llvm_libdir)/LLVM-C.lib"
else
llvm_assembly_targets := $(filter X86 AArch64,$(call llvm_query,--targets-built))
llvm_link_flags := -L"$(llvm_libdir)" $(call llvm_query,--libs --system-libs core analysis native object bitreader linker $(llvm_assembly_targets))
endif

.PHONY: test test-build test-bootstrap test-shuttle test-seed test-parity test-file test-driver
.PHONY: test-lexer test-parser test-semantic test-diagnostics lit-all lit-lexer lit-diagnostics

test-build: $(program)
test: lit-all test-shuttle test-seed
test-bootstrap: test
test-seed:
	"$(PYTHON)" $(test_root)/Support/test_bootstrap_seed.py

# A reference compiler is optional. Both processes see the same source path.
test-parity: $(program)
	"$(PYTHON)" $(test_root)/Support/semantic_cases.py "$(program)" "$(stdlib_source)" \
		--include-pending $(if $(PARITY_REFERENCE),--reference "$(PARITY_REFERENCE)")

test-shuttle: export CLOTHC := $(abspath $(program))
test-shuttle: export CARGO_TARGET_DIR := $(abspath $(shuttle_dir))
test-shuttle: export LIBCLANG_PATH ?= $(if $(filter Windows_NT,$(OS)),$(call llvm_query,--bindir),$(llvm_libdir))
test-shuttle: $(program)
	cargo test --locked --manifest-path Shuttle/Cargo.toml

test-lexer: lit-lexer
test-diagnostics: lit-diagnostics
lit-all: test_input := $(test_root)
test-driver: test_input := $(test_root)/Frontend/Driver
lit-lexer: test_input := $(test_root)/Frontend/Lexer
test-parser: test_input := $(test_root)/Frontend/Parser
test-semantic: test_input := $(test_root)/Frontend/Semantic
lit-diagnostics: test_input := $(test_root)/Diagnostics
test-file: test_input = $(CASE)
test-file: test_file_flag := --single

ifeq ($(BOOTSTRAP_QUICK),1)
lit-all: override export LIT_OPTS := $(LIT_OPTS) --filter-out=(Backend/bootstrap-llvm|Frontend/Driver/bootstrap-lexer)[.]test$$
endif

LIT_COMPILER ?= $(program)
lit_link_tests := lit-all test-driver test-file
# A second x86 runtime needs matching Cloth objects and a matching C linker.
ifneq ($(runtime_triple),$(cloth_toolchain_triple))
$(lit_link_tests): export CLOTH_TEST_TARGET_BITS := $(RUNTIME_TARGET_BITS)
$(lit_link_tests): lit_target_flags := $(runtime_cflags)
endif
$(lit_link_tests): export CLOTH_TEST_LLVM_INCLUDES := --c-include "$(call llvm_query,--includedir)" --c-include "$(call llvm_query,--prefix)/include"
$(lit_link_tests): export CLOTH_TEST_LLVM_LINKER = $(CXX) $(lit_target_flags) $(LDFLAGS) $(compiler_stack_ldflags)
$(lit_link_tests): export CLOTH_TEST_LLVM_LIBS := $(llvm_link_flags) $(LDLIBS)

$(lit_link_tests) lit-lexer lit-diagnostics test-parser test-semantic: $(LIT_COMPILER) $(runtime_archive)
	@"$(PYTHON)" $(test_root)/Support/run_lit.py $(test_file_flag) "$(LIT_COMPILER)" "$(test_input)" \
		--runtime "$(runtime_archive)" --llvm-bindir "$(call llvm_query,--bindir)" --cc $(CC) $(lit_target_flags) $(LDFLAGS)
