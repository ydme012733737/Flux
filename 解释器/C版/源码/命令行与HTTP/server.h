#ifndef FLUX_SERVER_H
#define FLUX_SERVER_H

#include "fvl.h"

#include <stdint.h>

/* Bind 127.0.0.1:port and serve until the process is terminated. On bind
 * failure returns false and sets *error to a newly allocated message. */
bool flux_serve(uint16_t port, const FvlLayout *ui_layout, char **error);

#endif
