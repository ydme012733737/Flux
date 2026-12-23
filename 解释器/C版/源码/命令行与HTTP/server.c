#include "server.h"

#include "common.h"
#include "flux.h"
#include "tui.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define MAX_HEADER (64u * 1024u)
#define MAX_BODY (2u * 1024u * 1024u)

typedef struct {
    int fd;
    const FvlLayout *ui_layout;
} Connection;

static bool send_all(int fd, const void *data, size_t length) {
    const unsigned char *bytes = data;
    size_t sent = 0;
    while (sent < length) {
        ssize_t n = send(fd, bytes + sent, length - sent, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        sent += (size_t)n;
    }
    return true;
}

static void respond(int fd, const char *status, const char *content_type,
                    const char *const *names, const char *const *values,
                    size_t extra_count, const char *body, size_t body_len) {
    Buf head;
    buf_init(&head);
    buf_printf(&head,
               "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\nCache-Control: no-store\r\n",
               status, content_type, body_len);
    for (size_t i = 0; i < extra_count; i++) {
        buf_printf(&head, "%s: %s\r\n", names[i], values[i]);
    }
    buf_append_cstr(&head, "\r\n");
    (void)send_all(fd, head.data, head.len);
    (void)send_all(fd, body, body_len);
    buf_free(&head);
}

static void respond_text(int fd, const char *status, const char *content_type,
                         const char *body, size_t len) {
    respond(fd, status, content_type, NULL, NULL, 0, body, len);
}

static ssize_t find_header_end(const unsigned char *data, size_t length) {
    if (length < 4) return -1;
    for (size_t i = 0; i + 4 <= length; i++) {
        if (data[i] == '\r' && data[i + 1] == '\n' && data[i + 2] == '\r' &&
            data[i + 3] == '\n') {
            return (ssize_t)(i + 4);
        }
    }
    return -1;
}

static char *trim_ascii(char *text) {
    while (*text == ' ' || *text == '\t') text++;
    size_t len = strlen(text);
    while (len > 0 && (text[len - 1] == ' ' || text[len - 1] == '\t')) {
        text[--len] = '\0';
    }
    return text;
}

static bool parse_length(const char *text, size_t *out) {
    if (*text == '\0') return false;
    size_t value = 0;
    for (const char *p = text; *p != '\0'; p++) {
        if (*p < '0' || *p > '9') return false;
        size_t digit = (size_t)(*p - '0');
        if (value > (SIZE_MAX - digit) / 10) return false;
        value = value * 10 + digit;
    }
    *out = value;
    return true;
}

static void handle_connection(int fd, const FvlLayout *ui_layout) {
    struct timeval timeout = {5, 0};
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

    Buf raw;
    buf_init(&raw);
    unsigned char chunk[4096];
    ssize_t header_end = -1;
    for (;;) {
        header_end = find_header_end((const unsigned char *)raw.data, raw.len);
        if (header_end >= 0) break;
        if (raw.len > MAX_HEADER) {
            const char *body = "request headers too large\n";
            respond_text(fd, "431 Request Header Fields Too Large",
                         "text/plain; charset=utf-8", body, strlen(body));
            buf_free(&raw);
            return;
        }
        ssize_t n = recv(fd, chunk, sizeof(chunk), 0);
        if (n <= 0) {
            buf_free(&raw);
            return;
        }
        buf_append_bytes(&raw, chunk, (size_t)n);
    }

    char *head = malloc((size_t)header_end + 1);
    if (head == NULL) {
        buf_free(&raw);
        return;
    }
    memcpy(head, raw.data, (size_t)header_end);
    head[header_end] = '\0';
    /* Replace bound header bytes with NUL at the blank-line separator. */
    head[header_end - 4] = '\0';
    head[header_end - 2] = '\0';

    char *request_line = head;
    char *first_crlf = strstr(request_line, "\r\n");
    if (first_crlf != NULL) *first_crlf = '\0';
    char *save = NULL;
    char *method_ptr = strtok_r(request_line, " \t", &save);
    char *target_ptr = save == NULL ? NULL : strtok_r(NULL, " \t", &save);
    char *version_ptr = save == NULL ? NULL : strtok_r(NULL, " \t", &save);
    char *extra_ptr = save == NULL ? NULL : strtok_r(NULL, " \t", &save);
    if (method_ptr == NULL || target_ptr == NULL || version_ptr == NULL ||
        extra_ptr != NULL || strncmp(version_ptr, "HTTP/", 5) != 0) {
        const char *body = "malformed request line\n";
        respond_text(fd, "400 Bad Request", "text/plain; charset=utf-8", body,
                     strlen(body));
        free(head);
        buf_free(&raw);
        return;
    }
    char *method = strdup(method_ptr);
    char *target = strdup(target_ptr);

    size_t content_length = 0;
    char *headers = first_crlf == NULL ? NULL : first_crlf + 2;
    if (headers != NULL) {
        char *line_save = NULL;
        for (char *line = strtok_r(headers, "\r\n", &line_save); line != NULL;
             line = strtok_r(NULL, "\r\n", &line_save)) {
            char *colon = strchr(line, ':');
            if (colon == NULL) continue;
            *colon = '\0';
            char *key = trim_ascii(line);
            char *value = trim_ascii(colon + 1);
            if (strcasecmp(key, "content-length") == 0) {
                size_t parsed = 0;
                if (!parse_length(value, &parsed)) {
                    const char *body = "invalid content-length\n";
                    respond_text(fd, "400 Bad Request",
                                 "text/plain; charset=utf-8", body,
                                 strlen(body));
                    free(method);
                    free(target);
                    free(head);
                    buf_free(&raw);
                    return;
                }
                content_length = parsed;
            }
        }
    }
    if (content_length > MAX_BODY) {
        const char *body = "request body too large\n";
        respond_text(fd, "413 Payload Too Large", "text/plain; charset=utf-8",
                     body, strlen(body));
        free(method);
        free(target);
        free(head);
        buf_free(&raw);
        return;
    }

    Buf body;
    buf_init(&body);
    size_t already = raw.len - (size_t)header_end;
    if (already > 0) buf_append_bytes(&body, raw.data + header_end, already);
    while (body.len < content_length) {
        ssize_t n = recv(fd, chunk, sizeof(chunk), 0);
        if (n <= 0) break;
        buf_append_bytes(&body, chunk, (size_t)n);
    }
    if (body.len < content_length) {
        const char *message = "incomplete request body\n";
        respond_text(fd, "400 Bad Request", "text/plain; charset=utf-8", message,
                     strlen(message));
        free(method);
        free(target);
        free(head);
        buf_free(&body);
        buf_free(&raw);
        return;
    }
    body.len = content_length;
    if (body.data != NULL) body.data[body.len] = '\0';

    size_t path_len = strcspn(target, "?");
    char *path = malloc(path_len + 1);
    if (path == NULL) {
        buf_free(&body);
        buf_free(&raw);
        free(method);
        free(target);
        free(head);
        return;
    }
    memcpy(path, target, path_len);
    path[path_len] = '\0';

    if (strcmp(method, "GET") == 0 && strcmp(path, "/") == 0) {
        const char *message =
            "Flux GRAF — TUI-webbläsare (C).\n\n"
            "Kör:  ./flux ui\n"
            "Dump: ./flux ui --dump [--width N --height N]\n"
            "FVL:  ./flux ui --source | --check\n"
            "API:  /api/health, /api/ui, /api/run, /api/graph\n";
        respond_text(fd, "200 OK", "text/plain; charset=utf-8", message,
                     strlen(message));
    } else if (strcmp(method, "GET") == 0 &&
               strcmp(path, "/api/health") == 0) {
        respond_text(fd, "200 OK", "text/plain; charset=utf-8", "ok", 2);
    } else if (strcmp(method, "GET") == 0 &&
               strcmp(path, "/api/ui") == 0) {
        Buf summary;
        buf_init(&summary);
        tui_summary(ui_layout, &summary);
        const char *names[] = {"X-Frontend"};
        const char *values[] = {"fvl-1.0"};
        respond(fd, "200 OK", "text/plain; charset=utf-8", names, values, 1,
                summary.data == NULL ? "" : summary.data, summary.len);
        buf_free(&summary);
    } else if (strcmp(method, "POST") == 0 &&
               strcmp(path, "/api/run") == 0) {
        const char *names[] = {"X-Lang-Status"};
        const char *values[] = {"error"};
        if (!utf8_valid(body.data == NULL ? "" : body.data, body.len)) {
            const char *message =
                "Flux error [line 1]: request body is not valid UTF-8\n";
            respond(fd, "400 Bad Request", "text/plain; charset=utf-8", names,
                    values, 1, message, strlen(message));
        } else {
            FluxError error;
            char *output = NULL;
            size_t output_length = 0;
            bool ok = flux_execute_full(body.data == NULL ? "" : body.data,
                                        body.len, &output, &output_length,
                                        &error);
            if (ok) {
                const char *ok_values[] = {"ok"};
                respond(fd, "200 OK", "text/plain; charset=utf-8", names,
                        ok_values, 1, output, output_length);
                free(output);
            } else {
                Buf message;
                buf_init(&message);
                buf_printf(&message, "Flux error [line %d]: %s\n", error.line,
                           error.message == NULL ? "okänt fel" : error.message);
                respond(fd, "200 OK", "text/plain; charset=utf-8", names, values,
                        1, message.data, message.len);
                buf_free(&message);
            }
            flux_error_free(&error);
        }
    } else if (strcmp(method, "POST") == 0 &&
               strcmp(path, "/api/graph") == 0) {
        const char *names[] = {"X-Lang-Status"};
        if (!utf8_valid(body.data == NULL ? "" : body.data, body.len)) {
            const char *values[] = {"error"};
            const char *message =
                "{\"ok\":false,\"error\":\"request body is not valid UTF-8\",\"line\":1,\"nodes\":[]}";
            respond(fd, "400 Bad Request", "application/json; charset=utf-8",
                    names, values, 1, message, strlen(message));
        } else {
            char *payload = flux_graph_json_n(body.data == NULL ? "" : body.data,
                                              body.len);
            const char *values[] = {"ok"};
            respond(fd, "200 OK", "application/json; charset=utf-8", names,
                    values, 1, payload, strlen(payload));
            free(payload);
        }
    } else {
        const char *message = "not found\n";
        respond_text(fd, "404 Not Found", "text/plain; charset=utf-8", message,
                     strlen(message));
    }

    free(path);
    free(method);
    free(target);
    buf_free(&body);
    buf_free(&raw);
    free(head);
}

static void *connection_thread(void *argument) {
    Connection *connection = argument;
    handle_connection(connection->fd, connection->ui_layout);
    close(connection->fd);
    free(connection);
    return NULL;
}

bool flux_serve(uint16_t port, const FvlLayout *ui_layout, char **error) {
    *error = NULL;
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0) {
        Buf message;
        buf_init(&message);
        buf_printf(&message, "cannot create socket: %s", strerror(errno));
        *error = buf_take(&message);
        return false;
    }
    int reuse = 1;
    (void)setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    struct sockaddr_in address = {0};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(listener, (struct sockaddr *)&address, sizeof(address)) != 0) {
        int saved = errno;
        Buf message;
        buf_init(&message);
        buf_printf(&message, "cannot bind 127.0.0.1:%u: %s", (unsigned)port,
                   strerror(saved));
        *error = buf_take(&message);
        close(listener);
        return false;
    }
    if (listen(listener, 128) != 0) {
        int saved = errno;
        Buf message;
        buf_init(&message);
        buf_printf(&message, "cannot listen on 127.0.0.1:%u: %s",
                   (unsigned)port, strerror(saved));
        *error = buf_take(&message);
        close(listener);
        return false;
    }
    socklen_t address_len = sizeof(address);
    unsigned actual_port = port;
    if (getsockname(listener, (struct sockaddr *)&address, &address_len) == 0) {
        actual_port = ntohs(address.sin_port);
    }
    signal(SIGPIPE, SIG_IGN);
    printf("Flux Graph API server listening on http://127.0.0.1:%u\n",
           actual_port);
    fflush(stdout);
    for (;;) {
        int fd = accept(listener, NULL, NULL);
        if (fd < 0) {
            if (errno == EINTR) continue;
            continue;
        }
        Connection *connection = malloc(sizeof(*connection));
        if (connection == NULL) {
            close(fd);
            continue;
        }
        connection->fd = fd;
        connection->ui_layout = ui_layout;
        pthread_t thread;
        if (pthread_create(&thread, NULL, connection_thread, connection) != 0) {
            close(fd);
            free(connection);
            continue;
        }
        pthread_detach(thread);
    }
}
