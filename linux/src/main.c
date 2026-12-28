#include "cli/tr_cli.h"
#include "tr_capture.h"
#include "tr_encoder.h"
#include "host/tr_host.h"
#include "tr_json.h"
#include "tr_omarchy.h"
#include "panel/tr_panel.h"
#include "tr_settings.h"
#include "tr_tailscale.h"
#include "util/tr_diag.h"
#include "util/tr_hypr.h"
#include "TOTP.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#ifndef TAILREMOTE_VERSION
#define TAILREMOTE_VERSION "2.3.2"
#endif

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig) {
    (void)sig;
    g_stop = 1;
}

static bool dir_has_index(const char *dir) {
    if (!dir || !dir[0]) return false;
    char p[PATH_MAX];
    int n = snprintf(p, sizeof(p), "%s/index.html", dir);
    if (n <= 0 || (size_t)n >= sizeof(p)) return false;
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static void resolve_default_web_dir(char *out, size_t cap) {
    const char *candidates[] = {
        "web",
        "../web",
        "/usr/share/tailremote/web",
        "/usr/local/share/tailremote/web",
    };
    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); ++i) {
        if (dir_has_index(candidates[i])) {
            snprintf(out, cap, "%s", candidates[i]);
            return;
        }
    }
    snprintf(out, cap, "web");
}

static void print_help(void) {
    printf(
        "TailRemote %s (Linux / Omarchy native host)\n\n"
        "Usage:\n"
        "  tailremote                         Open the native Wayland Hub UI (or 'up' when headless)\n"
        "  tailremote start                   Start tailremote-host.service and wait until ready\n"
        "  tailremote stop                    Stop the running TailRemote host\n"
        "  tailremote status                  Show host status, URL, displays, and diagnostics\n"
        "  tailremote direct on [--port N]    Enable Direct Network (LAN / VPN) listener\n"
        "  tailremote direct off              Disable Direct Network listener\n"
        "  tailremote direct rotate-token     Generate a new Direct Network access token\n"
        "  tailremote direct set-token <CODE> Use your own access token (fixes it)\n"
        "  tailremote direct pin-token        Keep the current access token across on/off\n"
        "  tailremote direct unpin-token      Release the fixed access token\n"
        "  tailremote direct totp on|off      Rolling 6-digit 2FA passcodes (on by default)\n"
        "  tailremote direct code             Print the current Direct Network 2FA passcode\n"
        "  tailremote direct port <N>         Set Direct Network listener port\n"
        "  tailremote direct status           Show Direct Network status and share URLs\n"
        "  tailremote direct token            Print the Direct Network access token\n"
        "  tailremote network show            Show the port layout and control plane in use\n"
        "  tailremote network https-port <N>  Tailscale Serve HTTPS port viewers use (default: 7443)\n"
        "  tailremote network local-port <N>  Loopback listener port (default: 7442, needs a restart)\n"
        "  tailremote network control-url <URL|empty>\n"
        "                                     Official Tailscale, or a self-hosted Headscale base URL\n"
        "  tailremote network cli-path <PATH|empty>\n"
        "                                     Absolute tailscale CLI path (empty = auto-discovery)\n"
        "  tailremote update [--check]        Check for updates and install if available\n"
        "  tailremote wake <peer|mac> [--broadcast <ip>]\n"
        "                                     Send Wake-on-LAN packet to an offline peer or MAC\n"
        "  tailremote panel [options]         Open the native Wayland / Omarchy Hub UI\n"
        "  tailremote up [options]            Run the TailRemote host server in the foreground\n"
        "  tailremote --version, -v           Print version\n"
        "  tailremote --help, -h              Show this help\n\n"
        "Options for 'panel':\n"
        "  --port <N>                         Local host HTTP port to query (default: 7442)\n"
        "  --theme <colors.toml>              Override Omarchy theme palette file\n"
        "  --render-preview <out.png>         Render headless 2x HiDPI PNG screenshot and exit\n"
        "  --scale <1..4>                     Scale factor for --render-preview (default: 2)\n\n"
        "Options for 'direct':\n"
        "  --port <N>                         Direct Network listen port (default: 8444)\n\n"
        "Defaults for 'up'/'panel' come from settings.json (see 'tailremote network').\n"
        "Options for 'up':\n"
        "  --port <N>                         Local HTTP listen port (default: 7442)\n"
        "  --https-port <N>                   Tailscale Serve HTTPS port (default: 7443)\n"
        "  --web-dir <DIR>                    Path to web/ static assets\n"
        "  --headless                         Create a headless Hyprland output if no display exists\n"
        "  --direct                           Direct Network mode (0.0.0.0 + session token auth)\n"
        "  --token <TOKEN>                    Custom token for --direct mode\n"
        "  --totp <on|off>                    Two-factor rolling passcodes for --direct mode\n"
        "  --no-serve                         Do not run 'tailscale serve --bg'\n"
        "  --allow-local                      Allow WebRTC offers from 127.0.0.1 (testing)\n\n"
        "Troubleshooting & agent guide: https://tailremote.com/SKILL.md\n",
        TAILREMOTE_VERSION);
}

typedef enum {
    STATUS_Q_OK = 0,
    STATUS_Q_NOT_RUNNING = 1,
    STATUS_Q_TIMEOUT = 2,
    STATUS_Q_BAD_RESPONSE = 3,
} status_query_err_t;

static tr_jv_t *query_local_status(uint16_t port, status_query_err_t *err_out) {
    if (err_out) *err_out = STATUS_Q_BAD_RESPONSE;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return NULL;

    struct timeval tv_conn = { .tv_sec = 0, .tv_usec = 500000 };
    struct timeval tv_recv = { .tv_sec = 3, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv_conn, sizeof(tv_conn));
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv_recv, sizeof(tv_recv));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        int e = errno;
        close(fd);
        if (err_out) {
            *err_out = (e == ECONNREFUSED || e == ENOENT) ? STATUS_Q_NOT_RUNNING : STATUS_Q_TIMEOUT;
        }
        return NULL;
    }

    char local_key[TR_LOCAL_KEY_HEX_LEN + 1] = {0};
    bool has_key = tr_settings_read_local_key(local_key, sizeof(local_key));
    char req[256];
    int rlen = 0;
    if (has_key) {
        rlen = snprintf(req, sizeof(req),
                        "GET /api/status HTTP/1.0\r\nHost: 127.0.0.1:%u\r\n"
                        "%s: %s\r\nConnection: close\r\n\r\n",
                        (unsigned)port, TR_LOCAL_KEY_HEADER, local_key);
    } else {
        rlen = snprintf(req, sizeof(req),
                        "GET /api/status HTTP/1.0\r\nHost: 127.0.0.1:%u\r\nConnection: close\r\n\r\n",
                        (unsigned)port);
    }
    if (rlen <= 0 || (size_t)rlen >= sizeof(req) || send(fd, req, (size_t)rlen, 0) != rlen) {
        int e = errno;
        close(fd);
        if (err_out) {
            *err_out = (e == EAGAIN || e == EWOULDBLOCK || e == ETIMEDOUT) ? STATUS_Q_TIMEOUT : STATUS_Q_BAD_RESPONSE;
        }
        return NULL;
    }

    const size_t cap = 65536;
    char *buf = (char *)malloc(cap);
    if (!buf) {
        close(fd);
        return NULL;
    }

    size_t total = 0;
    bool timed_out = false;
    while (total + 1 < cap) {
        ssize_t n = recv(fd, buf + total, cap - 1 - total, 0);
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == ETIMEDOUT) timed_out = true;
            break;
        }
        if (n == 0) break;
        total += (size_t)n;
    }
    close(fd);
    buf[total] = '\0';

    if (timed_out) {
        free(buf);
        if (err_out) *err_out = STATUS_Q_TIMEOUT;
        return NULL;
    }

    if (strncmp(buf, "HTTP/1.", 7) != 0) {
        free(buf);
        return NULL;
    }
    const char *sp = strchr(buf, ' ');
    if (!sp || atoi(sp + 1) != 200) {
        free(buf);
        return NULL;
    }

    const char *body = strstr(buf, "\r\n\r\n");
    if (!body) {
        free(buf);
        return NULL;
    }
    body += 4;

    tr_jv_t *root = tr_json_parse(body, strlen(body));
    free(buf);
    if (root && tr_jv_is_obj(root)) {
        if (err_out) *err_out = STATUS_Q_OK;
        return root;
    }
    tr_json_free(root);
    return NULL;
}

typedef enum {
    DIRECT_POST_OK = 0,
    DIRECT_POST_NOT_RUNNING = 1,
    DIRECT_POST_TRANSPORT_ERROR = 2,
    DIRECT_POST_BAD_RESPONSE = 3,
} direct_post_err_t;

/* POSTs a JSON body to a local host control endpoint (/api/direct, /api/network).
 * Returns the parsed JSON object of a 200 response, otherwise NULL with *err_out set. */
static tr_jv_t *post_local_api(uint16_t port, const char *path, const char *json_body,
                               direct_post_err_t *err_out, char *err_msg, size_t err_cap) {
    if (err_out) *err_out = DIRECT_POST_BAD_RESPONSE;
    if (err_msg && err_cap > 0) err_msg[0] = '\0';
    if (!json_body) return NULL;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return NULL;

    struct timeval tv_conn = { .tv_sec = 0, .tv_usec = 500000 };
    struct timeval tv_recv = { .tv_sec = 3, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv_conn, sizeof(tv_conn));
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv_recv, sizeof(tv_recv));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        int e = errno;
        close(fd);
        if (err_out) {
            *err_out = (e == ECONNREFUSED || e == ENOENT) ? DIRECT_POST_NOT_RUNNING
                                                          : DIRECT_POST_TRANSPORT_ERROR;
        }
        return NULL;
    }

    char local_key[TR_LOCAL_KEY_HEX_LEN + 1] = {0};
    bool has_key = tr_settings_read_local_key(local_key, sizeof(local_key));
    char req[768];
    int rlen = 0;
    if (has_key) {
        rlen = snprintf(req, sizeof(req),
                        "POST %s HTTP/1.0\r\nHost: 127.0.0.1:%u\r\n"
                        "Content-Type: application/json\r\nContent-Length: %zu\r\n"
                        "%s: %s\r\nConnection: close\r\n\r\n%s",
                        path, (unsigned)port, strlen(json_body), TR_LOCAL_KEY_HEADER, local_key, json_body);
    } else {
        rlen = snprintf(req, sizeof(req),
                        "POST %s HTTP/1.0\r\nHost: 127.0.0.1:%u\r\n"
                        "Content-Type: application/json\r\nContent-Length: %zu\r\n"
                        "Connection: close\r\n\r\n%s",
                        path, (unsigned)port, strlen(json_body), json_body);
    }
    if (rlen <= 0 || (size_t)rlen >= sizeof(req) || send(fd, req, (size_t)rlen, 0) != rlen) {
        int e = errno;
        close(fd);
        if (err_out) {
            *err_out = (e == EAGAIN || e == EWOULDBLOCK || e == ETIMEDOUT) ? DIRECT_POST_TRANSPORT_ERROR
                                                                          : DIRECT_POST_BAD_RESPONSE;
        }
        return NULL;
    }

    const size_t cap = 32768;
    char *buf = (char *)malloc(cap);
    if (!buf) {
        close(fd);
        if (err_out) *err_out = DIRECT_POST_TRANSPORT_ERROR;
        return NULL;
    }

    size_t total = 0;
    while (total + 1 < cap) {
        ssize_t n = recv(fd, buf + total, cap - 1 - total, 0);
        if (n <= 0) break;
        total += (size_t)n;
    }
    close(fd);
    buf[total] = '\0';

    if (strncmp(buf, "HTTP/1.", 7) != 0) {
        free(buf);
        if (err_out) *err_out = DIRECT_POST_BAD_RESPONSE;
        return NULL;
    }
    const char *sp = strchr(buf, ' ');
    int status = (sp && isdigit((unsigned char)sp[1])) ? atoi(sp + 1) : 0;

    const char *body = strstr(buf, "\r\n\r\n");
    if (!body) {
        free(buf);
        if (err_out) *err_out = DIRECT_POST_BAD_RESPONSE;
        return NULL;
    }
    body += 4;

    tr_jv_t *root = tr_json_parse(body, strlen(body));
    if (status == 200 && root && tr_jv_is_obj(root)) {
        free(buf);
        if (err_out) *err_out = DIRECT_POST_OK;
        return root;
    }
    if (root && tr_jv_is_obj(root)) {
        const char *e = tr_jv_str(tr_jv_get(root, "error"), NULL);
        if (e && e[0] && err_msg && err_cap > 0) snprintf(err_msg, err_cap, "%s", e);
    }
    tr_json_free(root);
    free(buf);
    if (err_out) *err_out = DIRECT_POST_BAD_RESPONSE;
    return NULL;
}

static const char *local_host_name(void) {
    static char name[128];
    if (name[0]) return name;
    if (gethostname(name, sizeof(name) - 1) != 0) name[0] = '\0';
    name[sizeof(name) - 1] = '\0';
    if (!name[0]) snprintf(name, sizeof(name), "TailRemote");
    return name;
}

static void print_direct_urls(const tr_direct_settings_t *cfg) {
    if (!cfg->enabled || !cfg->token[0]) return;
    char ips[8][64];
    size_t n = tr_tailscale_local_ipv4s(ips, 8);
    if (n == 0) return;
    printf("URLs:\n");
    for (size_t i = 0; i < n; ++i) {
        char url[320];
        tr_host_format_direct_access_url(ips[i], cfg->port, cfg->token, cfg->totp_enabled,
                                         url, sizeof(url));
        if (url[0]) printf("  %s\n", url);
    }
}

/* With two-factor sign-in on, show the current rolling passcode and the authenticator
   enrollment payload so the seed token itself never has to be handed to a viewer. */
static void print_direct_two_factor(const tr_direct_settings_t *cfg) {
    if (!cfg->totp_enabled || !cfg->token[0]) return;
    char code[TR_TOTP_CODE_LEN];
    if (!tr_totp_code_for_token(cfg->token, (int64_t)time(NULL), code, sizeof(code))) return;
    printf("2FA code:   %s (seed stays local; viewers use rolling codes)\n", code);
    char enroll[TR_TOTP_URL_MAX];
    if (tr_totp_otpauth_url(cfg->token, local_host_name(), enroll, sizeof(enroll))) {
        printf("Enroll:     %s\n", enroll);
    }
}

static void print_direct_two_factor_response(const tr_jv_t *resp) {
    if (!tr_jv_bool(tr_jv_get(resp, "totpEnabled"), false)) return;
    const char *code = tr_jv_str(tr_jv_get(resp, "totpCode"), "");
    if (!code[0]) return;
    printf("2FA code:   %s (seed stays local; viewers use rolling codes)\n", code);
}

static int print_direct_code(void) {
    tr_direct_settings_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    tr_settings_load_direct(&cfg);
    if (!cfg.totp_enabled) {
        fprintf(stderr, "Direct Network 2FA is off. Turn it back on with `tailremote direct totp on`.\n");
        return 1;
    }
    char code[TR_TOTP_CODE_LEN];
    if (!cfg.token[0] ||
        !tr_totp_code_for_token(cfg.token, (int64_t)time(NULL), code, sizeof(code))) {
        fprintf(stderr, "No Direct Network access token yet. Enable Direct Network with `tailremote direct on`.\n");
        return 1;
    }
    printf("2FA:        on (HMAC-SHA1, %d digits, every %d s)\n", TR_TOTP_DIGITS, TR_TOTP_PERIOD);
    printf("Code:       %s (valid for %d s)\n", code, tr_totp_seconds_remaining((int64_t)time(NULL)));
    char enroll[TR_TOTP_URL_MAX];
    if (tr_totp_otpauth_url(cfg.token, local_host_name(), enroll, sizeof(enroll))) {
        printf("Enroll:     %s\n", enroll);
    }
    return 0;
}

static int cmd_direct(int argc, char **argv) {
    static const char *usage =
        "Usage: tailremote direct on [--port N] | off | rotate-token | set-token <CODE> | "
        "pin-token | unpin-token | totp on|off | code";
    if (argc < 1) {
        fprintf(stderr, "%s\n", usage);
        return 2;
    }

    const char *action = argv[0];
    if (strcmp(action, "code") == 0) {
        if (argc != 1) {
            fprintf(stderr, "Usage: tailremote direct code\n");
            return 2;
        }
        return print_direct_code();
    }
    bool has_enabled = false;
    bool want_enabled = false;
    bool has_port = false;
    long direct_port = 0;
    bool want_rotate = false;
    bool has_pinned = false;
    bool want_pinned = false;
    bool has_totp = false;
    bool want_totp = false;
    char manual_token[TR_MANUAL_TOKEN_MAX_LEN + 1] = {0};
    char json[160] = {0};

    if (strcmp(action, "on") == 0) {
        has_enabled = true;
        want_enabled = true;
        for (int i = 1; i < argc; ++i) {
            if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
                direct_port = strtol(argv[++i], NULL, 10);
                has_port = true;
            } else {
                fprintf(stderr, "Unknown option for 'direct on': %s\n", argv[i]);
                return 2;
            }
        }
        if (has_port) snprintf(json, sizeof(json), "{\"enabled\":true,\"port\":%ld}", direct_port);
        else snprintf(json, sizeof(json), "{\"enabled\":true}");
    } else if (strcmp(action, "off") == 0) {
        has_enabled = true;
        want_enabled = false;
        snprintf(json, sizeof(json), "{\"enabled\":false}");
    } else if (strcmp(action, "totp") == 0) {
        if (argc != 2) {
            fprintf(stderr, "Usage: tailremote direct totp on | off\n");
            return 2;
        }
        if (strcmp(argv[1], "on") == 0 || strcmp(argv[1], "true") == 0) {
            has_totp = true;
            want_totp = true;
        } else if (strcmp(argv[1], "off") == 0 || strcmp(argv[1], "false") == 0) {
            has_totp = true;
            want_totp = false;
        } else {
            fprintf(stderr, "Expected `on` or `off` after `tailremote direct totp`.\n");
            return 2;
        }
        snprintf(json, sizeof(json), "{\"totp\":%s}", want_totp ? "true" : "false");
    } else if (strcmp(action, "rotate-token") == 0) {
        if (argc != 1) {
            fprintf(stderr, "Usage: tailremote direct rotate-token\n");
            return 2;
        }
        want_rotate = true;
        snprintf(json, sizeof(json), "{\"rotateToken\":true}");
    } else if (strcmp(action, "set-token") == 0) {
        if (argc != 2) {
            fprintf(stderr, "Usage: tailremote direct set-token <CODE>\n");
            return 2;
        }
        if (!tr_settings_normalized_manual_token(argv[1], manual_token, sizeof(manual_token))) {
            fprintf(stderr, "%s\n", TR_MANUAL_TOKEN_REQUIREMENT);
            return 1;
        }
        snprintf(json, sizeof(json), "{\"token\":\"%s\"}", manual_token);
    } else if (strcmp(action, "pin-token") == 0) {
        if (argc != 1) {
            fprintf(stderr, "Usage: tailremote direct pin-token\n");
            return 2;
        }
        has_pinned = true;
        want_pinned = true;
        snprintf(json, sizeof(json), "{\"pinned\":true}");
    } else if (strcmp(action, "unpin-token") == 0) {
        if (argc != 1) {
            fprintf(stderr, "Usage: tailremote direct unpin-token\n");
            return 2;
        }
        has_pinned = true;
        want_pinned = false;
        snprintf(json, sizeof(json), "{\"pinned\":false}");
    } else {
        fprintf(stderr, "Unknown direct subcommand: %s\n%s\n", action, usage);
        return 2;
    }

    tr_network_settings_t net;
    tr_network_settings_load(&net);
    const uint16_t local_port = net.local_port;
    direct_post_err_t perr = DIRECT_POST_OK;
    char err_msg[192] = {0};
    tr_jv_t *resp = post_local_api(local_port, "/api/direct", json, &perr, err_msg, sizeof(err_msg));

    if (!resp) {
        if (perr != DIRECT_POST_NOT_RUNNING) {
            fprintf(stderr, "%s\n", err_msg[0] ? err_msg : "Could not update Direct Network settings.");
            return 1;
        }
        /* Host is not running: mutate the saved settings so the change applies on next start. */
        tr_direct_settings_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        tr_settings_load_direct(&cfg);
        if (has_enabled) cfg.enabled = want_enabled;
        if (has_port) {
            if (!tr_settings_is_valid_direct_port((int)direct_port, local_port, &net)) {
                char msg[192];
                tr_settings_direct_port_requirement(local_port, &net, msg, sizeof(msg));
                fprintf(stderr, "%s\n", msg);
                return 1;
            }
            cfg.port = (uint16_t)direct_port;
        }
        if (manual_token[0]) {
            snprintf(cfg.token, sizeof(cfg.token), "%s", manual_token);
            cfg.token_pinned = true;
        }
        if (has_totp) cfg.totp_enabled = want_totp;
        if (has_pinned) {
            if (want_pinned && !cfg.token[0] &&
                tr_host_generate_direct_token(cfg.token, sizeof(cfg.token)) != 0) {
                fprintf(stderr, "Failed to generate Direct Network token.\n");
                return 1;
            }
            cfg.token_pinned = want_pinned;
        }
        if (want_rotate) {
            if (cfg.token_pinned) {
                fprintf(stderr, "Access token is fixed. Release it with `tailremote direct unpin-token` before generating a new one.\n");
                return 1;
            }
            if (tr_host_generate_direct_token(cfg.token, sizeof(cfg.token)) != 0) {
                fprintf(stderr, "Failed to generate Direct Network token.\n");
                return 1;
            }
        } else if (cfg.enabled && !cfg.token[0]) {
            if (tr_host_generate_direct_token(cfg.token, sizeof(cfg.token)) != 0) {
                fprintf(stderr, "Failed to generate Direct Network token.\n");
                return 1;
            }
        }
        if (cfg.port == 0) cfg.port = TR_DIRECT_DEFAULT_PORT;
        if (!tr_settings_save_direct(&cfg)) {
            fprintf(stderr, "Failed to save Direct Network settings.\n");
            return 1;
        }
        printf("Direct:     %s (port %u%s%s%s)\n",
               cfg.enabled ? "enabled" : "disabled", (unsigned)cfg.port,
               cfg.token_pinned ? " \xc2\xb7 token fixed" : "",
               cfg.totp_enabled ? " \xc2\xb7 2FA codes" : "",
               cfg.enabled ? "; starts on next `tailremote up`" : "");
        print_direct_urls(&cfg);
        print_direct_two_factor(&cfg);
        return 0;
    }

    bool enabled = tr_jv_bool(tr_jv_get(resp, "enabled"), false);
    int64_t port = tr_jv_i64(tr_jv_get(resp, "port"), TR_DIRECT_DEFAULT_PORT);
    bool pinned = tr_jv_bool(tr_jv_get(resp, "tokenPinned"), false);
    const char *token = tr_jv_str(tr_jv_get(resp, "token"), "");
    bool resp_totp = tr_jv_bool(tr_jv_get(resp, "totpEnabled"), false);
    printf("Direct:     %s (port %lld%s%s)\n", enabled ? "enabled" : "disabled",
           (long long)port, pinned ? " \xc2\xb7 token fixed" : "",
           resp_totp ? " \xc2\xb7 2FA codes" : "");
    if (enabled) {
        char ips[8][64];
        size_t n = tr_tailscale_local_ipv4s(ips, 8);
        if (n > 0 && token && token[0]) {
            printf("URLs:\n");
            for (size_t i = 0; i < n; ++i) {
                char url[320];
                tr_host_format_direct_access_url(ips[i], (uint16_t)port, token, resp_totp,
                                                 url, sizeof(url));
                if (url[0]) printf("  %s\n", url);
            }
        }
    }
    print_direct_two_factor_response(resp);
    tr_json_free(resp);
    return 0;
}

static void print_network_settings(const tr_network_settings_t *net, uint16_t direct_port) {
    printf("HTTPS:      %u  (Tailscale Serve viewer port)\n", (unsigned)net->https_port);
    printf("Local:      %u  (loopback listener behind the tunnel)\n", (unsigned)net->local_port);
    printf("Direct:     %u  (LAN / VPN listener)\n", (unsigned)direct_port);
    if (net->control_server[0]) {
        printf("Control:    %s (self-hosted)\n", net->control_server);
    } else {
        printf("Control:    %s (official Tailscale)\n", TR_NET_OFFICIAL_CONTROL_SERVER);
    }
    if (net->tailscale_cli[0]) {
        printf("CLI:        %s\n", net->tailscale_cli);
    } else {
        printf("CLI:        auto-discovered (/usr/bin, /usr/local/bin, /bin)\n");
    }
}

static int print_network_response(tr_jv_t *resp) {
    const tr_jv_t *net = tr_jv_get(resp, "network");
    if (!tr_jv_is_obj(net)) return 0;
    tr_network_settings_t settings;
    tr_network_settings_load(&settings);
    settings.https_port = (uint16_t)tr_jv_i64(tr_jv_get(net, "httpsPort"), settings.https_port);
    settings.local_port = (uint16_t)tr_jv_i64(tr_jv_get(net, "localPort"), settings.local_port);
    settings.control_server[0] = '\0';
    const char *cs = tr_jv_str(tr_jv_get(net, "controlServer"), "");
    if (cs) snprintf(settings.control_server, sizeof(settings.control_server), "%s", cs);
    settings.tailscale_cli[0] = '\0';
    const char *cli = tr_jv_str(tr_jv_get(net, "tailscaleCLI"), "");
    if (cli) snprintf(settings.tailscale_cli, sizeof(settings.tailscale_cli), "%s", cli);

    tr_direct_settings_t direct;
    tr_settings_load_direct(&direct);
    print_network_settings(&settings, direct.port ? direct.port : TR_DIRECT_DEFAULT_PORT);
    const char *resolved = tr_jv_str(tr_jv_get(net, "tailscaleCLIResolved"), "");
    if (resolved && resolved[0]) printf("CLI (live): %s\n", resolved);
    if (tr_jv_bool(tr_jv_get(resp, "restartRequired"), false)) {
        printf("Restart the host for the new loopback port to take effect.\n");
    }
    const char *warn = tr_jv_str(tr_jv_get(resp, "networkWarning"), "");
    if (warn && warn[0]) printf("Warning:  %s\n", warn);
    return 0;
}

static int cmd_network(int argc, char **argv) {
    static const char *usage =
        "Usage: tailremote network [show | https-port <N> | local-port <N> | control-url <URL|empty> | cli-path <PATH|empty>]";
    tr_network_settings_t settings;
    tr_network_settings_load(&settings);
    tr_direct_settings_t direct;
    tr_settings_load_direct(&direct);

    const char *action = (argc >= 1) ? argv[0] : "show";
    if (strcmp(action, "show") == 0) {
        if (argc != 1) {
            fprintf(stderr, "%s\n", usage);
            return 2;
        }
        print_network_settings(&settings, direct.port ? direct.port : TR_DIRECT_DEFAULT_PORT);
        const char *resolved = tr_tailscale_cli_path();
        if (resolved && resolved[0]) printf("CLI (live): %s\n", resolved);
        return 0;
    }

    bool has_https = false, has_local = false, has_control = false, has_cli = false;
    char json[640] = {0};
    size_t pos = 0;
    json[pos++] = '{';

    if (strcmp(action, "https-port") == 0 || strcmp(action, "local-port") == 0) {
        if (argc != 2) {
            fprintf(stderr, "%s\n", usage);
            return 2;
        }
        char *end = NULL;
        long v = strtol(argv[1], &end, 10);
        if (!end || *end != '\0' || !tr_network_is_valid_port(v)) {
            char msg[128];
            snprintf(msg, sizeof(msg), "Port must be between %d and %d.", TR_NET_MIN_PORT, TR_NET_MAX_PORT);
            fprintf(stderr, "%s\n", msg);
            return 1;
        }
        if (strcmp(action, "https-port") == 0) {
            has_https = true;
            settings.https_port = (uint16_t)v;
        } else {
            has_local = true;
            settings.local_port = (uint16_t)v;
        }
    } else if (strcmp(action, "control-url") == 0) {
        if (argc != 2) {
            fprintf(stderr, "%s\n", usage);
            return 2;
        }
        char normalized[TR_NET_MAX_URL_LEN];
        if (!tr_network_normalize_control_server(argv[1], normalized, sizeof(normalized))) {
            fprintf(stderr, "Control server must be an http or https URL, for example https://headscale.example.com:8087.\n");
            return 1;
        }
        has_control = true;
        snprintf(settings.control_server, sizeof(settings.control_server), "%s", normalized);
    } else if (strcmp(action, "cli-path") == 0) {
        if (argc != 2) {
            fprintf(stderr, "%s\n", usage);
            return 2;
        }
        char normalized[TR_NET_MAX_CLI_LEN];
        if (!tr_network_normalize_cli_path(argv[1], normalized, sizeof(normalized))) {
            fprintf(stderr, "Tailscale CLI path must be an absolute path, for example /usr/bin/tailscale.\n");
            return 1;
        }
        if (normalized[0] && access(normalized, X_OK) != 0) {
            fprintf(stderr, "No executable tailscale CLI at %s.\n", normalized);
            return 1;
        }
        has_cli = true;
        snprintf(settings.tailscale_cli, sizeof(settings.tailscale_cli), "%s", normalized);
    } else {
        fprintf(stderr, "Unknown network subcommand: %s\n%s\n", action, usage);
        return 2;
    }

    if (settings.https_port == settings.local_port) {
        fprintf(stderr, "The HTTPS port and the loopback port must differ.\n");
        return 1;
    }
    uint16_t direct_port = direct.port ? direct.port : TR_DIRECT_DEFAULT_PORT;
    if (settings.https_port == direct_port || settings.local_port == direct_port) {
        char msg[192];
        tr_settings_direct_port_requirement(settings.local_port, &settings, msg, sizeof(msg));
        fprintf(stderr, "%s\n", msg);
        return 1;
    }

    if (has_https) {
        int r = snprintf(json + pos, sizeof(json) - pos, "%s\"httpsPort\":%u", pos > 1 ? "," : "",
                         (unsigned)settings.https_port);
        if (r < 0 || (size_t)r >= sizeof(json) - pos) return 1;
        pos += (size_t)r;
    }
    if (has_local) {
        int r = snprintf(json + pos, sizeof(json) - pos, "%s\"localPort\":%u", pos > 1 ? "," : "",
                         (unsigned)settings.local_port);
        if (r < 0 || (size_t)r >= sizeof(json) - pos) return 1;
        pos += (size_t)r;
    }
    if (has_control) {
        int r = snprintf(json + pos, sizeof(json) - pos, "%s\"controlServer\":\"%s\"",
                         pos > 1 ? "," : "", settings.control_server);
        if (r < 0 || (size_t)r >= sizeof(json) - pos) return 1;
        pos += (size_t)r;
    }
    if (has_cli) {
        int r = snprintf(json + pos, sizeof(json) - pos, "%s\"tailscaleCLI\":\"%s\"",
                         pos > 1 ? "," : "", settings.tailscale_cli);
        if (r < 0 || (size_t)r >= sizeof(json) - pos) return 1;
        pos += (size_t)r;
    }
    json[pos++] = '}';

    direct_post_err_t perr = DIRECT_POST_OK;
    char err_msg[192] = {0};
    tr_jv_t *resp = post_local_api(settings.local_port, "/api/network", json, &perr, err_msg,
                                   sizeof(err_msg));
    if (!resp) {
        if (perr != DIRECT_POST_NOT_RUNNING) {
            fprintf(stderr, "%s\n", err_msg[0] ? err_msg : "Could not update network settings.");
            return 1;
        }
        if (!tr_network_settings_save(&settings)) {
            fprintf(stderr, "Failed to save network settings.\n");
            return 1;
        }
        print_network_settings(&settings, direct_port);
        printf("Restart TailRemote for the change to take effect.\n");
        return 0;
    }
    int rc = print_network_response(resp);
    tr_json_free(resp);
    return rc;
}

static bool has_executable_in_path(const char *name) {
    const char *path = getenv("PATH");
    if (!path || !path[0]) return false;
    const char *p = path;
    while (*p) {
        const char *colon = strchr(p, ':');
        size_t dir_len = colon ? (size_t)(colon - p) : strlen(p);
        if (dir_len > 0 && dir_len + 1 + strlen(name) + 1 < PATH_MAX) {
            char full[PATH_MAX];
            memcpy(full, p, dir_len);
            full[dir_len] = '/';
            strcpy(full + dir_len + 1, name);
            if (access(full, X_OK) == 0) return true;
        }
        if (!colon) break;
        p = colon + 1;
    }
    return false;
}

static const char *probe_pipewire_state(void) {
#ifndef TAILREMOTE_HAS_PIPEWIRE
    return "disabled";
#else
    const char *remote = getenv("PIPEWIRE_REMOTE");
    if (!remote || !remote[0]) remote = "pipewire-0";
    const char *dirs[2] = { getenv("PIPEWIRE_RUNTIME_DIR"), getenv("XDG_RUNTIME_DIR") };
    for (int i = 0; i < 2; ++i) {
        if (!dirs[i] || !dirs[i][0]) continue;
        char sock[PATH_MAX];
        int n = snprintf(sock, sizeof(sock), "%s/%s", dirs[i], remote);
        if (n > 0 && (size_t)n < sizeof(sock) && access(sock, F_OK) == 0) {
            return "ok";
        }
    }
    return "no-socket";
#endif
}

static bool probe_gbm_available(void) {
    bool has_rw_node = false;
    for (int idx = 128; idx <= 135; ++idx) {
        char dev[32];
        snprintf(dev, sizeof(dev), "/dev/dri/renderD%d", idx);
        if (access(dev, R_OK | W_OK) == 0) {
            has_rw_node = true;
            break;
        }
    }
    if (!has_rw_node) return false;
    void *gbm = dlopen("libgbm.so.1", RTLD_LAZY | RTLD_LOCAL);
    if (!gbm) return false;
    dlclose(gbm);
    return true;
}

static void print_local_diagnostics(void) {
    char sys_line[256];
    tr_diag_format_system_line(sys_line, sizeof(sys_line));
    printf("System:     %s\n", sys_line);

    const char *sess_type = getenv("XDG_SESSION_TYPE");
    const char *desktop = getenv("XDG_CURRENT_DESKTOP");
    const char *wl_dpy = getenv("WAYLAND_DISPLAY");
    const char *hypr_sig = getenv("HYPRLAND_INSTANCE_SIGNATURE");
    printf("Env:        %s/%s, WAYLAND_DISPLAY=%s, hyprland=%s\n",
           (sess_type && sess_type[0]) ? sess_type : "unset",
           (desktop && desktop[0]) ? desktop : "unset",
           (wl_dpy && wl_dpy[0]) ? wl_dpy : "unset",
           (hypr_sig && hypr_sig[0]) ? "yes" : "no");

    char render_nodes[192];
    tr_diag_format_render_nodes(render_nodes, sizeof(render_nodes));

    tr_encoder_probe_t enc;
    tr_encoder_probe(&enc);
    const char *codecs = "none";
    if (enc.hevc && enc.h264) codecs = "H265,H264";
    else if (enc.hevc) codecs = "H265";
    else if (enc.h264) codecs = "H264";

    const char *gbm_state = probe_gbm_available() ? "yes" : "no";
    if (enc.vendor[0]) {
        printf("GPU/Enc:    %s, encoder=%s (%s), codecs=%s, gbm=%s\n",
               render_nodes, enc.backend, enc.vendor, codecs, gbm_state);
    } else {
        printf("GPU/Enc:    %s, encoder=%s, codecs=%s, gbm=%s\n",
               render_nodes, enc.backend, codecs, gbm_state);
    }

    const char *pw_state = probe_pipewire_state();
    bool has_wl_clip = has_executable_in_path("wl-copy") && has_executable_in_path("wl-paste");
    const char *portal_state = tr_diag_probe_portal();
    printf("Subsystems: pipewire=%s, portal=%s, wl-clipboard=%s\n",
           pw_state, portal_state, has_wl_clip ? "ok" : "missing");
    printf("Logs:       journalctl --user -u tailremote-host.service -n 50 --no-pager\n");
}

static void append_meta(char *buf, size_t cap, size_t *len, const char *part) {
    if (!part || !part[0] || *len + 1 >= cap) return;
    int n = snprintf(buf + *len, cap - *len, "%s%s", *len > 0 ? ", " : "", part);
    if (n > 0) {
        size_t added = (size_t)n;
        *len = (*len + added < cap) ? (*len + added) : (cap - 1);
    }
}

static const char *detect_platform_tag(const tr_jv_t *status_root) {
    if (status_root != NULL) {
        if (tr_jv_is_obj(tr_jv_get(status_root, "omarchy"))) {
            return "linux/omarchy";
        }
    } else {
        tr_omarchy_theme_t omarchy;
        if (tr_omarchy_read_theme(&omarchy) && omarchy.detected) {
            return "linux/omarchy";
        }
    }
    if (tr_hypr_detect()) {
        return "linux/hyprland";
    }
    return "linux/wayland";
}

static int cmd_status(int argc, char **argv) {
    tr_network_settings_t net;
    tr_network_settings_load(&net);
    uint16_t port = net.local_port;
    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            int v = atoi(argv[++i]);
            if (v > 0 && v <= 65535) port = (uint16_t)v;
        }
    }

    status_query_err_t qerr = STATUS_Q_OK;
    tr_jv_t *root = query_local_status(port, &qerr);

    printf("TailRemote %s (%s)\n", TAILREMOTE_VERSION, detect_platform_tag(root));

    if (!root) {
        if (qerr == STATUS_Q_NOT_RUNNING) {
            printf("Status:     Not running (start with: systemctl --user start tailremote-host.service)\n");
        } else if (qerr == STATUS_Q_TIMEOUT) {
            printf("Status:     Unresponsive (timed out querying 127.0.0.1:%u/api/status)\n", (unsigned)port);
        } else {
            printf("Status:     Error (invalid response from 127.0.0.1:%u/api/status)\n", (unsigned)port);
        }
        print_local_diagnostics();
        return 1;
    }

    printf("Status:     Running\n");

    const char *url = tr_jv_str(tr_jv_get(root, "url"), "");
    printf("URL:        %s\n", url[0] ? url : "(unavailable)");

    const tr_jv_t *net_obj = tr_jv_get(root, "network");
    if (tr_jv_is_obj(net_obj)) {
        printf("Network:    tailscale https=:%lld, host=:%lld, direct=:%lld\n",
               (long long)tr_jv_i64(tr_jv_get(net_obj, "httpsPort"), 0),
               (long long)tr_jv_i64(tr_jv_get(net_obj, "localPort"), 0),
               (long long)tr_jv_i64(tr_jv_get(net_obj, "directPort"), 0));
        printf("Control:    %s\n",
               tr_jv_str(tr_jv_get(net_obj, "controlServerDisplay"), TR_NET_OFFICIAL_CONTROL_SERVER));
        const char *cli = tr_jv_str(tr_jv_get(net_obj, "tailscaleCLIResolved"), "");
        if (cli && cli[0]) printf("Tailscale:  cli=%s\n", cli);
    }
    const char *net_warn = tr_jv_str(tr_jv_get(root, "networkWarning"), "");
    if (net_warn && net_warn[0]) printf("NetWarn:    %s\n", net_warn);

    const tr_jv_t *direct = tr_jv_get(root, "direct");
    bool direct_enabled = tr_jv_bool(tr_jv_get(direct, "enabled"), false);
    int64_t direct_port = tr_jv_i64(tr_jv_get(direct, "port"), TR_DIRECT_DEFAULT_PORT);
    bool direct_pinned = tr_jv_bool(tr_jv_get(direct, "tokenPinned"), false);
    if (direct_enabled) {
        printf("Direct:     enabled (port %lld%s)\n", (long long)direct_port,
               direct_pinned ? ", token fixed" : "");
    } else {
        printf("Direct:     disabled\n");
    }

    const tr_jv_t *displays = tr_jv_get(root, "displays");
    size_t disp_count = tr_jv_is_arr(displays) ? tr_jv_len(displays) : 0;
    if (disp_count > 0) {
        printf("Displays:   %zu\n", disp_count);
        for (size_t i = 0; i < disp_count; ++i) {
            const tr_jv_t *d = tr_jv_at(displays, i);
            const char *name = tr_jv_str(tr_jv_get(d, "name"), "");
            if (!name[0]) name = tr_jv_str(tr_jv_get(d, "id"), "Display");
            int64_t w = tr_jv_i64(tr_jv_get(d, "width"), 0);
            int64_t h = tr_jv_i64(tr_jv_get(d, "height"), 0);
            int64_t pw = tr_jv_i64(tr_jv_get(d, "pixelWidth"), 0);
            int64_t ph = tr_jv_i64(tr_jv_get(d, "pixelHeight"), 0);
            int64_t hz = tr_jv_i64(tr_jv_get(d, "refreshRate"), 0);

            char meta[256];
            meta[0] = '\0';
            size_t mlen = 0;
            char tmp[64];
            if (w > 0 && h > 0) {
                snprintf(tmp, sizeof(tmp), "%lldx%lld", (long long)w, (long long)h);
                append_meta(meta, sizeof(meta), &mlen, tmp);
            }
            if (pw > 0 && ph > 0 && (pw != w || ph != h)) {
                snprintf(tmp, sizeof(tmp), "%lldx%lld px", (long long)pw, (long long)ph);
                append_meta(meta, sizeof(meta), &mlen, tmp);
            }
            if (hz > 0) {
                snprintf(tmp, sizeof(tmp), "%lldHz", (long long)hz);
                append_meta(meta, sizeof(meta), &mlen, tmp);
            }
            if (tr_jv_bool(tr_jv_get(d, "primary"), false)) append_meta(meta, sizeof(meta), &mlen, "primary");
            if (tr_jv_bool(tr_jv_get(d, "isVirtual"), false)) append_meta(meta, sizeof(meta), &mlen, "virtual");
            if (mlen > 0) {
                printf("  - %s (%s)\n", name, meta);
            } else {
                printf("  - %s\n", name);
            }
        }
    } else {
        printf("Displays:   none\n");
    }

    const tr_jv_t *sessions = tr_jv_get(root, "sessions");
    size_t sess_count = tr_jv_is_arr(sessions) ? tr_jv_len(sessions) : 0;
    int64_t conns = tr_jv_i64(tr_jv_get(root, "connections"), 0);
    bool any_relayed = false;
    char relay_regions[128];
    relay_regions[0] = '\0';
    size_t rlen = 0;

    if (sess_count > 0) {
        printf("Sessions:\n");
        for (size_t i = 0; i < sess_count; ++i) {
            const tr_jv_t *s = tr_jv_at(sessions, i);
            int64_t w = tr_jv_i64(tr_jv_get(s, "width"), 0);
            int64_t h = tr_jv_i64(tr_jv_get(s, "height"), 0);
            int64_t fps = tr_jv_i64(tr_jv_get(s, "fps"), 0);
            const char *enc = tr_jv_str(tr_jv_get(s, "encoder"), "");
            const char *cap = tr_jv_str(tr_jv_get(s, "capture"), "");
            const char *npath = tr_jv_str(tr_jv_get(s, "networkPath"), "");
            bool is_direct = tr_jv_bool(tr_jv_get(s, "direct"), false);
            const char *cstate = tr_jv_str(tr_jv_get(s, "connectionState"), "");
            const char *istate = tr_jv_str(tr_jv_get(s, "iceState"), "");
            const tr_jv_t *frames_v = tr_jv_get(s, "framesEncoded");

            if (strncmp(npath, "relay:", 6) == 0) {
                any_relayed = true;
                const char *reg = npath + 6;
                if (reg[0] && !strstr(relay_regions, reg)) {
                    append_meta(relay_regions, sizeof(relay_regions), &rlen, reg);
                }
            }

            char meta[384];
            meta[0] = '\0';
            size_t mlen = 0;
            char tmp[64];
            if (w > 0 && h > 0) {
                snprintf(tmp, sizeof(tmp), "%lldx%lld", (long long)w, (long long)h);
                append_meta(meta, sizeof(meta), &mlen, tmp);
            }
            if (fps > 0) {
                snprintf(tmp, sizeof(tmp), "%lldfps", (long long)fps);
                append_meta(meta, sizeof(meta), &mlen, tmp);
            }
            if (enc[0]) append_meta(meta, sizeof(meta), &mlen, enc);
            if (cap[0]) append_meta(meta, sizeof(meta), &mlen, cap);
            if (npath[0]) append_meta(meta, sizeof(meta), &mlen, npath);
            else if (is_direct) append_meta(meta, sizeof(meta), &mlen, "direct");
            if (cstate[0]) append_meta(meta, sizeof(meta), &mlen, cstate);
            if (istate[0] && strcmp(istate, "connected") != 0) {
                snprintf(tmp, sizeof(tmp), "ice=%s", istate);
                append_meta(meta, sizeof(meta), &mlen, tmp);
            }
            if (tr_jv_is_num(frames_v)) {
                snprintf(tmp, sizeof(tmp), "frames=%lld", (long long)tr_jv_i64(frames_v, 0));
                append_meta(meta, sizeof(meta), &mlen, tmp);
            }
            if (mlen > 0) {
                printf("  - %s\n", meta);
            } else {
                const char *sid = tr_jv_str(tr_jv_get(s, "id"), "active");
                printf("  - %s\n", sid[0] ? sid : "active");
            }
        }
    } else if (conns > 0) {
        printf("Sessions:   %lld\n", (long long)conns);
    } else {
        printf("Sessions:   none\n");
    }

    const char *last_err = tr_jv_str(tr_jv_get(root, "lastSessionError"), "");
    if (last_err[0]) {
        printf("LastError:  %s\n", last_err);
    }
    const char *net_err = tr_jv_str(tr_jv_get(root, "networkError"), "");
    if (net_err[0]) {
        printf("NetworkError: %s\n", net_err);
    }

    print_local_diagnostics();

    if (any_relayed) {
        printf("\nHints:\n");
        if (relay_regions[0]) {
            printf("  - Active session is relayed via DERP (%s). Run `tailscale netcheck` and check proxy bypass (Tailscale app, 100.64.0.0/10, fd7a:115c:a1e0::/48), IPv6, or router UPnP/NAT-PMP.\n",
                   relay_regions);
        } else {
            printf("  - Active session is relayed via DERP. Run `tailscale netcheck` and check proxy bypass (Tailscale app, 100.64.0.0/10, fd7a:115c:a1e0::/48), IPv6, or router UPnP/NAT-PMP.\n");
        }
    }

    tr_json_free(root);
    return 0;
}

static int cmd_up(int argc, char **argv) {
    tr_host_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));

    /* Settings first, flags second: `tailremote network ...` is the documented way to
       change this machine's layout, explicit flags still override for one-off runs. */
    tr_network_settings_t net;
    tr_network_settings_load(&net);
    cfg.port = net.local_port;
    cfg.https_port = net.https_port;
    tr_tailscale_set_cli_path(net.tailscale_cli);
    if (net.control_server[0]) {
        printf("Control plane: %s (self-hosted)\n", net.control_server);
    }

    char default_web[PATH_MAX];
    resolve_default_web_dir(default_web, sizeof(default_web));
    cfg.web_dir = default_web;

    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            int p = atoi(argv[++i]);
            if (p <= 0 || p > 65535) {
                fprintf(stderr, "Invalid --port value\n");
                return 1;
            }
            cfg.port = (uint16_t)p;
        } else if (strcmp(argv[i], "--https-port") == 0 && i + 1 < argc) {
            int p = atoi(argv[++i]);
            if (p <= 0 || p > 65535) {
                fprintf(stderr, "Invalid --https-port value\n");
                return 1;
            }
            cfg.https_port = (uint16_t)p;
        } else if (strcmp(argv[i], "--web-dir") == 0 && i + 1 < argc) {
            cfg.web_dir = argv[++i];
        } else if (strcmp(argv[i], "--headless") == 0) {
            cfg.headless = true;
        } else if (strcmp(argv[i], "--direct") == 0) {
            cfg.direct_mode = true;
        } else if (strcmp(argv[i], "--token") == 0 && i + 1 < argc) {
            cfg.direct_token = argv[++i];
        } else if (strcmp(argv[i], "--totp") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            if (strcmp(v, "on") == 0 || strcmp(v, "true") == 0) {
                cfg.direct_totp_set = true;
                cfg.direct_totp_enabled = true;
            } else if (strcmp(v, "off") == 0 || strcmp(v, "false") == 0) {
                cfg.direct_totp_set = true;
                cfg.direct_totp_enabled = false;
            } else {
                fprintf(stderr, "Expected 'on' or 'off' after --totp\n");
                return 1;
            }
        } else if (strcmp(argv[i], "--no-serve") == 0) {
            cfg.no_serve = true;
        } else if (strcmp(argv[i], "--allow-local") == 0) {
            cfg.allow_local_offer = true;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_help();
            return 0;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            return 1;
        }
    }

    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    tr_host_t *host = tr_host_create(&cfg);
    if (!host) {
        fprintf(stderr, "Failed to initialize TailRemote host\n");
        return 1;
    }
    if (tr_host_start(host) != 0) {
        fprintf(stderr, "Failed to start HTTP server on port %u\n", (unsigned)cfg.port);
        tr_host_destroy(host);
        return 1;
    }

    printf("TailRemote %s running\n", TAILREMOTE_VERSION);
    printf("  Local HTTP: http://%s:%u\n",
           cfg.direct_mode ? "0.0.0.0" : "127.0.0.1",
           (unsigned)tr_host_http_port(host));
    printf("  Viewer URL: %s\n", tr_host_url(host));
    if (cfg.direct_mode) {
        printf("  Auth Token: %s\n", tr_host_direct_token(host));
        if (tr_host_direct_totp_enabled(host)) {
            printf("  Two-factor: on - viewers enter a rolling 6-digit code, not the token\n");
            char code[TR_TOTP_CODE_LEN];
            if (tr_totp_code_for_token(tr_host_direct_token(host), (int64_t)time(NULL), code,
                                       sizeof(code))) {
                printf("  2FA code:   %s\n", code);
            }
            char enroll[TR_TOTP_URL_MAX];
            if (tr_totp_otpauth_url(tr_host_direct_token(host), local_host_name(), enroll,
                                    sizeof(enroll))) {
                printf("  Enroll URL: %s\n", enroll);
            }
        }
    }
    printf("Press Ctrl+C to stop.\n");
    fflush(stdout);

    struct timespec ts = { .tv_sec = 0, .tv_nsec = 200000000L };
    while (!g_stop) {
        nanosleep(&ts, NULL);
    }

    printf("\nShutting down TailRemote...\n");
    tr_host_destroy(host);
    return 0;
}

static int cmd_panel(int argc, char **argv) {
    tr_panel_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    tr_network_settings_t net;
    tr_network_settings_load(&net);
    cfg.host_port = net.local_port;
    cfg.preview_scale = 2;

    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            int p = atoi(argv[++i]);
            if (p <= 0 || p > 65535) {
                fprintf(stderr, "Invalid --port value\n");
                return 1;
            }
            cfg.host_port = (uint16_t)p;
        } else if (strcmp(argv[i], "--theme") == 0 && i + 1 < argc) {
            cfg.theme_path = argv[++i];
        } else if (strcmp(argv[i], "--render-preview") == 0 && i + 1 < argc) {
            cfg.render_preview_path = argv[++i];
        } else if (strcmp(argv[i], "--preview-update-sheet") == 0) {
            cfg.preview_update_sheet = true;
        } else if (strcmp(argv[i], "--scale") == 0 && i + 1 < argc) {
            int s = atoi(argv[++i]);
            if (s < 1 || s > 4) {
                fprintf(stderr, "Invalid --scale value (expected 1..4)\n");
                return 1;
            }
            cfg.preview_scale = s;
        } else if (strcmp(argv[i], "--fuzz-seed") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "Invalid --fuzz-seed value\n");
                return 1;
            }
            const char *s = argv[++i];
            char *end = NULL;
            errno = 0;
            unsigned long long v = strtoull(s, &end, 0);
            if (s[0] < '0' || s[0] > '9' || errno != 0 || !end || *end != '\0') {
                fprintf(stderr, "Invalid --fuzz-seed value\n");
                return 1;
            }
            cfg.fuzz_seed = (uint64_t)v;
        } else if (strcmp(argv[i], "--fuzz-steps") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "Invalid --fuzz-steps value\n");
                return 1;
            }
            const char *s = argv[++i];
            char *end = NULL;
            errno = 0;
            long long v = strtoll(s, &end, 10);
            if (s[0] < '0' || s[0] > '9' || errno != 0 || !end || *end != '\0' || v < 1 || v > INT_MAX) {
                fprintf(stderr, "Invalid --fuzz-steps value\n");
                return 1;
            }
            cfg.fuzz_steps = (int)v;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_help();
            return 0;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            return 1;
        }
    }

    if (cfg.render_preview_path && cfg.render_preview_path[0]) {
        return tr_panel_render_preview(&cfg);
    }
    return tr_panel_run(&cfg);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        const char *wl = getenv("WAYLAND_DISPLAY");
        if (wl && wl[0] != '\0') {
            return cmd_panel(0, NULL);
        }
        return cmd_up(0, NULL);
    }
    if (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-v") == 0) {
        printf("tailremote %s (%s)\n", TAILREMOTE_VERSION, detect_platform_tag(NULL));
        return 0;
    }
    if (strcmp(argv[1], "help") == 0 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
        print_help();
        return 0;
    }
    if (strcmp(argv[1], "start") == 0) {
        return tr_cli_cmd_start(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "stop") == 0) {
        return tr_cli_cmd_stop(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "status") == 0) {
        return cmd_status(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "direct") == 0) {
        /* Two handlers after the merge: upstream's tr_cli_cmd_direct() keeps on/off/
           rotate-token/port/status/token (asserted by tests/contracts/test_cli_subcommands.c),
           while this fork's cmd_direct() owns set-token/pin-token/unpin-token/totp/code. */
        if (argc >= 3 && (strcmp(argv[2], "set-token") == 0 || strcmp(argv[2], "pin-token") == 0 ||
                          strcmp(argv[2], "unpin-token") == 0 || strcmp(argv[2], "totp") == 0 ||
                          strcmp(argv[2], "code") == 0)) {
            return cmd_direct(argc - 2, argv + 2);
        }
        return tr_cli_cmd_direct(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "update") == 0) {
        return tr_cli_cmd_update(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "wake") == 0) {
        return tr_cli_cmd_wake(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "panel") == 0) {
        return cmd_panel(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "--render-preview") == 0) {
        return cmd_panel(argc - 1, argv + 1);
    }
    if (strcmp(argv[1], "up") == 0) {
        return cmd_up(argc - 2, argv + 2);
    }
    /* Fork: `tailremote network ...` reads/writes the settings.json `network` section
       (plus the TAILREMOTE_* env overrides). `direct` is dispatched above. */
    if (strcmp(argv[1], "network") == 0) {
        return cmd_network(argc - 2, argv + 2);
    }
    fprintf(stderr, "Error: Unknown command: %s\n\n", argv[1]);
    print_help();
    return 2;
}
