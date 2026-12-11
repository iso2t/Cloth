// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <errno.h>
#include <stdlib.h>
#include_next <time.h>

static inline time_t test_clock (time_t *out) {
	const char  *value   = getenv("CLOTH_TEST_TIME");
	const time_t instant = value ? (time_t)strtoll(value, NULL, 10) : (time_t)-1;
	if (out) *out = instant;
	return instant;
}

#undef time
#define time test_clock

#ifdef _WIN32
#	define localtime_s(out, instant) (getenv("CLOTH_TEST_FAIL_LOCALTIME") ? EINVAL : localtime_s((out), (instant)))
#else
#	define localtime_r(instant, out) (getenv("CLOTH_TEST_FAIL_LOCALTIME") ? NULL : localtime_r((instant), (out)))
#endif
