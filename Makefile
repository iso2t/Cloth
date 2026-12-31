# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

.DEFAULT_GOAL := all
.DELETE_ON_ERROR:
BUILD_DIR ?= build
LLVM_CONFIG ?= llvm-config

ifeq ($(OS),Windows_NT)
PYTHON ?= python
ifeq ($(origin CC),default)
CC := gcc
endif
exe_suffix := .exe
compiler_stack_ldflags := -Wl,--stack,16777216
make_dir = powershell.exe -NoProfile -Command "[void][System.IO.Directory]::CreateDirectory('$(@D)')"
else
PYTHON ?= python3
make_dir = mkdir -p "$(@D)"
endif

program := $(BUILD_DIR)/cloth$(exe_suffix)
seed := Compiler/build/self-host/Bootstrap$(exe_suffix)
seed_tool := Compiler/Bootstrap/seed.py
shuttle_dir := $(BUILD_DIR)/shuttle
shuttle := $(shuttle_dir)/debug/shuttle$(exe_suffix)
cloth_toolchain_triple := $(shell $(CC) $(CPPFLAGS) $(CFLAGS) -dumpmachine)
ifeq ($(cloth_toolchain_triple),)
$(error Cannot determine the runtime target with "$(CC) -dumpmachine")
endif

include Compiler/Stdlib/Makefile
include Compiler/Runtime/Kbuild
include Compiler/Runtime/Makefile
include Compiler/Tests/Makefile

.PHONY: all run seed bootstrap selfhost package-seed
all: $(program)
run: $(program)
	"$(abspath $(program))" --kind library --stdlib "$(stdlib_source)" --src "$(stdlib_source)/Library.co"

.PHONY: docs-check docs-examples
docs-check:
	"$(PYTHON)" -B scripts/docs/check.py

docs-examples: docs-check $(program)
	"$(PYTHON)" -B scripts/docs/examples.py --compiler "$(program)" --shuttle "$(shuttle)"

# Explicitly requesting a seed checks for updates. Incremental builds stay offline.
seed: $(seed)
seed_options :=
ifdef SEED_ARCHIVE
seed_options += --archive "$(SEED_ARCHIVE)"
endif
ifdef SEED_MANIFEST
seed_options += --manifest "$(SEED_MANIFEST)"
endif
ifneq ($(filter seed,$(MAKECMDGOALS)),)
.PHONY: check-release
$(seed): check-release
seed_options += --update
endif
$(seed):
	"$(PYTHON)" $(seed_tool) fetch $(seed_options)

shuttle_inputs := Shuttle/Cargo.toml Shuttle/Cargo.lock $(wildcard Shuttle/src/*.rs)
$(shuttle): $(shuttle_inputs)
	cargo build --locked --manifest-path Shuttle/Cargo.toml --target-dir "$(shuttle_dir)"

# A width override for an additional runtime must never change the host compiler.
host_runtime := $(BUILD_DIR)/lib/cloth/$(cloth_toolchain_triple)/libcloth_runtime.a
ifneq ($(runtime_archive),$(host_runtime))
$(host_runtime):
	+$(MAKE) --no-print-directory RUNTIME_TARGET_BITS=$(runtime_host_bits) "$@"
endif

# Directory timestamps also catch removed compiler and library sources.
compiler_tree = $(1) $(wildcard $(1)/*.co $(1)/*.clib $(1)/*.h $(1)/*.inc) \
                $(foreach d,$(patsubst %/,%,$(wildcard $(1)/*/)),$(call compiler_tree,$(d)))
compiler_sources := $(foreach dir,Frontend Backend Diagnostics Support Runtime/include ThirdParty,$(call compiler_tree,Compiler/$(dir)))
compiler_inputs := $(compiler_sources) $(stdlib_source) $(addprefix $(stdlib_source)/,$(filter %/,$(stdlib_entries))) \
                   Compiler/build.k $(wildcard Compiler/*/module.k) \
                   $(wildcard Compiler/Bootstrap/llvm-link*) Compiler/Bootstrap/toolchain.c \
                   Compiler/Bootstrap/llvm-version.txt $(seed_tool)

# Only an explicit development rebuild can reuse the current driver.
# A bootstrap always starts from the seed, even with both goals requested.
bootstrap selfhost: $(program)
selfhost_driver :=
ifneq ($(filter bootstrap test-bootstrap selfhost,$(MAKECMDGOALS)),)
.PHONY: force-bootstrap
$(program): force-bootstrap
ifneq ($(filter bootstrap test-bootstrap,$(MAKECMDGOALS)),)
compare_stages := $(if $(filter 1,$(BOOTSTRAP_QUICK)),,yes)
else
selfhost_driver := $(wildcard $(program))
endif
endif

$(program): $(if $(selfhost_driver),,$(seed)) $(shuttle) $(host_runtime) $(stdlib_files) $(compiler_inputs) Makefile
	"$(PYTHON)" $(seed_tool) rebuild $(if $(compare_stages),,--single-stage) $(if $(selfhost_driver),--compiler "$(selfhost_driver)") \
		--shuttle "$(shuttle)" --runtime "$(host_runtime)" --output "$(BUILD_DIR)"

# A distribution always compares both stages and bundles this checkout's runtime.
package-seed: $(seed) $(shuttle) $(host_runtime)
	"$(PYTHON)" $(seed_tool) package --shuttle "$(shuttle)" --runtime "$(host_runtime)" \
		--output "$(BUILD_DIR)/seeds"
