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
    uint16_t port;
    char token[65];
    /* When true the access token is fixed: it survives Direct Network on/off
       toggles and is never replaced by an automatic or requested rotation. */
    bool token_pinned;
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

bool tr_settings_is_valid_direct_port(int port, uint16_t host_port);
bool tr_settings_parse_direct_port_jv(const tr_jv_t *v, uint16_t host_port, uint16_t *port_out);

void tr_settings_load_direct(tr_direct_settings_t *out);
bool tr_settings_save_direct(const tr_direct_settings_t *cfg);

bool tr_settings_load_share_tab_is_direct(void);
bool tr_settings_save_share_tab_is_direct(bool is_direct);

#ifdef __cplusplus
}
#endif
