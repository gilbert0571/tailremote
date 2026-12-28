#include "tr_settings.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#ifdef __linux__
#include <sys/random.h>
#endif
#include <sys/stat.h>
#include <unistd.h>

static bool verify_or_repair_parent_dir(const char *path, bool create_missing) {
    char dir[PATH_MAX];
    snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
    if (!slash || slash == dir) return true;
    *slash = '\0';

    if (create_missing) {
        for (char *p = dir + 1; *p; ++p) {
            if (*p == '/') {
                *p = '\0';
                (void)mkdir(dir, 0755);
                *p = '/';
            }
        }
        (void)mkdir(dir, 0700);
    }

    struct stat st;
    if (lstat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
        return false;
    }
    uid_t uid = geteuid();
    if (st.st_uid == uid) {
        if ((st.st_mode & 0777) != 0700) {
            if (chmod(dir, 0700) != 0) return false;
        }
        return true;
    }
    return st.st_uid == 0 && (st.st_mode & S_ISVTX) != 0;
}

bool tr_settings_config_dir(char *out, size_t cap) {
    if (!out || cap == 0) return false;
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && xdg[0]) {
        int n = snprintf(out, cap, "%s/tailremote", xdg);
        return n > 0 && (size_t)n < cap;
    }
    const char *home = getenv("HOME");
    if (!home || !home[0]) return false;
    int n = snprintf(out, cap, "%s/.config/tailremote", home);
    return n > 0 && (size_t)n < cap;
}

bool tr_settings_path(char *out, size_t cap) {
    if (!out || cap == 0) return false;
    const char *override = getenv("TAILREMOTE_SETTINGS_PATH");
    if (override && override[0]) {
        int n = snprintf(out, cap, "%s", override);
        return n > 0 && (size_t)n < cap;
    }
    char dir[PATH_MAX];
    if (!tr_settings_config_dir(dir, sizeof(dir))) return false;
    int n = snprintf(out, cap, "%s/settings.json", dir);
    return n > 0 && (size_t)n < cap;
}

int tr_settings_lock_acquire(const char *path) {
    if (!path || !path[0]) return -1;
    if (!verify_or_repair_parent_dir(path, true)) return -1;

    char lock_path[PATH_MAX];
    int n = snprintf(lock_path, sizeof(lock_path), "%s.lock", path);
    if (n <= 0 || (size_t)n >= sizeof(lock_path)) return -1;

    int fd = open(lock_path, O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return -1;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid()) {
        close(fd);
        return -1;
    }
    (void)fchmod(fd, 0600);

    while (flock(fd, LOCK_EX) != 0) {
        if (errno == EINTR) continue;
        close(fd);
        return -1;
    }
    return fd;
}

void tr_settings_lock_release(int lock_fd) {
    if (lock_fd < 0) return;
    (void)flock(lock_fd, LOCK_UN);
    close(lock_fd);
}

bool tr_settings_write_atomic_0600(const char *path, const char *data, size_t len) {
    if (!path || !path[0] || (!data && len > 0)) return false;
    if (!verify_or_repair_parent_dir(path, true)) return false;

    char tmp[PATH_MAX];
    int fd = -1;
    for (int attempt = 0; attempt < 8; ++attempt) {
        uint8_t rnd[8] = {0};
        size_t got = 0;
#ifdef __linux__
        while (got < sizeof(rnd)) {
            ssize_t r = getrandom(rnd + got, sizeof(rnd) - got, 0);
            if (r > 0) {
                got += (size_t)r;
                continue;
            }
            if (r < 0 && errno == EINTR) continue;
            break;
        }
#endif
        if (got < sizeof(rnd)) {
            int ufd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
            if (ufd >= 0) {
                while (got < sizeof(rnd)) {
                    ssize_t r = read(ufd, rnd + got, sizeof(rnd) - got);
                    if (r > 0) {
                        got += (size_t)r;
                        continue;
                    }
                    if (r < 0 && errno == EINTR) continue;
                    break;
                }
                close(ufd);
            }
        }
        static const char hex[] = "0123456789abcdef";
        char suffix[17];
        for (size_t i = 0; i < sizeof(rnd); ++i) {
            suffix[i * 2] = hex[rnd[i] >> 4];
            suffix[i * 2 + 1] = hex[rnd[i] & 0x0F];
        }
        suffix[16] = '\0';
        int tn = snprintf(tmp, sizeof(tmp), "%s.%ld.%s.tmp", path, (long)getpid(), suffix);
        if (tn <= 0 || (size_t)tn >= sizeof(tmp)) return false;
        fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd >= 0) break;
        if (errno != EEXIST) return false;
    }
    if (fd < 0) return false;
    if (fchmod(fd, 0600) != 0) {
        close(fd);
        (void)unlink(tmp);
        return false;
    }

    size_t written = 0;
    while (written < len) {
        ssize_t n = write(fd, data + written, len - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            (void)unlink(tmp);
            return false;
        }
        written += (size_t)n;
    }

    if (fsync(fd) != 0) {
        close(fd);
        (void)unlink(tmp);
        return false;
    }
    if (close(fd) != 0) {
        (void)unlink(tmp);
        return false;
    }
    if (rename(tmp, path) != 0) {
        (void)unlink(tmp);
        return false;
    }
    return true;
}

static bool manual_token_char_allowed(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z');
}

static bool is_short_crockford_token(const char *token) {
    static const char alphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
    if (!token || strlen(token) != TR_DIRECT_SHORT_TOKEN_LEN) return false;
    for (size_t i = 0; i < TR_DIRECT_SHORT_TOKEN_LEN; ++i) {
        if (!strchr(alphabet, (int)token[i])) return false;
    }
    return true;
}

bool tr_settings_normalize_manual_token(const char *candidate, char *out, size_t cap) {
    if (!candidate || !out || cap == 0) return false;
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)candidate; *p; ++p) {
        unsigned char c = *p;
        if (c == 0x20 || c == 0x09 || c == 0x0D || c == 0x0A || c == 0x2D || c == 0x5F) {
            continue;
        }
        if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 'a' + 'A');
        if (!manual_token_char_allowed(c)) {
            out[0] = '\0';
            return false;
        }
        if (n + 1 >= cap) {
            out[0] = '\0';
            return false;
        }
        out[n++] = (char)c;
    }
    out[n] = '\0';
    return true;
}

bool tr_settings_is_valid_manual_token(const char *token) {
    if (!token) return false;
    size_t len = strlen(token);
    if (len < TR_MANUAL_TOKEN_MIN_LEN || len > TR_MANUAL_TOKEN_MAX_LEN) return false;
    for (size_t i = 0; i < len; ++i) {
        if (!manual_token_char_allowed((unsigned char)token[i])) return false;
    }
    /* 6-character tokens stay in the generated short-token alphabet so the tolerant
       short-code normalization never has to rewrite a typed character. */
    if (len == TR_DIRECT_SHORT_TOKEN_LEN && !is_short_crockford_token(token)) return false;
    return true;
}

bool tr_settings_normalized_manual_token(const char *candidate, char *out, size_t cap) {
    if (!tr_settings_normalize_manual_token(candidate, out, cap)) return false;
    if (!tr_settings_is_valid_manual_token(out)) {
        if (out && cap > 0) out[0] = '\0';
        return false;
    }
    return true;
}

/* ---------------------------------------------------------------------------
 * Network settings (Tailscale Serve HTTPS port, local listener, control plane,
 * tailscale CLI path). Mirrors NetworkSettings.swift so a settings.json written
 * by one platform is readable by the others.
 * ------------------------------------------------------------------------- */

void tr_network_settings_default(tr_network_settings_t *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->https_port = TR_NET_DEFAULT_HTTPS_PORT;
    out->local_port = TR_NET_DEFAULT_LOCAL_PORT;
}

bool tr_network_is_valid_port(int64_t port) {
    return port >= TR_NET_MIN_PORT && port <= TR_NET_MAX_PORT;
}

static void trim_ascii_ws(const char *in, char *out, size_t cap) {
    const char *start = in;
    while (*start && isspace((unsigned char)*start)) ++start;
    size_t n = strlen(start);
    while (n > 0 && isspace((unsigned char)start[n - 1])) --n;
    if (n > cap - 1) n = cap - 1;
    memcpy(out, start, n);
    out[n] = '\0';
}

static bool parse_port_digits(const char *s, size_t n) {
    if (n == 0 || n > 5) return false;
    long v = 0;
    for (size_t i = 0; i < n; ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        v = v * 10 + (s[i] - '0');
    }
    return v >= 1 && v <= 65535;
}

bool tr_network_normalize_control_server(const char *in, char *out, size_t cap) {
    if (!in || !out || cap < 8) return false;
    if (strlen(in) >= TR_NET_MAX_URL_LEN) return false;
    char trimmed[TR_NET_MAX_URL_LEN];
    trim_ascii_ws(in, trimmed, sizeof(trimmed));
    if (!trimmed[0]) {
        out[0] = '\0';
        return true;
    }
    const char *sep = strstr(trimmed, "://");
    if (!sep) return false;
    size_t scheme_len = (size_t)(sep - trimmed);
    const char *scheme = NULL;
    if (scheme_len == 5 && strncasecmp(trimmed, "https", 5) == 0) scheme = "https";
    else if (scheme_len == 4 && strncasecmp(trimmed, "http", 4) == 0) scheme = "http";
    else return false;

    const char *rest = sep + 3;
    if (!rest[0] || strstr(rest, "://")) return false;
    /* Reject credentials, query strings, fragments, spaces and any other junk:
       the value is interpolated into CLI arguments and log lines. */
    for (const unsigned char *p = (const unsigned char *)rest; *p; ++p) {
        unsigned char c = *p;
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '-' || c == '.' || c == '_' || c == ':' || c == '/' || c == '[' || c == ']';
        if (!ok) return false;
    }
    const char *slash = strchr(rest, '/');
    size_t host_len = slash ? (size_t)(slash - rest) : strlen(rest);
    if (host_len == 0) return false;
    int in_brackets = 0;
    const char *port_colon = NULL;
    for (size_t i = 0; i < host_len; ++i) {
        char c = rest[i];
        if (c == '[') {
            if (in_brackets) return false;
            in_brackets = 1;
            continue;
        }
        if (c == ']') {
            if (!in_brackets) return false;
            in_brackets = 0;
            port_colon = NULL;
            continue;
        }
        if (c == ':' && !in_brackets) port_colon = &rest[i];
    }
    if (in_brackets) return false;
    if (port_colon && !parse_port_digits(port_colon + 1, host_len - (size_t)(port_colon - rest) - 1)) {
        return false;
    }

    char normalized[TR_NET_MAX_URL_LEN];
    int n = snprintf(normalized, sizeof(normalized), "%s://%s", scheme, rest);
    if (n <= 0 || (size_t)n >= sizeof(normalized)) return false;
    size_t len = (size_t)n;
    while (len > 0 && normalized[len - 1] == '/') --len;
    normalized[len] = '\0';
    if (len + 1 > cap) return false;
    memcpy(out, normalized, len + 1);
    return true;
}

/* Lexical standardization (no filesystem access), matching URL/`standardizedFileURL`
   behaviour: collapses repeated slashes, drops '.' and resolves '..' segments. */
static bool standardize_path_lexically(const char *in, char *out, size_t cap) {
    char work[TR_NET_MAX_CLI_LEN];
    size_t in_len = strlen(in);
    if (in_len == 0 || in_len >= sizeof(work)) return false;
    memcpy(work, in, in_len + 1);

    char *segments[128];
    size_t count = 0;
    char *save = NULL;
    for (char *tok = strtok_r(work, "/", &save); tok; tok = strtok_r(NULL, "/", &save)) {
        if (strcmp(tok, ".") == 0) continue;
        if (strcmp(tok, "..") == 0) {
            if (count > 0) --count;
            continue;
        }
        if (count >= sizeof(segments) / sizeof(segments[0])) return false;
        segments[count++] = tok;
    }

    char joined[TR_NET_MAX_CLI_LEN];
    joined[0] = '\0';
    size_t pos = 0;
    if (count == 0) {
        snprintf(joined, sizeof(joined), "/");
    } else {
        for (size_t i = 0; i < count; ++i) {
            int r = snprintf(joined + pos, sizeof(joined) - pos, "/%s", segments[i]);
            if (r < 0 || (size_t)r >= sizeof(joined) - pos) return false;
            pos += (size_t)r;
        }
    }
    if (pos + 1 > cap) return false;
    memcpy(out, joined, pos + 1);
    return true;
}

bool tr_network_normalize_cli_path(const char *in, char *out, size_t cap) {
    if (!in || !out || cap < 2) return false;
    if (strlen(in) >= TR_NET_MAX_CLI_LEN) return false;
    char trimmed[TR_NET_MAX_CLI_LEN];
    trim_ascii_ws(in, trimmed, sizeof(trimmed));
    if (!trimmed[0]) {
        out[0] = '\0';
        return true;
    }
    if (trimmed[0] != '/') return false;
    return standardize_path_lexically(trimmed, out, cap);
}

/* Ports the Direct Network listener may never occupy: the configured Tailscale Serve
   HTTPS port, the configured local HTTP port, and the live main listener port. All
   three are user-configurable, so nothing here is hard-coded any more. */
static size_t reserved_direct_ports(uint16_t out[3], uint16_t host_port,
                                    const tr_network_settings_t *net) {
    uint16_t https = (net && net->https_port) ? net->https_port : TR_NET_DEFAULT_HTTPS_PORT;
    uint16_t local = (net && net->local_port) ? net->local_port : TR_NET_DEFAULT_LOCAL_PORT;
    uint16_t candidates[3] = { https, local, host_port };
    size_t n = 0;
    for (size_t i = 0; i < 3; ++i) {
        uint16_t p = candidates[i];
        if (p == 0) continue;
        bool dup = false;
        for (size_t j = 0; j < n; ++j) {
            if (out[j] == p) { dup = true; break; }
        }
        if (!dup) out[n++] = p;
    }
    return n;
}

void tr_settings_direct_port_requirement(uint16_t host_port, const tr_network_settings_t *net,
                                         char *out, size_t cap) {
    uint16_t reserved[3];
    size_t n = reserved_direct_ports(reserved, host_port, net);
    char list[64];
    size_t pos = 0;
    list[0] = '\0';
    for (size_t i = 0; i < n; ++i) {
        int r = snprintf(list + pos, sizeof(list) - pos, "%s%u", i ? ", " : "", (unsigned)reserved[i]);
        if (r < 0 || (size_t)r >= sizeof(list) - pos) break;
        pos += (size_t)r;
    }
    if (n > 0) {
        snprintf(out, cap, "Port must be between %d and %d (excluding %s).",
                 TR_NET_MIN_PORT, TR_NET_MAX_PORT, list);
    } else {
        snprintf(out, cap, "Port must be between %d and %d.", TR_NET_MIN_PORT, TR_NET_MAX_PORT);
    }
}

void tr_settings_direct_port_requirement_short(uint16_t host_port, const tr_network_settings_t *net,
                                               char *out, size_t cap) {
    uint16_t reserved[3];
    size_t n = reserved_direct_ports(reserved, host_port, net);
    char list[48];
    size_t pos = 0;
    list[0] = '\0';
    for (size_t i = 0; i < n; ++i) {
        int r = snprintf(list + pos, sizeof(list) - pos, "%s%u", i ? "/" : "", (unsigned)reserved[i]);
        if (r < 0 || (size_t)r >= sizeof(list) - pos) break;
        pos += (size_t)r;
    }
    if (n > 0) {
        snprintf(out, cap, "Port must be %d-%d (not %s)", TR_NET_MIN_PORT, TR_NET_MAX_PORT, list);
    } else {
        snprintf(out, cap, "Port must be %d-%d", TR_NET_MIN_PORT, TR_NET_MAX_PORT);
    }
}

bool tr_settings_is_valid_direct_port(int port, uint16_t host_port, const tr_network_settings_t *net) {
    if (!tr_network_is_valid_port(port)) return false;
    uint16_t reserved[3];
    size_t n = reserved_direct_ports(reserved, host_port, net);
    for (size_t i = 0; i < n; ++i) {
        if (port == (int)reserved[i]) return false;
    }
    return true;
}

bool tr_settings_parse_direct_port_jv(const tr_jv_t *v, uint16_t host_port,
                                      const tr_network_settings_t *net, uint16_t *port_out) {
    if (!v || v->type != TR_JV_NUMBER) return false;
    int64_t p = 0;
    if (v->u.num.is_int) {
        p = v->u.num.i;
    } else {
        double d = v->u.num.d;
        if (!(d >= 1024.0 && d <= 65535.0)) return false;
        int64_t di = (int64_t)d;
        if ((double)di != d) return false;
        p = di;
    }
    if (!tr_network_is_valid_port(p)) return false;
    if (!tr_settings_is_valid_direct_port((int)p, host_port, net)) return false;
    if (port_out) *port_out = (uint16_t)p;
    return true;
}

static tr_jv_t *read_settings_doc(void) {
    char path[PATH_MAX];
    if (!tr_settings_path(path, sizeof(path))) return NULL;
    if (!verify_or_repair_parent_dir(path, false)) return NULL;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid()) {
        close(fd);
        return NULL;
    }
    if ((st.st_mode & 0777) != 0600) {
        (void)fchmod(fd, 0600);
    }
    enum { kMaxBytes = 65536 };
    char *buf = (char *)malloc(kMaxBytes);
    if (!buf) {
        close(fd);
        return NULL;
    }
    size_t n = 0;
    while (n < (size_t)(kMaxBytes - 1)) {
        ssize_t r = read(fd, buf + n, (size_t)(kMaxBytes - 1) - n);
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (r == 0) break;
        n += (size_t)r;
    }
    close(fd);
    if (n == 0) {
        free(buf);
        return NULL;
    }
    buf[n] = '\0';
    tr_jv_t *root = tr_json_parse(buf, n);
    free(buf);
    if (!tr_jv_is_obj(root)) {
        tr_json_free(root);
        return NULL;
    }
    return root;
}

static void parse_network_from_doc(const tr_jv_t *root, tr_network_settings_t *out);

static void parse_direct_from_doc(const tr_jv_t *root, const tr_network_settings_t *net,
                                tr_direct_settings_t *out) {
    memset(out, 0, sizeof(*out));
    out->enabled = false;
    out->has_enabled = false;
    out->port = TR_DIRECT_DEFAULT_PORT;
    /* Two-factor stays on unless a settings file explicitly turns it off, even
       when the file (or its directNetwork section) does not exist yet. */
    out->totp_enabled = true;
    if (!root) return;

    const tr_jv_t *dn = tr_jv_get(root, "directNetwork");
    if (!tr_jv_is_obj(dn)) return;
    const tr_jv_t *en = tr_jv_get(dn, "enabled");
    if (en && en->type == TR_JV_BOOL) {
        out->enabled = en->u.b;
        out->has_enabled = true;
    }
    uint16_t p = TR_DIRECT_DEFAULT_PORT;
    if (tr_settings_parse_direct_port_jv(tr_jv_get(dn, "port"), 0, net, &p)) {
        out->port = p;
    }
    const char *tok = tr_jv_str(tr_jv_get(dn, "token"), NULL);
    if (tok && tok[0]) {
        snprintf(out->token, sizeof(out->token), "%s", tok);
    }
    out->token_pinned = tr_jv_bool(tr_jv_get(dn, "tokenPinned"), false);
    /* Missing key means an older settings file: 2FA stays on, like every other host. */
    out->totp_enabled = tr_jv_bool(tr_jv_get(dn, "totpEnabled"), true);
}

static bool parse_share_tab_from_doc(const tr_jv_t *root) {
    if (!root) return false;
    const char *tab = tr_jv_str(tr_jv_get(root, "shareTab"), NULL);
    return (tab && strcmp(tab, "direct") == 0);
}

static void parse_network_from_doc(const tr_jv_t *root, tr_network_settings_t *out) {
    tr_network_settings_default(out);
    if (!root) return;

    const tr_jv_t *net = tr_jv_get(root, "network");
    if (!tr_jv_is_obj(net)) return;

    int64_t hp = tr_jv_i64(tr_jv_get(net, "httpsPort"), 0);
    if (hp > 0 && tr_network_is_valid_port(hp)) out->https_port = (uint16_t)hp;
    int64_t lp = tr_jv_i64(tr_jv_get(net, "localPort"), 0);
    if (lp > 0 && tr_network_is_valid_port(lp)) out->local_port = (uint16_t)lp;

    const char *cs = tr_jv_str(tr_jv_get(net, "controlServer"), NULL);
    if (cs && cs[0]) {
        char normalized[TR_NET_MAX_URL_LEN];
        if (tr_network_normalize_control_server(cs, normalized, sizeof(normalized))) {
            snprintf(out->control_server, sizeof(out->control_server), "%s", normalized);
        }
    }
    const char *cli = tr_jv_str(tr_jv_get(net, "tailscaleCLI"), NULL);
    if (cli && cli[0]) {
        char normalized[TR_NET_MAX_CLI_LEN];
        if (tr_network_normalize_cli_path(cli, normalized, sizeof(normalized))) {
            snprintf(out->tailscale_cli, sizeof(out->tailscale_cli), "%s", normalized);
        }
    }
}

static void apply_network_env_overrides(tr_network_settings_t *out) {
    if (!out) return;
    const char *raw = getenv("TAILREMOTE_HTTPS_PORT");
    if (raw && raw[0]) {
        char *end = NULL;
        long v = strtol(raw, &end, 10);
        if (end && *end == '\0' && tr_network_is_valid_port((int)v)) out->https_port = (uint16_t)v;
    }
    raw = getenv("TAILREMOTE_LOCAL_PORT");
    if (raw && raw[0]) {
        char *end = NULL;
        long v = strtol(raw, &end, 10);
        if (end && *end == '\0' && tr_network_is_valid_port((int)v)) out->local_port = (uint16_t)v;
    }
    raw = getenv("TAILREMOTE_CONTROL_SERVER");
    if (raw && raw[0]) {
        char normalized[TR_NET_MAX_URL_LEN];
        if (tr_network_normalize_control_server(raw, normalized, sizeof(normalized))) {
            snprintf(out->control_server, sizeof(out->control_server), "%s", normalized);
        }
    }
    raw = getenv("TAILREMOTE_TAILSCALE_CLI");
    if (raw && raw[0]) {
        char normalized[TR_NET_MAX_CLI_LEN];
        if (tr_network_normalize_cli_path(raw, normalized, sizeof(normalized))) {
            snprintf(out->tailscale_cli, sizeof(out->tailscale_cli), "%s", normalized);
        }
    }
}

/* Rewrite the settings document while keeping every section this build does not
   understand, so newer keys written by another platform are never lost. */
static bool write_settings_state_locked(const char *path,
                                        const tr_direct_settings_t *dn,
                                        bool write_direct,
                                        bool share_tab_direct,
                                        const tr_network_settings_t *net,
                                        const tr_jv_t *root) {
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);

    /* Preserve sections this build does not own, so settings written by other
       platforms (or a direct section we are not rewriting here) survive. */
    if (tr_jv_is_obj(root)) {
        for (size_t i = 0; i < root->u.obj.count; ++i) {
            const char *key = root->u.obj.pairs[i].key;
            if (!key) continue;
            if (strcmp(key, "network") == 0 || strcmp(key, "shareTab") == 0) continue;
            if (strcmp(key, "directNetwork") == 0 && write_direct) continue;
            tr_jb_kv_value(&jb, key, root->u.obj.pairs[i].val);
        }
    }

    if (write_direct) {
        tr_jb_kv_obj_begin(&jb, "directNetwork");
        tr_jb_kv_bool(&jb, "enabled", dn->enabled);
        tr_jb_kv_uint(&jb, "port", dn->port ? dn->port : TR_DIRECT_DEFAULT_PORT);
        tr_jb_kv_str(&jb, "token", dn->token);
        tr_jb_kv_bool(&jb, "tokenPinned", dn->token_pinned);
        tr_jb_kv_bool(&jb, "totpEnabled", dn->totp_enabled);
        tr_jb_obj_end(&jb);
    }

    if (net) {
        tr_jb_kv_obj_begin(&jb, "network");
        tr_jb_kv_uint(&jb, "httpsPort", net->https_port ? net->https_port : TR_NET_DEFAULT_HTTPS_PORT);
        tr_jb_kv_uint(&jb, "localPort", net->local_port ? net->local_port : TR_NET_DEFAULT_LOCAL_PORT);
        tr_jb_kv_str(&jb, "controlServer", net->control_server);
        tr_jb_kv_str(&jb, "tailscaleCLI", net->tailscale_cli);
        tr_jb_obj_end(&jb);
    }

    tr_jb_kv_str(&jb, "shareTab", share_tab_direct ? "direct" : "tailscale");
    tr_jb_obj_end(&jb);

    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    if (!json) return false;
    bool ok = tr_settings_write_atomic_0600(path, json, len);
    free(json);
    return ok;
}

static bool fill_csprng_bytes(uint8_t *buf, size_t len) {
    size_t got = 0;
#ifdef __linux__
    while (got < len) {
        ssize_t r = getrandom(buf + got, len - got, 0);
        if (r > 0) {
            got += (size_t)r;
            continue;
        }
        if (r < 0 && errno == EINTR) continue;
        if (r < 0 && errno == ENOSYS) break;
        return false;
    }
    if (got == len) return true;
#endif
    int ufd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (ufd < 0) return false;
    while (got < len) {
        ssize_t r = read(ufd, buf + got, len - got);
        if (r > 0) {
            got += (size_t)r;
            continue;
        }
        if (r < 0 && errno == EINTR) continue;
        close(ufd);
        return false;
    }
    close(ufd);
    return true;
}


static void write_jv_to_jb(tr_jb_t *jb, const tr_jv_t *v) {
    if (!v) {
        tr_jb_null(jb);
        return;
    }
    switch (v->type) {
    case TR_JV_NULL:
        tr_jb_null(jb);
        break;
    case TR_JV_BOOL:
        tr_jb_bool(jb, v->u.b);
        break;
    case TR_JV_NUMBER:
        if (v->u.num.is_int) tr_jb_int(jb, v->u.num.i);
        else tr_jb_double(jb, v->u.num.d);
        break;
    case TR_JV_STRING:
        tr_jb_strn(jb, v->u.str.s ? v->u.str.s : "", v->u.str.len);
        break;
    case TR_JV_ARRAY:
        tr_jb_arr_begin(jb);
        for (size_t i = 0; i < v->u.arr.count; ++i) {
            write_jv_to_jb(jb, v->u.arr.items[i]);
        }
        tr_jb_arr_end(jb);
        break;
    case TR_JV_OBJECT:
        tr_jb_obj_begin(jb);
        for (size_t i = 0; i < v->u.obj.count; ++i) {
            if (!v->u.obj.pairs[i].key) continue;
            tr_jb_key(jb, v->u.obj.pairs[i].key);
            write_jv_to_jb(jb, v->u.obj.pairs[i].val);
        }
        tr_jb_obj_end(jb);
        break;
    }
}

static void copy_other_root_keys(tr_jb_t *jb, const tr_jv_t *root,
                                 const char *skip1, const char *skip2) {
    if (!tr_jv_is_obj(root)) return;
    for (size_t i = 0; i < root->u.obj.count; ++i) {
        const char *k = root->u.obj.pairs[i].key;
        if (!k) continue;
        if (skip1 && strcmp(k, skip1) == 0) continue;
        if (skip2 && strcmp(k, skip2) == 0) continue;
        tr_jb_key(jb, k);
        write_jv_to_jb(jb, root->u.obj.pairs[i].val);
    }
}

static bool write_jb_atomic_locked(const char *path, tr_jb_t *jb) {
    size_t len = 0;
    char *json = tr_jb_take(jb, &len);
    if (!json) return false;
    bool ok = tr_settings_write_atomic_0600(path, json, len);
    free(json);
    return ok;
}

void tr_settings_load_direct(tr_direct_settings_t *out) {
    if (!out) return;
    tr_jv_t *root = read_settings_doc();
    tr_network_settings_t net;
    parse_network_from_doc(root, &net);
    parse_direct_from_doc(root, &net, out);
    tr_json_free(root);
}

bool tr_settings_resolve_direct_enabled(const tr_direct_settings_t *cfg, bool tailscale_installed) {
    if (cfg && cfg->has_enabled) {
        return cfg->enabled;
    }
    return !tailscale_installed;
}

bool tr_settings_save_direct(const tr_direct_settings_t *cfg) {
    if (!cfg) return false;
    char path[PATH_MAX];
    if (!tr_settings_path(path, sizeof(path))) return false;
    int lock_fd = tr_settings_lock_acquire(path);
    if (lock_fd < 0) return false;
    tr_jv_t *root = read_settings_doc();
    bool share_tab_direct = parse_share_tab_from_doc(root);
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    copy_other_root_keys(&jb, root, "directNetwork", "shareTab");
    tr_jb_kv_obj_begin(&jb, "directNetwork");
    tr_jb_kv_bool(&jb, "enabled", cfg->enabled);
    tr_jb_kv_uint(&jb, "port", cfg->port ? cfg->port : TR_DIRECT_DEFAULT_PORT);
    tr_jb_kv_str(&jb, "token", cfg->token);
    /* Fork keys: a fixed token and the 2FA switch must survive every settings rewrite. */
    tr_jb_kv_bool(&jb, "tokenPinned", cfg->token_pinned);
    tr_jb_kv_bool(&jb, "totpEnabled", cfg->totp_enabled);
    tr_jb_obj_end(&jb);
    tr_jb_kv_str(&jb, "shareTab", share_tab_direct ? "direct" : "tailscale");
    tr_jb_obj_end(&jb);
    tr_json_free(root);
    bool ok = write_jb_atomic_locked(path, &jb);
    tr_settings_lock_release(lock_fd);
    return ok;
}

/* Fork: the `network` section has its own load/save entry points (see tr_settings.h);
   write_settings_state_locked keeps every other section verbatim. */
void tr_network_settings_load(tr_network_settings_t *out) {
    if (!out) return;
    tr_jv_t *root = read_settings_doc();
    parse_network_from_doc(root, out);
    tr_json_free(root);
    apply_network_env_overrides(out);
}

bool tr_network_settings_save(const tr_network_settings_t *cfg) {
    if (!cfg) return false;
    char path[PATH_MAX];
    if (!tr_settings_path(path, sizeof(path))) return false;
    int lock_fd = tr_settings_lock_acquire(path);
    if (lock_fd < 0) return false;
    tr_jv_t *root = read_settings_doc();
    tr_network_settings_t old_net;
    parse_network_from_doc(root, &old_net);
    tr_direct_settings_t dn;
    parse_direct_from_doc(root, &old_net, &dn);
    bool share_tab_direct = parse_share_tab_from_doc(root);
    bool ok = write_settings_state_locked(path, &dn, dn.has_enabled, share_tab_direct, cfg, root);
    tr_json_free(root);
    tr_settings_lock_release(lock_fd);
    return ok;
}

bool tr_settings_load_share_tab_is_direct(void) {
    tr_jv_t *root = read_settings_doc();
    bool is_direct = parse_share_tab_from_doc(root);
    tr_json_free(root);
    return is_direct;
}

bool tr_settings_local_key_path(char *out, size_t cap) {
    if (!out || cap == 0) return false;
    const char *override = getenv("TAILREMOTE_SETTINGS_PATH");
    if (override && override[0]) {
        const char *slash = strrchr(override, '/');
        if (slash && slash != override) {
            size_t dir_len = (size_t)(slash - override);
            int n = snprintf(out, cap, "%.*s/local.key", (int)dir_len, override);
            return n > 0 && (size_t)n < cap;
        }
        int n = snprintf(out, cap, "local.key");
        return n > 0 && (size_t)n < cap;
    }
    char dir[PATH_MAX];
    if (!tr_settings_config_dir(dir, sizeof(dir))) return false;
    int n = snprintf(out, cap, "%s/local.key", dir);
    return n > 0 && (size_t)n < cap;
}

bool tr_settings_is_valid_local_key(const char *key) {
    if (!key) return false;
    size_t len = strlen(key);
    if (len != TR_LOCAL_KEY_HEX_LEN) return false;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)key[i];
        bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!ok) return false;
    }
    return true;
}

bool tr_settings_write_local_key(const char *key) {
    if (!tr_settings_is_valid_local_key(key)) return false;
    char path[PATH_MAX];
    if (!tr_settings_local_key_path(path, sizeof(path))) return false;
    int lock_fd = tr_settings_lock_acquire(path);
    if (lock_fd < 0) return false;
    char payload[TR_LOCAL_KEY_HEX_LEN + 2];
    int n = snprintf(payload, sizeof(payload), "%s\n", key);
    bool ok = (n == TR_LOCAL_KEY_HEX_LEN + 1) &&
              tr_settings_write_atomic_0600(path, payload, (size_t)n);
    tr_settings_lock_release(lock_fd);
    return ok;
}

bool tr_settings_read_local_key(char *out, size_t cap) {
    if (!out || cap < TR_LOCAL_KEY_HEX_LEN + 1) return false;
    out[0] = '\0';
    char path[PATH_MAX];
    if (!tr_settings_local_key_path(path, sizeof(path))) return false;
    if (!verify_or_repair_parent_dir(path, false)) return false;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid() ||
        (st.st_mode & 0077) != 0 || st.st_size <= 0 || st.st_size > 256) {
        close(fd);
        return false;
    }
    char buf[257];
    size_t n = 0;
    while (n < sizeof(buf) - 1) {
        ssize_t r = read(fd, buf + n, sizeof(buf) - 1 - n);
        if (r < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return false;
        }
        if (r == 0) break;
        n += (size_t)r;
    }
    close(fd);
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' ||
                     buf[n - 1] == ' ' || buf[n - 1] == '\t')) {
        --n;
    }
    buf[n] = '\0';
    if (!tr_settings_is_valid_local_key(buf)) return false;
    memcpy(out, buf, TR_LOCAL_KEY_HEX_LEN + 1);
    return true;
}

static bool local_key_const_time_eq(const char *a, const char *b) {
    if (!a || !b) return false;
    size_t la = strlen(a), lb = strlen(b);
    if (la == 0 || la != lb) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < la; ++i) {
        diff |= (unsigned char)a[i] ^ (unsigned char)b[i];
    }
    return diff == 0;
}

void tr_settings_remove_local_key(const char *expected_key) {
    char path[PATH_MAX];
    if (!tr_settings_local_key_path(path, sizeof(path))) return;
    int lock_fd = tr_settings_lock_acquire(path);
    if (lock_fd < 0) return;
    if (expected_key && expected_key[0]) {
        char current[TR_LOCAL_KEY_HEX_LEN + 1];
        if (!tr_settings_read_local_key(current, sizeof(current)) ||
            !local_key_const_time_eq(current, expected_key)) {
            tr_settings_lock_release(lock_fd);
            return;
        }
    }
    (void)unlink(path);
    tr_settings_lock_release(lock_fd);
}

bool tr_settings_save_share_tab_is_direct(bool is_direct) {
    char path[PATH_MAX];
    if (!tr_settings_path(path, sizeof(path))) return false;
    int lock_fd = tr_settings_lock_acquire(path);
    if (lock_fd < 0) return false;
    tr_jv_t *root = read_settings_doc();
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    copy_other_root_keys(&jb, root, "shareTab", NULL);
    tr_jb_kv_str(&jb, "shareTab", is_direct ? "direct" : "tailscale");
    tr_jb_obj_end(&jb);
    tr_json_free(root);
    bool ok = write_jb_atomic_locked(path, &jb);
    tr_settings_lock_release(lock_fd);
    return ok;
}

bool tr_settings_is_valid_device_id(const char *s) {
    if (!s) return false;
    size_t len = strlen(s);
    if (len < 16 || len >= 64) return false;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
              (c >= 'A' && c <= 'Z') || c == '-')) {
            return false;
        }
    }
    return true;
}

bool tr_settings_load_or_create_device_id(char *out, size_t cap) {
    if (!out || cap < 33) return false;
    out[0] = '\0';
    char path[PATH_MAX];
    if (!tr_settings_path(path, sizeof(path))) return false;

    static pthread_mutex_t g_device_id_mu = PTHREAD_MUTEX_INITIALIZER;
    static char cached[64] = {0};
    static char cached_path[PATH_MAX] = {0};

    pthread_mutex_lock(&g_device_id_mu);
    if (cached[0] && strcmp(cached_path, path) == 0 && access(path, F_OK) == 0) {
        snprintf(out, cap, "%s", cached);
        pthread_mutex_unlock(&g_device_id_mu);
        return true;
    }

    int lock_fd = tr_settings_lock_acquire(path);
    if (lock_fd < 0) {
        pthread_mutex_unlock(&g_device_id_mu);
        return false;
    }

    tr_jv_t *root = read_settings_doc();
    const char *existing = tr_jv_str(tr_jv_get(root, "deviceId"), "");
    if (tr_settings_is_valid_device_id(existing)) {
        snprintf(cached, sizeof(cached), "%s", existing);
        snprintf(cached_path, sizeof(cached_path), "%s", path);
        snprintf(out, cap, "%s", cached);
        tr_json_free(root);
        tr_settings_lock_release(lock_fd);
        pthread_mutex_unlock(&g_device_id_mu);
        return true;
    }

    uint8_t raw[16];
    if (!fill_csprng_bytes(raw, sizeof(raw))) {
        tr_json_free(root);
        tr_settings_lock_release(lock_fd);
        pthread_mutex_unlock(&g_device_id_mu);
        return false;
    }
    static const char hex[] = "0123456789abcdef";
    char local_id[33];
    for (size_t i = 0; i < sizeof(raw); ++i) {
        local_id[i * 2] = hex[(raw[i] >> 4) & 0xF];
        local_id[i * 2 + 1] = hex[raw[i] & 0xF];
    }
    local_id[32] = '\0';

    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    copy_other_root_keys(&jb, root, "deviceId", NULL);
    tr_jb_kv_str(&jb, "deviceId", local_id);
    tr_jb_obj_end(&jb);
    tr_json_free(root);

    bool ok = write_jb_atomic_locked(path, &jb);
    if (ok) {
        snprintf(cached, sizeof(cached), "%s", local_id);
        snprintf(cached_path, sizeof(cached_path), "%s", path);
        snprintf(out, cap, "%s", local_id);
    }
    tr_settings_lock_release(lock_fd);
    pthread_mutex_unlock(&g_device_id_mu);
    return ok;
}
