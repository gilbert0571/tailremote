#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * TailRemote two-factor sign-in: RFC 6238 TOTP (RFC 4648 Base32 secret, HMAC-SHA1,
 * 6 digits, 30 s period). The Direct Network access token is the seed: it is Base32
 * encoded and handed to authenticator apps as an `otpauth://` payload, so the long-lived
 * token itself never travels over the network and is never a usable passcode by itself.
 *
 * Self-contained C11 (no OpenSSL / no platform crypto) so the macOS, Windows and Linux
 * hosts all derive exactly the same codes.
 */

#define TR_TOTP_DIGITS 6
#define TR_TOTP_PERIOD 30
#define TR_TOTP_ALGORITHM "SHA1"
#define TR_TOTP_ISSUER "tailRemote"
/* Accepted window in period steps around the current one (clock skew + rollover tolerance). */
#define TR_TOTP_WINDOW 1
#define TR_TOTP_MAX_TOKEN_LEN 64
/* Base32 characters needed for TR_TOTP_MAX_TOKEN_LEN bytes, plus the NUL. */
#define TR_TOTP_SECRET_MAX (((TR_TOTP_MAX_TOKEN_LEN * 8 + 4) / 5) + 1)
#define TR_TOTP_CODE_LEN (TR_TOTP_DIGITS + 1)
/* `otpauth://totp/<label>?secret=...&issuer=...&algorithm=...&digits=...&period=...` */
#define TR_TOTP_URL_MAX 512

/* RFC 4648 Base32 (upper case, no padding). Returns characters written, or 0 when the
 * input is empty or `cap` is too small for the result plus NUL. */
size_t tr_totp_base32_encode(const uint8_t *bytes, size_t len, char *out, size_t cap);

/* Tolerant Base32 reader: ignores spaces, tabs, hyphens and '=' padding, accepts lower
 * case. Returns bytes written, or 0 when empty, invalid, or `cap` is too small. */
size_t tr_totp_base32_decode(const char *secret, uint8_t *out, size_t cap);

/* Base32 secret derived from an access token. False for an empty token, a token longer
 * than TR_TOTP_MAX_TOKEN_LEN, or a `cap` too small for the secret. */
bool tr_totp_secret_for_token(const char *token, char *out, size_t cap);

/* RFC 6238 code for an already-Base32 secret at an absolute unix time (seconds). */
bool tr_totp_code_at(const char *secret, int64_t unix_seconds, char *out, size_t cap);

/* RFC 6238 code derived from the access token at an absolute unix time (seconds). */
bool tr_totp_code_for_token(const char *token, int64_t unix_seconds, char *out, size_t cap);

/* Digits a viewer typed for 2FA with spaces/hyphens dropped. Writes TR_TOTP_DIGITS digits
 * to `out` (cap >= TR_TOTP_CODE_LEN); false for anything but exactly 6 digits. */
bool tr_totp_normalize_input(const char *candidate, char *out, size_t cap);

/* Constant-time check of a typed passcode against the rolling code for `token`,
 * accepting the current step plus `window` neighbours. */
bool tr_totp_matches(const char *candidate, const char *token, int64_t unix_seconds, int window);

/* Seconds left before the current code rolls over (1..TR_TOTP_PERIOD). */
int tr_totp_seconds_remaining(int64_t unix_seconds);

/* Enrollment payload for authenticator apps:
 * otpauth://totp/<label>?secret=<base32 token>&issuer=tailRemote&algorithm=SHA1&digits=6&period=30
 * `label` is the account name shown by the app (the host name); percent-encoded as needed.
 * False when the token has no secret or the result does not fit in `cap`. */
bool tr_totp_otpauth_url(const char *token, const char *label, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
