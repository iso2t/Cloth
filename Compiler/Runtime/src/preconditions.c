// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// See Documentation/language/guards/Preconditions.rst

#include <runtime.h>
#include <stdio.h>
#include <stdlib.h>

// Keep the callable ABI unchanged. The caller supplies a static location
// after argument evaluation. The callee takes it before running user code,
// so even a recursive call from a predicate has its own location.
const ClothDiagnosticSite *clothRtGuardSite (const ClothDiagnosticSite *site) {
	static _Thread_local const ClothDiagnosticSite *pending;
	const ClothDiagnosticSite                      *previous = pending;
	pending                                                  = site;
	return previous;
}

_Noreturn void clothRtPreconditionFailed (const char *code, const char *message, const ClothDiagnosticSite *caller, const ClothDiagnosticSite *guard) {
	fflush(stdout);
	clothRtReportDiagnostic(code, message, caller, "called here", guard, "precondition declared here");
	exit(1);
}

_Noreturn void clothRtInvariantFailed (const char *code, const char *message, const ClothDiagnosticSite *site, const ClothDiagnosticSite *guard) {
	fflush(stdout);
	clothRtReportDiagnostic(code, message, site, "invariant violated here", guard, "invariant declared here");
	exit(1);
}
