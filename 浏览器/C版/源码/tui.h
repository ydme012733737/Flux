#ifndef FLUX_TUI_H
#define FLUX_TUI_H

#include "common.h"
#include "fvl.h"

typedef struct {
    Buf source;
    Buf output;
    Buf status;
    bool help;
    bool last_ok;
    int example;
} FluxApp;

void flux_app_init(FluxApp *app);
void flux_app_free(FluxApp *app);
void flux_app_run(FluxApp *app);
void flux_app_load_example(FluxApp *app, int number);

const char *flux_example_name(int number);
const char *flux_example_source(int number);

bool tui_dump(const FvlLayout *layout, int width, int height, char **frame,
              char **error);
void tui_summary(const FvlLayout *layout, Buf *out);
void tui_check_report(const FvlLayout *layout, Buf *out);
bool tui_interactive(const FvlLayout *layout, int width, int height,
                     char **error);
void tui_terminal_size(int *width, int *height);

#endif
