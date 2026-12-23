#ifndef FLUX_BROWSER_H
#define FLUX_BROWSER_H

#include "fvl.h"

/* Implements "flux browser" (require_out=false) and "flux render"
 * (require_out=true). Arguments exclude the subcommand itself. */
int flux_browser_command(const FvlLayout *layout, int argc, char **argv,
                         bool require_out);

#endif
