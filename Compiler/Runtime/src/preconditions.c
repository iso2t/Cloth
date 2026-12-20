// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/expressions/Calls.rst

#include <runtime.h>
#include <stdio.h>
#include <stdlib.h>

// Keep the callable ABI unchanged. The caller supplies a static location
// after argument evaluation. The callee takes it before running user code,
// so even a recursive call from a predicate has its own location.
const char *clothRtGuardSite (const char *site) {
	static _Thread_local const char *pending;
	const char *previous = pending;
	pending = site;
	return previous;
}

_Noreturn void clothRtPreconditionFailed (const char *message, const char *caller) {
	fflush(stdout);
	fprintf(stderr, "Cloth runtime error: %s\n", message);
	if (caller) fprintf(stderr, "  Called from %s\n", caller);
	exit(1);
}

_Noreturn void clothRtInvariantFailed (const char *message, const char *site) {
	fflush(stdout);
	fprintf(stderr, "Cloth runtime error: %s\n  Violated at %s\n", message, site);
	exit(1);
}
