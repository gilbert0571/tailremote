#pragma once

#include "tr_json.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TR_DIRECT_DEFAULT_PORT 8444
#define TR_LOCAL_KEY_HEADER "X-TailRemote-Local"
#define TR_LOCAL_KEY_BYTES 32
#define TR_LOCAL_KEY_HEX_LEN (TR_LOCAL_KEY_BYTES * 2)

typedef struct {
    bool enabled;
    bool has_enabled;
    uint16_t port;
    char token[65];
    /* When true the access token is fixed: it survives Direct Network on/off
       toggles and is never replaced by an automatic or requested rotation. */
    bool token_pinned;
    /* Two-factor sign-in (RFC 6238 TOTP). When true viewers sign in with the rolling
       6-digit code derived from the access token, and the token itself is refused.
       Defaults to on, matching the macOS and Windows hosts. */
    bool totp_enabled;
} tr_direct_settings_t;

bool tr_settings_config_dir(char *out, size_t cap);
bool tr_settings_path(char *out, size_t cap);
bool tr_settings_local_key_path(char *out, size_t cap);
bool tr_settings_is_valid_local_key(const char *key);
bool tr_settings_write_local_key(const char *key);
bool tr_settings_read_local_key(char *out, size_t cap);
void tr_settings_remove_local_key(const char *expected_key);
int tr_settings_lock_acquire(const char *path);
void tr_settings_lock_release(int lock_fd);
bool tr_settings_write_atomic_0600(const char *path, const char *data, size_t len);

#define TR_DIRECT_SHORT_TOKEN_LEN 6
#define TR_MANUAL_TOKEN_MIN_LEN 6
#define TR_MANUAL_TOKEN_MAX_LEN 32
#define TR_MANUAL_TOKEN_REQUIREMENT \
    "Access token must be 6-32 letters or digits (a 6-character token cannot contain O, I, or L)."

/* Manual (user-chosen) access token policy, mirroring macOS DirectNetworkConfig.
 * normalize drops spaces/tabs/CR/LF/'-'/'_' and uppercases ASCII letters; any other
 * remaining character makes the candidate invalid. */
bool tr_settings_normalize_manual_token(const char *candidate, char *out, size_t cap);
bool tr_settings_is_valid_manual_token(const char *token);
bool tr_settings_normalized_manual_token(const char *candidate, char *out, size_t cap);

typedef struct tr_network_settings tr_network_settings_t;

/* Direct Network port rules. `net` (optional) adds the configured Tailscale Serve
   HTTPS port and the local HTTP port to the reserved set; when NULL the built-in
   defaults (7443 / 17581) are used. */
bool tr_settings_is_valid_direct_port(int port, uint16_t host_port,
                                      const tr_network_settings_t *net);
bool tr_settings_parse_direct_port_jv(const tr_jv_t *v, uint16_t host_port,
                                      const tr_network_settings_t *net, uint16_t *port_out);
/* Human-readable port rule for error messages, e.g.
   "Port must be between 1024 and 65535 (excluding 7443, 7442 and 8444)." */
void tr_settings_direct_port_requirement(uint16_t host_port,
                                         const tr_network_settings_t *net,
                                         char *out, size_t cap);
/* Compact variant for on-screen toasts:
   "Port must be 1024-65535 (not 7442/7443)". */
void tr_settings_direct_port_requirement_short(uint16_t host_port,
                                               const tr_network_settings_t *net,
                                               char *out, size_t cap);

/* ---------------------------------------------------------------------------
 * Network settings (shared JSON section name: "network")
 * ------------------------------------------------------------------------- */

#define TR_NET_DEFAULT_HTTPS_PORT 7443
#define TR_NET_DEFAULT_LOCAL_PORT 7442
#define TR_NET_MIN_PORT           1024
#define TR_NET_MAX_PORT           65535
#define TR_NET_MAX_URL_LEN        256
#define TR_NET_MAX_CLI_LEN        256
#define TR_NET_OFFICIAL_CONTROL_SERVER "https://controlplane.tailscale.com"

struct tr_network_settings {
    uint16_t https_port;                    /* Tailscale Serve HTTPS port viewers use */
    uint16_t local_port;                    /* Loopback HTTP listener behind the tunnel */
    char control_server[TR_NET_MAX_URL_LEN];/* "" = official Tailscale control plane */
    char tailscale_cli[TR_NET_MAX_CLI_LEN]; /* "" = built-in discovery */
};

void tr_network_settings_default(tr_network_settings_t *out);
/* int64 on purpose: JSON/strtol values outside int range must not wrap into 0-65535. */
bool tr_network_is_valid_port(int64_t port);
/* Empty input clears the value (official control plane). Requires an absolute
   http/https URL without user info, query or fragment. Trailing '/' is trimmed. */
bool tr_network_normalize_control_server(const char *in, char *out, size_t cap);
/* Empty input clears the override. Requires an absolute standardized path. */
bool tr_network_normalize_cli_path(const char *in, char *out, size_t cap);
/* Env overrides (TAILREMOTE_HTTPS_PORT / TAILREMOTE_LOCAL_PORT /
   TAILREMOTE_CONTROL_SERVER / TAILREMOTE_TAILSCALE_CLI) are applied in load. */
void tr_network_settings_load(tr_network_settings_t *out);
bool tr_network_settings_save(const tr_network_settings_t *cfg);

void tr_settings_load_direct(tr_direct_settings_t *out);
bool tr_settings_resolve_direct_enabled(const tr_direct_settings_t *cfg, bool tailscale_installed);
bool tr_settings_save_direct(const tr_direct_settings_t *cfg);

bool tr_settings_load_share_tab_is_direct(void);
bool tr_settings_save_share_tab_is_direct(bool is_direct);

bool tr_settings_is_valid_device_id(const char *s);
bool tr_settings_load_or_create_device_id(char *out, size_t cap);

#ifdef __cplusplus
}
#endif
