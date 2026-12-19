// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
typedef float  meter_sample;
typedef double meter_reading;

meter_sample  meter_negate_sample (meter_sample value);
meter_reading meter_negate_reading (meter_reading value);
double        meter_calibrate (float sample, int count, double offset);
