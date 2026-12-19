# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

CXX ?= g++
CXXFLAGS ?= -Wall -Wextra -g
BUILD_DIR ?= build

.DEFAULT_GOAL := all
.DELETE_ON_ERROR:

include Compiler/Kbuild
include Diagnostics/Kbuild
include Backend/Kbuild
include Runtime/Kbuild

ifeq ($(OS),Windows_NT)
ifneq ($(filter default undefined,$(origin CC)),)
CC := gcc
endif
exe_suffix := .exe
# Deep expressions and self-compilation exceed MinGW's default 2 MiB stack.
compiler_stack_ldflags := -Wl,--stack,16777216
driver_ldflags := -municode $(compiler_stack_ldflags)
make_dir = powershell.exe -NoProfile -Command "[void][System.IO.Directory]::CreateDirectory('$(@D)')"
run_path = $(subst /,\,$(abspath $<))
else
make_dir = mkdir -p "$(@D)"
run_path = $(abspath $<)
endif

CC ?= cc
musubi_object := $(BUILD_DIR)/obj/ThirdParty/musubi/musubi_impl.o
utf8proc_object := $(BUILD_DIR)/obj/ThirdParty/utf8proc/utf8proc.o
objects := $(addprefix $(BUILD_DIR)/obj/,$(obj-y)) \
           $(addprefix $(BUILD_DIR)/obj/Diagnostics/,$(diagnostics-obj-y)) \
           $(addprefix $(BUILD_DIR)/obj/Backend/,$(backend-obj-y)) \
           $(musubi_object) $(utf8proc_object)
program := $(BUILD_DIR)/cloth$(exe_suffix)
bootstrap_program := $(BUILD_DIR)/Bootstrap$(exe_suffix)
shuttle_dir := $(BUILD_DIR)/shuttle

include Stdlib/Makefile
include Runtime/Makefile
include Tests/Makefile

.PHONY: all run
all: $(program) runtime

# Build the runtime directly. The runtime packaging target queries the C++ driver.
.PHONY: bootstrap
bootstrap: $(runtime_archive) stdlib
	cargo build --locked --manifest-path Shuttle/Cargo.toml --target-dir "$(shuttle_dir)"
	"$(PYTHON)" Bootstrap/seed.py rebuild $(if $(filter 1,$(BOOTSTRAP_QUICK)),--single-stage) \
		--shuttle "$(shuttle_dir)/debug/shuttle$(exe_suffix)" \
		--runtime "$(runtime_archive)" --output "$(BUILD_DIR)"

run: $(program)
	"$(run_path)" --kind library --stdlib Stdlib/StandardLibrary/src --src Stdlib/StandardLibrary/src/Library.co

$(program): $(objects) Makefile Compiler/Kbuild Diagnostics/Kbuild Backend/Kbuild
	$(CXX) $(LDFLAGS) $(driver_ldflags) $(objects) $(backend_ldlibs) $(LDLIBS) -o "$@"

$(BUILD_DIR)/obj/%.o: Compiler/src/%.cpp Makefile compile_flags.txt
	@$(make_dir)
	$(CXX) @compile_flags.txt $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c "$<" -o "$@"

$(BUILD_DIR)/obj/Diagnostics/cde/diagnostic_reporter.o: private override CPPFLAGS += $(cde_cppflags)
$(BUILD_DIR)/obj/token/numeric_literals.o $(BUILD_DIR)/obj/util/unicode_identifier.o: private override CPPFLAGS += -DUTF8PROC_STATIC

$(BUILD_DIR)/obj/Diagnostics/%.o: Diagnostics/src/%.cpp Makefile compile_flags.txt
	@$(make_dir)
	$(CXX) @compile_flags.txt $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c "$<" -o "$@"

$(BUILD_DIR)/obj/Diagnostics/cde/render.o: Diagnostics/src/cde/render.c Makefile Diagnostics/Kbuild
	@$(make_dir)
	$(CC) -std=c11 $(cde_cppflags) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c "$<" -o "$@"

$(BUILD_DIR)/obj/Backend/%.o: Backend/src/%.cpp Makefile Backend/Kbuild compile_flags.txt
	@$(make_dir)
	$(CXX) @compile_flags.txt $(CPPFLAGS) $(backend_cppflags) $(CXXFLAGS) -MMD -MP -c "$<" -o "$@"

$(musubi_object): ThirdParty/musubi/src/musubi_impl.c Makefile
	@$(make_dir)
	$(CC) -std=c11 $(CPPFLAGS) $(CFLAGS) -DMU_API= -MMD -MP -c "$<" -o "$@"

$(utf8proc_object): ThirdParty/utf8proc/utf8proc.c Makefile
	@$(make_dir)
	$(CC) -std=c11 -DUTF8PROC_STATIC $(CPPFLAGS) $(CFLAGS) -MMD -MP -c "$<" -o "$@"

-include $(objects:.o=.d)
