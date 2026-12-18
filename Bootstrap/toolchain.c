// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The compiler's configured toolchain can differ from the LLVM SDK's host.
const char *cloth_bootstrap_toolchain_triple(void) {
	return CLOTH_TOOLCHAIN_TRIPLE;
}
