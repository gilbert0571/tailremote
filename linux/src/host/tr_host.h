#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t port;              /* HTTP listen port (0 = ephemeral, default 7442) */
    uint16_t https_port;        /* Tailscale serve HTTPS port (default 7443) */
    const char *web_dir;        /* Path to static web/ assets */
    bool headless;              /* Ensure a headless Hyprland output if no display exists */
    bool direct_mode;           /* Listen on 0.0.0.0 with session token auth instead of Tailscale Serve */
    const char *direct_token;   /* Optional pre-set Direct Network token (auto-generated if NULL) */
    bool direct_totp_set;       /* Override the saved Direct Network 2FA switch (CLI `up --totp`) */
    bool direct_totp_enabled;   /* Value used when direct_totp_set is true */
    bool no_serve;              /* Skip running `tailscale serve` automatically */
    bool allow_local_offer;     /* Allow /api/offer from 127.0.0.1 (for local testing) */
} tr_host_config_t;

typedef struct tr_host tr_host_t;

tr_host_t *tr_host_create(const tr_host_config_t *cfg);
int tr_host_start(tr_host_t *host);
void tr_host_stop(tr_host_t *host);
void tr_host_destroy(tr_host_t *host);

uint16_t tr_host_http_port(const tr_host_t *host);
const char *tr_host_url(const tr_host_t *host);
const char *tr_host_direct_token(const tr_host_t *host);
bool tr_host_direct_totp_enabled(const tr_host_t *host);

/* Direct Network token helpers (shared by the host, the CLI, and the panel). */
int tr_host_generate_direct_token(char *out, size_t cap);
void tr_host_format_direct_share_url(const char *ip, uint16_t port, const char *token,
                                     char *out, size_t cap);
/* Same link, but 2FA aware: with two-factor sign-in on, the seed token never travels in a
   URL and the shareable link is the bare origin (viewers type the rolling code). */
void tr_host_format_direct_access_url(const char *ip, uint16_t port, const char *token,
                                      bool totp_enabled, char *out, size_t cap);
/* Payload to encode in the Direct Network QR code: with 2FA on it is the `otpauth://`
   enrollment payload for `label` (the host name), otherwise the tokenized link. */
void tr_host_format_direct_qr_target(const char *ip, uint16_t port, const char *token,
                                     const char *label, bool totp_enabled, char *out, size_t cap);

int tr_host_generate_direct_token(char *out, size_t cap);
bool tr_host_is_short_direct_token(const char *token);
void tr_host_format_direct_share_url(const char *ip, uint16_t port, const char *token,
                                     char *out, size_t cap);

#ifdef __cplusplus
}
#endif
