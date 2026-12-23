#include "browser.h"
#include "common.h"
#include "embedded.h"
#include "flux.h"
#include "fvl.h"
#include "server.h"
#include "tui.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define DEFAULT_PORT 8117

static void print_usage(void) {
    printf(
        "Flux 0.4.0 — ett generellt svenskt programmeringsspråk med en C-byggd ANSI-terminal\n"
        "\n"
        "USAGE\n"
        "  flux                        Start the Flux GRAF terminal browser\n"
        "  flux ui                     Start the interactive terminal browser\n"
        "  flux ui --dump              Print one plain-text frame (no ANSI)\n"
        "  flux ui --width N --height N\n"
        "                              Set the terminal frame size (1–300)\n"
        "  flux ui --source            Print the embedded FVL layout program\n"
        "  flux ui --check             Parse/evaluate FVL and print the layout summary\n"
        "  flux browser                Open the self-drawn C graphical browser\n"
        "  flux render --out F.ppm     Render one self-drawn frame to a PPM file\n"
        "    [--width N --height N] [--example N] [--keys TEXT]\n"
        "                              Replay keys, then export the frame\n"
        "  flux run <file.flx>         Evaluate a Flux program file\n"
        "  flux eval '<source>'        Evaluate Flux source text\n"
        "  flux graph <file.flx>       Print the dependency graph as JSON\n"
        "  flux serve [--port N]       Serve the API on 127.0.0.1:%d\n"
        "  flux --help                 Show this help\n"
        "\n"
        "FRONT-END LANGUAGE\n"
        "  Flux View Language (FVL, .fvl) is implemented in C by\n"
        "  解释器/C版/源码/FVL核心/fvl.c\n"
        "  (lexer, parser, AST, evaluator). Its layout program and four examples\n"
        "  are compiled into this executable; no runtime script or host file is needed.\n"
        "  Double-click Flux.app on macOS for the self-drawn interactive window.\n"
        "\n"
        "TUI COMMANDS (Swedish)\n"
        "  kör         Run the source in the editor\n"
        "  exempel N   Load and run example 1–4\n"
        "  rensa       Clear the output panel\n"
        "  hjälp       Show the command help\n"
        "  redigera    Multi-line edit; finish with :slut\n"
        "  avsluta     Leave the terminal browser\n"
        "\n"
        "ENVIRONMENT\n"
        "  FLUX_PORT                  Default port for 'flux serve' (default %d)\n"
        "  COLUMNS / LINES            Initial interactive terminal size\n"
        "\n"
        "EXAMPLES\n"
        "  flux ui\n"
        "  flux ui --dump --width 100 --height 30\n"
        "  flux browser\n"
        "  flux render --out frame.ppm --width 900 --height 620\n"
        "  flux render --out after.ppm --keys 'k\\u00f6r\\n'\n"
        "  flux run 示例/etl.flx\n"
        "  flux eval 'skriv(1 + 2 * 3)'\n"
        "  flux serve --port 8117\n",
        DEFAULT_PORT, DEFAULT_PORT);
}

static void print_fvl_error(const FvlError *error) {
    fprintf(stderr, "FVL error [line %d]: %s\n", error->line,
            error->message == NULL ? "okänt fel" : error->message);
}

static bool load_ui_layout(FvlLayout *layout) {
    FvlError error;
    fvl_error_init(&error);
    if (!fvl_run(FLUX_UI_FVL_SOURCE, layout, &error)) {
        print_fvl_error(&error);
        fvl_error_free(&error);
        return false;
    }
    fvl_error_free(&error);
    return true;
}

static bool parse_dimension(const char *text, const char *flag, int *out,
                            char **error) {
    if (text == NULL || text[0] == '\0' ||
        !(((text[0] == '+' || text[0] == '-') && text[1] >= '0' &&
           text[1] <= '9') || (text[0] >= '0' && text[0] <= '9'))) {
        Buf message;
        buf_init(&message);
        buf_printf(&message,
                   "invalid %s '%s': expected a number between 1 and 300",
                   flag, text == NULL ? "" : text);
        *error = buf_take(&message);
        return false;
    }
    errno = 0;
    char *end = NULL;
    long value = strtol(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || value < 1 ||
        value > 300) {
        Buf message;
        buf_init(&message);
        buf_printf(&message,
                   "invalid %s '%s': expected a number between 1 and 300",
                   flag, text);
        *error = buf_take(&message);
        return false;
    }
    *out = (int)value;
    return true;
}

static bool parse_frame_options(int argc, char **argv, int *width, int *height,
                                bool *dump, char **error) {
    *width = -1;
    *height = -1;
    *dump = false;
    *error = NULL;
    for (int i = 0; i < argc; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "--dump") == 0) {
            *dump = true;
        } else if (strncmp(arg, "--width=", 8) == 0) {
            if (!parse_dimension(arg + 8, "--width", width, error)) return false;
        } else if (strncmp(arg, "--height=", 9) == 0) {
            if (!parse_dimension(arg + 9, "--height", height, error)) return false;
        } else if (strcmp(arg, "--width") == 0 ||
                   strcmp(arg, "--height") == 0) {
            if (i + 1 >= argc) {
                Buf message;
                buf_init(&message);
                buf_printf(&message, "'%s' requires a number", arg);
                *error = buf_take(&message);
                return false;
            }
            bool is_width = strcmp(arg, "--width") == 0;
            if (!parse_dimension(argv[++i], arg,
                                 is_width ? width : height, error)) {
                return false;
            }
        } else {
            Buf message;
            buf_init(&message);
            buf_printf(&message, "unknown ui option '%s'", arg);
            *error = buf_take(&message);
            return false;
        }
    }
    return true;
}

static int run_ui(int argc, char **argv) {
    if (argc == 1 && strcmp(argv[0], "--source") == 0) {
        fputs(FLUX_UI_FVL_SOURCE, stdout);
        return 0;
    }
    if (argc == 1 && strcmp(argv[0], "--check") == 0) {
        FvlLayout layout;
        if (!load_ui_layout(&layout)) return 2;
        Buf report;
        buf_init(&report);
        tui_check_report(&layout, &report);
        (void)fwrite(report.data, 1, report.len, stdout);
        buf_free(&report);
        fvl_layout_free(&layout);
        return 0;
    }

    int width = -1, height = -1;
    bool dump = false;
    char *message = NULL;
    if (!parse_frame_options(argc, argv, &width, &height, &dump, &message)) {
        fprintf(stderr, "Flux error [line 0]: %s\n", message);
        free(message);
        return 1;
    }

    if (dump) {
        int w = width > 0 ? width : 90;
        int h = height > 0 ? height : 24;
        if (w < 80 || h < 24) {
            fprintf(stderr,
                    "Flux error [line 0]: ui frame must be at least 80x24\n");
            return 1;
        }
        FvlLayout layout;
        if (!load_ui_layout(&layout)) return 2;
        char *frame = NULL;
        char *error = NULL;
        bool ok = tui_dump(&layout, w, h, &frame, &error);
        if (!ok) {
            fprintf(stderr, "Flux error [line 0]: %s\n",
                    error == NULL ? "okänt fel" : error);
        } else {
            fputs(frame, stdout);
        }
        free(frame);
        free(error);
        fvl_layout_free(&layout);
        return ok ? 0 : 1;
    }

    int default_width = 90, default_height = 24;
    tui_terminal_size(&default_width, &default_height);
    int w = width > 0 ? width : default_width;
    int h = height > 0 ? height : default_height;
    if (w < 80) w = 80;
    if (h < 24) h = 24;
    FvlLayout layout;
    if (!load_ui_layout(&layout)) return 2;
    char *error = NULL;
    bool ok = tui_interactive(&layout, w, h, &error);
    if (!ok) {
        fprintf(stderr, "Flux error [line 0]: %s\n",
                error == NULL ? "okänt fel" : error);
    }
    free(error);
    fvl_layout_free(&layout);
    return ok ? 0 : 1;
}

static int run_browser_command(int argc, char **argv, bool require_out) {
    FvlLayout layout;
    if (!load_ui_layout(&layout)) return 2;
    int result = flux_browser_command(&layout, argc, argv, require_out);
    fvl_layout_free(&layout);
    return result;
}

static bool read_source_file(const char *path, char **source, size_t *length,
                             char **error) {
    *source = NULL;
    *length = 0;
    *error = NULL;
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        int saved = errno;
        Buf message;
        buf_init(&message);
        buf_printf(&message, "cannot read '%s': %s (os error %d)", path,
                   strerror(saved), saved);
        *error = buf_take(&message);
        return false;
    }
    Buf data;
    buf_init(&data);
    unsigned char chunk[4096];
    for (;;) {
        size_t n = fread(chunk, 1, sizeof(chunk), file);
        if (n > 0) buf_append_bytes(&data, chunk, n);
        if (n < sizeof(chunk)) {
            if (ferror(file)) {
                int saved = errno;
                fclose(file);
                buf_free(&data);
                Buf message;
                buf_init(&message);
                buf_printf(&message, "cannot read '%s': %s (os error %d)", path,
                           strerror(saved), saved);
                *error = buf_take(&message);
                return false;
            }
            break;
        }
    }
    fclose(file);
    if (!utf8_valid(data.data == NULL ? "" : data.data, data.len)) {
        buf_free(&data);
        Buf message;
        buf_init(&message);
        buf_printf(&message,
                   "cannot read '%s': stream did not contain valid UTF-8", path);
        *error = buf_take(&message);
        return false;
    }
    *length = data.len;
    *source = buf_take(&data);
    return true;
}

static int run_source(const char *source, size_t length) {
    FluxError error;
    flux_error_init(&error);
    char *output = NULL;
    size_t output_length = 0;
    bool ok = flux_execute_full(source, length, &output, &output_length,
                                &error);
    if (ok) {
        (void)fwrite(output, 1, output_length, stdout);
        free(output);
    } else {
        fprintf(stderr, "Flux error [line %d]: %s\n", error.line,
                error.message == NULL ? "okänt fel" : error.message);
    }
    flux_error_free(&error);
    return ok ? 0 : 1;
}

static int run_program_file(const char *path) {
    char *source = NULL;
    size_t length = 0;
    char *message = NULL;
    if (!read_source_file(path, &source, &length, &message)) {
        fprintf(stderr, "Flux error [line 0]: %s\n", message);
        free(message);
        return 1;
    }
    int result = run_source(source, length);
    free(source);
    return result;
}

static int run_graph_file(const char *path) {
    char *source = NULL;
    size_t length = 0;
    char *message = NULL;
    if (!read_source_file(path, &source, &length, &message)) {
        fprintf(stderr, "Flux error [line 0]: %s\n", message);
        free(message);
        return 1;
    }
    char *json = flux_graph_json_n(source, length);
    puts(json);
    free(json);
    free(source);
    return 0;
}

static bool parse_port(const char *text, uint16_t *out) {
    if (text == NULL || text[0] == '\0') return false;
    size_t i = text[0] == '+' ? 1 : 0;
    if (i >= strlen(text)) return false;
    unsigned long value = 0;
    for (; text[i] != '\0'; i++) {
        if (text[i] < '0' || text[i] > '9') return false;
        value = value * 10 + (unsigned long)(text[i] - '0');
        if (value > 65535) return false;
    }
    *out = (uint16_t)value;
    return true;
}

static int run_serve(int argc, char **argv) {
    uint16_t port = DEFAULT_PORT;
    const char *env_port = getenv("FLUX_PORT");
    if (env_port != NULL) {
        uint16_t parsed = 0;
        if (parse_port(env_port, &parsed)) port = parsed;
    }
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--port") == 0) {
            i++;
            if (i >= argc) {
                fprintf(stderr,
                        "Flux error [line 0]: '--port' requires a number\n");
                return 1;
            }
            if (!parse_port(argv[i], &port)) {
                fprintf(stderr, "Flux error [line 0]: invalid port '%s'\n",
                        argv[i]);
                return 1;
            }
        } else if (strncmp(argv[i], "--port=", 7) == 0) {
            if (!parse_port(argv[i] + 7, &port)) {
                fprintf(stderr, "Flux error [line 0]: invalid port '%s'\n",
                        argv[i] + 7);
                return 1;
            }
        } else {
            fprintf(stderr, "Flux error [line 0]: unknown serve option '%s'\n",
                    argv[i]);
            return 1;
        }
    }
    FvlLayout layout;
    if (!load_ui_layout(&layout)) return 2;
    char *error = NULL;
    bool ok = flux_serve(port, &layout, &error);
    if (!ok) {
        fprintf(stderr, "Flux error [line 0]: %s\n",
                error == NULL ? "okänt fel" : error);
        free(error);
        fvl_layout_free(&layout);
        return 1;
    }
    fvl_layout_free(&layout);
    return 0;
}

static bool launched_from_app_bundle(const char *argv0) {
    if (argv0 == NULL) return false;
    char resolved[PATH_MAX];
    if (realpath(argv0, resolved) == NULL) return false;
    return strstr(resolved, ".app/Contents/MacOS/") != NULL;
}

int main(int argc, char **argv) {
    common_init();
    bool bundle = launched_from_app_bundle(argc > 0 ? argv[0] : NULL);
    int start = 1;
    if (start < argc && strncmp(argv[start], "-psn_", 5) == 0) start++;
    int count = argc - start;
    char **args = argv + start;
    if (count == 0) {
        if (bundle) return run_browser_command(0, NULL, false);
        return run_ui(0, NULL);
    }
    const char *command = args[0];
    if (strcmp(command, "ui") == 0) {
        return run_ui(count - 1, args + 1);
    }
    if (strcmp(command, "browser") == 0) {
        return run_browser_command(count - 1, args + 1, false);
    }
    if (strcmp(command, "render") == 0) {
        return run_browser_command(count - 1, args + 1, true);
    }
    if (strcmp(command, "run") == 0) {
        if (count != 2) {
            fprintf(stderr,
                    "Flux error [line 0]: 'run' expects exactly one file path\n");
            return 1;
        }
        return run_program_file(args[1]);
    }
    if (strcmp(command, "eval") == 0) {
        if (count != 2) {
            fprintf(stderr,
                    "Flux error [line 0]: 'eval' expects exactly one source argument\n");
            return 1;
        }
        return run_source(args[1], strlen(args[1]));
    }
    if (strcmp(command, "graph") == 0) {
        if (count != 2) {
            fprintf(stderr,
                    "Flux error [line 0]: 'graph' expects exactly one file path\n");
            return 1;
        }
        return run_graph_file(args[1]);
    }
    if (strcmp(command, "serve") == 0) {
        return run_serve(count - 1, args + 1);
    }
    if (strcmp(command, "-h") == 0 || strcmp(command, "--help") == 0 ||
        strcmp(command, "help") == 0) {
        print_usage();
        return 0;
    }
    fprintf(stderr, "Flux error [line 0]: unknown command '%s'\n", command);
    fprintf(stderr, "Run 'flux --help' for usage.\n");
    return 1;
}
