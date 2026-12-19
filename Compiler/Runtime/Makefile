# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# Keep the archive under the C toolchain spelling for existing installations.
cde_cppflags := -ICompiler/Diagnostics/include -ICompiler/ThirdParty/musubi -DMU_API=
RUNTIME_CC ?= $(CC)
RUNTIME_AR ?= $(AR)
runtime_arch := $(firstword $(subst -, ,$(cloth_toolchain_triple)))
runtime_triple := $(cloth_toolchain_triple)
ifneq ($(filter x86_64 amd64 i386 i486 i586 i686,$(runtime_arch)),)
runtime_host_bits := $(if $(filter x86_64 amd64,$(runtime_arch)),64,32)
RUNTIME_TARGET_BITS ?= $(runtime_host_bits)
ifeq ($(filter 32 64,$(RUNTIME_TARGET_BITS)),)
$(error RUNTIME_TARGET_BITS must be 32 or 64)
endif
runtime_cflags := -m$(RUNTIME_TARGET_BITS)
ifneq ($(RUNTIME_TARGET_BITS),$(runtime_host_bits))
runtime_triple := $(patsubst $(runtime_arch)-%,$(if $(filter 32,$(RUNTIME_TARGET_BITS)),i686,x86_64)-%,$(cloth_toolchain_triple))
endif
else ifneq ($(origin RUNTIME_TARGET_BITS),undefined)
$(error Target width overrides for the packaged runtime require an x86 toolchain)
endif

runtime_dir := $(BUILD_DIR)/obj/Runtime/$(runtime_triple)
runtime_members := $(addprefix $(runtime_dir)/,$(runtime-obj-y) render.o musubi_impl.o utf8proc.o)
runtime_archive := $(BUILD_DIR)/lib/cloth/$(runtime_triple)/libcloth_runtime.a

# Read the seed's target without building the compiler. A second make tracks the
# archive by that name, including when a packaged copy needs to be restored.
runtime_target_file := $(runtime_dir)/llvm-target
runtime_target_args := $(if $(RUNTIME_TARGET_BITS),--target-bits $(RUNTIME_TARGET_BITS))
.PHONY: runtime package-runtime
runtime: $(runtime_archive) $(runtime_target_file)
	+@$(MAKE) --no-print-directory package-runtime

$(runtime_target_file): $(seed) Compiler/Runtime/Makefile
	@$(make_dir)
	@"$(abspath $(seed))" --print-target $(runtime_target_args) > "$@"

# A clean dry run has no generated target file yet.
runtime_package_triple := $(or $(strip $(file <$(runtime_target_file))),$(runtime_triple))
runtime_package_archive := $(BUILD_DIR)/lib/cloth/$(runtime_package_triple)/libcloth_runtime.a
package-runtime: $(runtime_package_archive)

ifneq ($(runtime_package_archive),$(runtime_archive))
$(runtime_package_archive): $(runtime_archive)
	@$(make_dir)
ifeq ($(OS),Windows_NT)
	@powershell.exe -NoProfile -Command "Copy-Item -LiteralPath '$<' -Destination '$@' -Force -ErrorAction Stop"
else
	@cp "$<" "$@"
endif
endif

$(runtime_archive): $(runtime_members) Compiler/Runtime/Kbuild
	@$(make_dir)
ifeq ($(OS),Windows_NT)
	@powershell.exe -NoProfile -Command "[System.IO.File]::Delete('$@')"
else
	@$(RM) "$@"
endif
	$(RUNTIME_AR) rcs "$@" $(runtime_members)

$(runtime_dir)/process_diagnostic.o: private override CPPFLAGS += $(cde_cppflags)

$(runtime_dir)/%.o: Compiler/Runtime/src/%.c Compiler/Runtime/Kbuild Compiler/Runtime/Makefile
	@$(make_dir)
	$(RUNTIME_CC) $(runtime_cflags) -std=c11 -ICompiler/Runtime/include -ICompiler/ThirdParty/utf8proc -DUTF8PROC_STATIC $(CPPFLAGS) $(CFLAGS) -MMD -MP -c "$<" -o "$@"

$(runtime_dir)/render.o: Compiler/Diagnostics/src/cde/render.c Compiler/Runtime/Makefile
	@$(make_dir)
	$(RUNTIME_CC) $(runtime_cflags) -std=c11 $(cde_cppflags) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c "$<" -o "$@"

$(runtime_dir)/musubi_impl.o: Compiler/ThirdParty/musubi/src/musubi_impl.c Compiler/Runtime/Makefile
	@$(make_dir)
	$(RUNTIME_CC) $(runtime_cflags) -std=c11 -DMU_API= $(CPPFLAGS) $(CFLAGS) -MMD -MP -c "$<" -o "$@"

$(runtime_dir)/utf8proc.o: Compiler/ThirdParty/utf8proc/utf8proc.c Compiler/Runtime/Makefile
	@$(make_dir)
	$(RUNTIME_CC) $(runtime_cflags) -std=c11 -DUTF8PROC_STATIC $(CPPFLAGS) $(CFLAGS) -MMD -MP -c "$<" -o "$@"

-include $(runtime_members:.o=.d)
