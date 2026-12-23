#ifndef FLUX_EMBEDDED_H
#define FLUX_EMBEDDED_H

#include <stddef.h>

/* Compiled-in program text: the executable does not read an external layout
 * source or the optional source files in 示例/ at runtime. */
extern const char FLUX_UI_FVL_SOURCE[];
extern const char FLUX_EXAMPLE_ETL[];
extern const char FLUX_EXAMPLE_AGGREGATE[];
extern const char FLUX_EXAMPLE_WEATHER[];
extern const char FLUX_EXAMPLE_TEAM[];
extern const char *const FLUX_EXAMPLE_NAMES[4];
extern const char *const FLUX_EXAMPLE_SOURCES[4];

#endif
