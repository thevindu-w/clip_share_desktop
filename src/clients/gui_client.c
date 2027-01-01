/*
 * clients/gui_client.c - methods for web client
 * Copyright (C) 2024-2025 H. Thevindu J. Wijesekera
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef NO_WEB

#include <clients/common.h>
#include <clients/gui_client.h>
#include <clients/status_cb.h>
#include <clients/udp_scan.h>
#include <globals.h>
#include <microhttpd.h>
#include <proto/selector.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <utils/net_utils.h>
#include <utils/unistr_wrap.h>
#include <utils/utils.h>

#ifdef __linux__
#endif

#if defined(__linux__) || defined(__APPLE__)
#include <arpa/inet.h>
#include <pthread.h>
#include <pwd.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#elif defined(_WIN32)
#include <winsock2.h>
#endif

#define LINE_MAX_LEN 2048

extern char page_html[];
extern unsigned int page_html_len;

static const char *CONTENT_TYPE_TEXT = "text/plain";
static const char *CONTENT_TYPE_HTML = "text/html";
static const char *CONTENT_TYPE_JSON = "application/json";

static struct MHD_Daemon *http_daemon = NULL;
static list2 *saved_servers = NULL;

typedef struct _get_query_params {
    char *server;
    int32_t display;
} get_query_params;

typedef struct _req_headers {
    char *host;
    char *referer;
} req_headers;

#ifdef MHD_YES
typedef int MHD_Result_t;
#else
typedef enum MHD_Result MHD_Result_t;
#endif

#ifdef __linux__
static void *set_clipboard_thread_fn(void *args) {
    (void)args;
    set_pending_clipboard_item();
    return NULL;
}
#endif

static void block_iframes(struct MHD_Response *response) {
    MHD_add_response_header(response, "X-Frame-Options", "DENY");
    MHD_add_response_header(response, "Content-Security-Policy", "frame-ancestors 'none'");
}

static void callback_fn(unsigned int status, const char *msg, size_t len, status_callback_params *params) {
    if ((!params) || params->called) {
        return;
    }
    params->called = 1;
    if (!msg) {
        msg = "";
        params->mem_mode = MHD_RESPMEM_PERSISTENT;
    }
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcast-qual"
    struct MHD_Response *response = MHD_create_response_from_buffer(len, (void *)msg, params->mem_mode);
#pragma GCC diagnostic pop
    MHD_add_response_header(response, "Content-Type", CONTENT_TYPE_TEXT);
    block_iframes(response);
    MHD_queue_response(params->connection, status, response);
    MHD_destroy_response(response);
}

static void _load_saved_servers(void) {
    FILE *f = fopen(configuration.saved_servers, "r");
    if (!f) {
        return;
    }
    list2 *servers = init_list(2);
    char line[LINE_MAX_LEN + 1];
    while (fgets(line, LINE_MAX_LEN, f)) {
        line[LINE_MAX_LEN] = 0;
        size_t len = strnlen(line, LINE_MAX_LEN);
        if (len == 0) {
            continue;
        }
        if (u8_check((uint8_t *)line, len + 1)) {
            fclose(f);
            free_list(servers);
            return;
        }
        char *ptr = strchr(line, '=');
        if (ptr) {
            *ptr = '\0';
        } else {
            ptr = line + strlen(line);
        }
        ptr--;
        while (ptr >= line && *ptr <= ' ') {
            *ptr = '\0';
            ptr--;
        }
        if (line[0] == 0) {
            continue;
        }
        int8_t dup = 0;
        for (uint32_t i = 0; i < servers->len; i++) {
            if (!strcmp(line, servers->array[i])) {
                dup = 1;
                break;
            }
        }
        if (!dup) {
            append(servers, strdup(line));
        }
    }
    fclose(f);
    saved_servers = servers;
}

static void _check_save(const char *addr) {
    if (!saved_servers) {
        _load_saved_servers();
        if (!saved_servers) {
            return;
        }
    }
    for (uint32_t i = 0; i < saved_servers->len; i++) {
        if (!strcmp(addr, saved_servers->array[i])) {
            return;
        }
    }
    append(saved_servers, strdup(addr));
    list2 *tmp_list = init_list(1);
    char *addr2 = strdup(addr);
    append(tmp_list, addr2);
    get_server_names(tmp_list, '=');
    addr2 = tmp_list->array[0];
    tmp_list->array[0] = NULL;
    tmp_list->len--;
    free_list(tmp_list);

    FILE *f = fopen(configuration.saved_servers, "a");
    if (!f) {
        free(addr2);
        return;
    }
    fprintf(f, "\n%s", addr2);
    fclose(f);
    free(addr2);
}

static void *save_address(void *addr_p) {
    char *addr = (char *)addr_p;
    if (!addr) {
        return NULL;
    }
    if (!*addr || (strnlen(addr, 64) > 60)) {
        free(addr);
        return NULL;
    }
    _check_save(addr);
    free(addr_p);
    return NULL;
}

#ifdef _WIN32
static DWORD WINAPI save_address_wrapper(void *arg) {
    save_address(arg);
    return EXIT_SUCCESS;
}
#endif

static void handle_method(struct MHD_Connection *connection, const char *address, uint8_t method, MethodArgs *args) {
    status_callback_params params = {.called = 0, .connection = connection, .mem_mode = MHD_RESPMEM_MUST_COPY};
    switch (method) {
        case METHOD_SEND_TEXT: {
            if (get_copied_type() != COPIED_TYPE_TEXT) {
                callback_fn(RESP_NO_DATA, NULL, 0, &params);
                return;
            }
            break;
        }

        case METHOD_SEND_FILE: {
            if (args && args->is_send_image) {
                if (get_copied_type() != COPIED_TYPE_IMAGE) {
                    callback_fn(RESP_NO_DATA, NULL, 0, &params);
                    return;
                }
            } else if (get_copied_type() != COPIED_TYPE_FILE) {
                callback_fn(RESP_NO_DATA, NULL, 0, &params);
                return;
            }
            break;
        }

        default:
            break;
    }
    uint32_t server_addr;
    if (ipv4_aton(address, &server_addr) != EXIT_SUCCESS) {
        callback_fn(RESP_INVALID_ADDRESS, NULL, 0, &params);
        return;
    }
    socket_t sock;
    connect_server(&sock, server_addr);
    if (IS_NULL_SOCK(sock.type)) {
        callback_fn(RESP_CONNECTION_FAILURE, NULL, 0, &params);
        return;
    }
    StatusCallback callback = {.function = &callback_fn, .params = &params};
    handle_proto(&sock, method, args, &callback);
    close_socket_no_wait(&sock);
    callback_fn(RESP_LOCAL_ERROR, NULL, 0, &params);
}

static void handle_scan(struct MHD_Connection *connection) {
    status_callback_params params = {.called = 0, .connection = connection, .mem_mode = MHD_RESPMEM_MUST_COPY};
    list2 *server_list = udp_scan();
    if ((!server_list) || server_list->len < 1) {
        if (server_list) free_list(server_list);
        callback_fn(RESP_OK, NULL, 0, &params);
        return;
    }
    get_server_names(server_list, '=');
    size_t tot_len = 0;
    for (uint32_t i = 0; i < server_list->len; i++) {
        const char *addr = server_list->array[i];
        if (!addr) continue;
        tot_len += strnlen(addr, 64) + 1;
    }
    char *servers = tot_len ? malloc(tot_len) : NULL;
    if (!servers) {
        free_list(server_list);
        callback_fn(RESP_OK, NULL, 0, &params);
        return;
    }
    char *ptr = servers;
    for (uint32_t i = 0; i < server_list->len; i++) {
        const char *addr = server_list->array[i];
        if (!addr) continue;
        size_t len = strnlen(addr, 64);
        strncpy(ptr, addr, len);
        ptr += len;
        *ptr = '\n';
        ptr++;
    }
    ptr--;
    *ptr = '\0';
    free_list(server_list);
    params.mem_mode = MHD_RESPMEM_MUST_FREE;
    callback_fn(RESP_OK, servers, tot_len - 1, &params);
}

static void handle_history(struct MHD_Connection *connection) {
    status_callback_params params = {.called = 0, .connection = connection, .mem_mode = MHD_RESPMEM_MUST_COPY};
    if (!configuration.saved_servers) {
        callback_fn(RESP_OK, NULL, 0, &params);
        return;
    }
    FILE *f = fopen(configuration.saved_servers, "r");
    if (!f) {
        callback_fn(RESP_SERVER_ERROR, NULL, 0, &params);
        return;
    }
    int64_t sz = get_file_size(f);
    if (sz <= 0 || sz > 1048576) {
        fclose(f);
        callback_fn(RESP_OK, NULL, 0, &params);
        return;
    }
    size_t tot_len = (size_t)sz;
    char *servers = malloc(tot_len);
    if (!servers) {
        fclose(f);
        callback_fn(RESP_SERVER_ERROR, NULL, 0, &params);
        return;
    }
    if (fread(servers, 1, tot_len, f) < tot_len) {
        free(servers);
        fclose(f);
        callback_fn(RESP_SERVER_ERROR, NULL, 0, &params);
        return;
    }
    fclose(f);
    params.mem_mode = MHD_RESPMEM_MUST_FREE;
    callback_fn(RESP_OK, servers, tot_len, &params);
}

static MHD_Result_t extract_query_params(void *cls, enum MHD_ValueKind kind, const char *key, const char *value) {
    (void)kind;
    get_query_params *query = (get_query_params *)cls;
#ifdef DEBUG_MODE
    printf("%s: %s\n", key, value);
#endif
    if (!strcmp(key, "server")) {
        if (strnlen(value, 17) < 16) {
            query->server = strdup(value);
        }
    } else if ((!strcmp(key, "display")) && value && *value && strnlen(value, 7) < 6) {
        char *end_ptr = NULL;
        unsigned long long disp64 = strtoull(value, &end_ptr, 10);
        if (end_ptr && !*end_ptr && disp64 < 65536) {
            query->display = (int32_t)disp64;
        } else {
            query->display = -1;
#ifdef DEBUG_MODE
            printf("Invalid display %s\n", value);
#endif
        }
    }
    return MHD_YES;
}

static MHD_Result_t check_headers(void *cls, enum MHD_ValueKind kind, const char *key, const char *value) {
    (void)kind;
    req_headers *headers = (req_headers *)cls;
#ifdef DEBUG_MODE
    printf("%s: %s\n", key, value);
#endif
    if (!key || !*key || (strnlen(key, 9) > 7)) {
        return MHD_YES;
    }
    if (!strcasecmp(key, "Host")) {
        if (headers->host) {
            free(headers->host);
            headers->host = NULL;
            return MHD_NO;
        }
        if (strnlen(value, 512) < 511) {
            headers->host = strdup(value);
        }
    } else if (!strcasecmp(key, "Referer")) {
        if (headers->referer) {
            free(headers->referer);
            headers->referer = NULL;
            return MHD_NO;
        }
        if (strnlen(value, 1024) < 1023) {
            headers->referer = strdup(value);
        }
    }
    return MHD_YES;
}

static int is_authorized(const req_headers *headers) {
    if (!headers->host || !headers->referer || !*(headers->host) || !*(headers->referer)) {
        return 0;
    }
    const char *host = headers->host;
    const char *referer = headers->referer;
    if (!strncmp(referer, "http://", 7)) {  // strip leading http://
        referer += 7;
    }
    size_t len = strnlen(host, 512);
    if (len >= 511) {
        return 0;
    }
    if (strncmp(referer, host, len)) {  // host must be the prefix of referer
        return 0;
    }
    return !referer[len] || referer[len] == '/';
}

static MHD_Result_t answer_to_connection(void *cls, struct MHD_Connection *connection, const char *url,
                                         const char *method, const char *version, const char *upload_data,
                                         size_t *upload_data_size, void **con_cls) {
    struct MHD_Response *response;
    (void)cls;
    (void)version;
    (void)upload_data;
    (void)upload_data_size;
    (void)con_cls;

    req_headers headers = {.host = NULL, .referer = NULL};
    MHD_get_connection_values(connection, MHD_HEADER_KIND, check_headers, &headers);
    int authorized = is_authorized(&headers);
    if (headers.host) {
        free(headers.host);
    }
    if (headers.referer) {
        free(headers.referer);
    }
    char empty_resp[] = "";

    unsigned int res_status = MHD_HTTP_OK;
    if (!strcmp(method, MHD_HTTP_METHOD_GET)) {
        response = MHD_create_response_from_buffer(page_html_len, (void *)page_html, MHD_RESPMEM_PERSISTENT);
        MHD_add_response_header(response, "Content-Type", CONTENT_TYPE_HTML);
    } else if (authorized && !strcmp(method, MHD_HTTP_METHOD_POST)) {
        get_query_params query = {.server = NULL, .display = 0};
        MHD_get_connection_values(connection, MHD_GET_ARGUMENT_KIND, extract_query_params, &query);
        char handled = 0;
        if (!strcmp(url, "/settings")) {
            char settings[64];
            if (snprintf_check(settings, sizeof(settings), "{\"autoDetectSendType\":%hhi,\"hasHistory\":%hhi}",
                               configuration.copied_type_auto, configuration.saved_servers != NULL)) {
                snprintf(settings, sizeof(settings), "{}");
            }
            response = MHD_create_response_from_buffer(strnlen(settings, sizeof(settings) - 1), (void *)settings,
                                                       MHD_RESPMEM_MUST_COPY);
            MHD_add_response_header(response, "Content-Type", CONTENT_TYPE_JSON);
        } else if (!strcmp(url, "/scan")) {
            handle_scan(connection);
            handled = 1;
        } else if (!strcmp(url, "/history")) {
            handle_history(connection);
            handled = 1;
        } else if ((!query.server) || query.display < 0) {
            response = MHD_create_response_from_buffer(0, (void *)empty_resp, MHD_RESPMEM_PERSISTENT);
            res_status = MHD_HTTP_BAD_REQUEST;
        } else if (!strcmp(url, "/get/text")) {
            handle_method(connection, query.server, METHOD_GET_TEXT, NULL);
            handled = 1;
        } else if (!strcmp(url, "/get/file")) {
            handle_method(connection, query.server, METHOD_GET_FILE, NULL);
            handled = 1;
        } else if (!strcmp(url, "/get/image")) {
            handle_method(connection, query.server, METHOD_GET_IMAGE, NULL);
            handled = 1;
        } else if (!strcmp(url, "/get/copied-image")) {
            handle_method(connection, query.server, METHOD_GET_COPIED_IMAGE, NULL);
            handled = 1;
        } else if (!strcmp(url, "/get/screenshot")) {
            MethodArgs args = {0};
            args.display = (uint16_t)query.display;
            handle_method(connection, query.server, METHOD_GET_SCREENSHOT, &args);
            handled = 1;
        } else if (!strcmp(url, "/send/text")) {
            handle_method(connection, query.server, METHOD_SEND_TEXT, NULL);
            handled = 1;
        } else if (!strcmp(url, "/send/file")) {
            handle_method(connection, query.server, METHOD_SEND_FILE, NULL);
            handled = 1;
        } else if (!strcmp(url, "/send/image")) {
            MethodArgs args = {0};
            args.is_send_image = 1;
            handle_method(connection, query.server, METHOD_SEND_FILE, &args);
            handled = 1;
        } else if (!strcmp(url, "/send/auto")) {
            int8_t type = get_copied_type();
            MethodArgs args = {0};
            uint8_t snd_method;
            switch (type) {
                case COPIED_TYPE_TEXT: {
                    snd_method = METHOD_SEND_TEXT;
                    break;
                }
                case COPIED_TYPE_FILE: {
                    snd_method = METHOD_SEND_FILE;
                    break;
                }
                case COPIED_TYPE_IMAGE: {
                    snd_method = METHOD_SEND_FILE;
                    args.is_send_image = 1;
                    break;
                }
                default:
                    snd_method = 0;
                    break;
            }
            if (snd_method > 0) {
                handle_method(connection, query.server, snd_method, &args);
                handled = 1;
            } else {
                response = MHD_create_response_from_buffer(0, (void *)empty_resp, MHD_RESPMEM_PERSISTENT);
                res_status = MHD_HTTP_NOT_FOUND;
            }
        } else {
            response = MHD_create_response_from_buffer(0, (void *)empty_resp, MHD_RESPMEM_PERSISTENT);
            res_status = MHD_HTTP_NOT_FOUND;
        }
#ifdef __linux__
        if (pending_data) {
            pthread_t pt;
            pthread_create(&pt, NULL, &set_clipboard_thread_fn, NULL);
        }
#endif
        if (query.server) {
            int should_free = 1;
            if (handled && configuration.saved_servers) {
#if defined(__linux__) || defined(__APPLE__)
                pthread_t pt;
                should_free = pthread_create(&pt, NULL, &save_address, query.server);
#elif defined(_WIN32)
                should_free = CreateThread(NULL, 0, save_address_wrapper, query.server, 0, NULL) == NULL;
#endif
            }
            if (should_free) {
                free(query.server);
            }
        }
        if (handled) return MHD_YES;
    } else {
        response = MHD_create_response_from_buffer(0, (void *)empty_resp, MHD_RESPMEM_PERSISTENT);
        res_status = authorized ? MHD_HTTP_NOT_IMPLEMENTED : MHD_HTTP_FORBIDDEN;
    }
    block_iframes(response);
    MHD_Result_t ret = MHD_queue_response(connection, res_status, response);
    MHD_destroy_response(response);

    return ret;
}

void start_web(void) {
#if defined(__linux__) || defined(__APPLE__)
    signal(SIGPIPE, SIG_IGN);  // MHD requires ignoring SIGPIPE
#endif

    struct sockaddr_in bind_addr;
    memset((char *)&bind_addr, 0, sizeof(bind_addr));
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_port = htons(configuration.ports.web);
    bind_addr.sin_addr.s_addr = configuration.bind_addr;

    http_daemon = MHD_start_daemon(MHD_USE_AUTO | MHD_USE_INTERNAL_POLLING_THREAD, configuration.ports.web, NULL, NULL,
                                   &answer_to_connection, NULL, MHD_OPTION_SOCK_ADDR, &bind_addr, MHD_OPTION_END);
    if (!http_daemon) return;

#if defined(__linux__) || defined(__APPLE__)
    pause();
#elif defined(_WIN32)
    Sleep(INFINITE);
#endif
    return;
}

void cleanup_web(void) {
    if (http_daemon) {
        MHD_stop_daemon(http_daemon);
        http_daemon = NULL;
    }
    if (saved_servers) {
        free_list(saved_servers);
        saved_servers = NULL;
    }
}

#endif
