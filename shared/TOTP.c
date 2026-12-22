#include "TOTP.h"

#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------------------
 * SHA-1 (FIPS 180-4) + HMAC-SHA-1 (RFC 2104), kept local so the shared module
 * needs no crypto backend on any host platform.
 * ------------------------------------------------------------------------ */

typedef struct {
    uint32_t h[5];
    uint64_t len_bits;
    uint8_t buf[64];
    size_t buf_len;
} sha1_ctx;

static uint32_t sha1_rotl(uint32_t value, int bits) {
    return (value << bits) | (value >> (32 - bits));
}

static void sha1_block(sha1_ctx *ctx, const uint8_t *p) {
    uint32_t w[80];
    for (int i = 0; i < 16; ++i) {
        w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
               ((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
    }
    for (int i = 16; i < 80; ++i) {
        w[i] = sha1_rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }

    uint32_t a = ctx->h[0], b = ctx->h[1], c = ctx->h[2], d = ctx->h[3], e = ctx->h[4];
    for (int i = 0; i < 80; ++i) {
        uint32_t f, k;
        if (i < 20) {
            f = (b & c) | ((~b) & d);
            k = 0x5a827999u;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ed9eba1u;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8f1bbcdcu;
        } else {
            f = b ^ c ^ d;
            k = 0xca62c1d6u;
        }
        uint32_t tmp = sha1_rotl(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = sha1_rotl(b, 30);
        b = a;
        a = tmp;
    }

    ctx->h[0] += a;
    ctx->h[1] += b;
    ctx->h[2] += c;
    ctx->h[3] += d;
    ctx->h[4] += e;
}

static void sha1_init(sha1_ctx *ctx) {
    ctx->h[0] = 0x67452301u;
    ctx->h[1] = 0xefcdab89u;
    ctx->h[2] = 0x98badcfeu;
    ctx->h[3] = 0x10325476u;
    ctx->h[4] = 0xc3d2e1f0u;
    ctx->len_bits = 0;
    ctx->buf_len = 0;
}

static void sha1_update(sha1_ctx *ctx, const uint8_t *data, size_t len) {
    ctx->len_bits += (uint64_t)len * 8u;
    while (len > 0) {
        size_t take = 64 - ctx->buf_len;
        if (take > len) take = len;
        memcpy(ctx->buf + ctx->buf_len, data, take);
        ctx->buf_len += take;
        data += take;
        len -= take;
        if (ctx->buf_len == 64) {
            sha1_block(ctx, ctx->buf);
            ctx->buf_len = 0;
        }
    }
}

static void sha1_final(sha1_ctx *ctx, uint8_t out[20]) {
    uint8_t tail[72];
    size_t tail_len = 0;
    uint64_t len_bits = ctx->len_bits;

    tail[tail_len++] = 0x80;
    /* Pad so that the total (message + tail) is 56 mod 64 bytes. */
    size_t pad = (56 - ((ctx->buf_len + tail_len) % 64) + 64) % 64;
    for (size_t i = 0; i < pad; ++i) tail[tail_len++] = 0x00;
    for (int i = 7; i >= 0; --i) tail[tail_len++] = (uint8_t)((len_bits >> (i * 8)) & 0xFF);

    sha1_update(ctx, tail, tail_len);
    for (int i = 0; i < 5; ++i) {
        out[i * 4] = (uint8_t)((ctx->h[i] >> 24) & 0xFF);
        out[i * 4 + 1] = (uint8_t)((ctx->h[i] >> 16) & 0xFF);
        out[i * 4 + 2] = (uint8_t)((ctx->h[i] >> 8) & 0xFF);
        out[i * 4 + 3] = (uint8_t)(ctx->h[i] & 0xFF);
    }
}

static void sha1_hash(const uint8_t *data, size_t len, uint8_t out[20]) {
    sha1_ctx ctx;
    sha1_init(&ctx);
    sha1_update(&ctx, data, len);
    sha1_final(&ctx, out);
}

static void hmac_sha1(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t msg_len,
                      uint8_t out[20]) {
    uint8_t key_block[64];
    if (key_len > 64) {
        uint8_t digest[20];
        sha1_hash(key, key_len, digest);
        memcpy(key_block, digest, sizeof(digest));
        memset(key_block + sizeof(digest), 0, sizeof(key_block) - sizeof(digest));
    } else {
        memcpy(key_block, key, key_len);
        memset(key_block + key_len, 0, sizeof(key_block) - key_len);
    }

    uint8_t inner[64], outer[64];
    for (size_t i = 0; i < 64; ++i) {
        inner[i] = key_block[i] ^ 0x36;
        outer[i] = key_block[i] ^ 0x5c;
    }

    uint8_t inner_digest[20];
    sha1_ctx ctx;
    sha1_init(&ctx);
    sha1_update(&ctx, inner, sizeof(inner));
    sha1_update(&ctx, msg, msg_len);
    sha1_final(&ctx, inner_digest);

    sha1_init(&ctx);
    sha1_update(&ctx, outer, sizeof(outer));
    sha1_update(&ctx, inner_digest, sizeof(inner_digest));
    sha1_final(&ctx, out);
}

/* ---------------------------------------------------------------------------
 * Base32 (RFC 4648)
 * ------------------------------------------------------------------------ */

static const char k_base32_alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

static int base32_value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a';
    if (c >= '2' && c <= '7') return (c - '2') + 26;
    return -1;
}

size_t tr_totp_base32_encode(const uint8_t *bytes, size_t len, char *out, size_t cap) {
    if (!bytes || !out || len == 0) return 0;
    size_t need = (len * 8 + 4) / 5;
    if (cap < need + 1) return 0;

    size_t written = 0;
    uint32_t buffer = 0;
    int bits = 0;
    for (size_t i = 0; i < len; ++i) {
        buffer = (buffer << 8) | (uint32_t)bytes[i];
        bits += 8;
        while (bits >= 5) {
            bits -= 5;
            out[written++] = k_base32_alphabet[(buffer >> bits) & 0x1F];
        }
    }
    if (bits > 0) {
        out[written++] = k_base32_alphabet[(buffer << (5 - bits)) & 0x1F];
    }
    out[written] = '\0';
    return written;
}

size_t tr_totp_base32_decode(const char *secret, uint8_t *out, size_t cap) {
    if (!secret || !out) return 0;

    uint32_t buffer = 0;
    int bits = 0;
    size_t written = 0;
    for (const char *p = secret; *p; ++p) {
        char c = *p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '-' || c == '=') continue;
        int value = base32_value(c);
        if (value < 0) return 0;
        buffer = (buffer << 5) | (uint32_t)value;
        bits += 5;
        if (bits >= 8) {
            if (written >= cap) return 0;
            bits -= 8;
            out[written++] = (uint8_t)((buffer >> bits) & 0xFF);
        }
    }
    return written;
}

bool tr_totp_secret_for_token(const char *token, char *out, size_t cap) {
    if (!token || !out) return false;
    size_t len = strlen(token);
    if (len == 0 || len > TR_TOTP_MAX_TOKEN_LEN) return false;
    return tr_totp_base32_encode((const uint8_t *)token, len, out, cap) > 0;
}

/* ---------------------------------------------------------------------------
 * Codes
 * ------------------------------------------------------------------------ */

static bool hotp_at(const uint8_t *key, size_t key_len, int64_t counter, char *out, size_t cap) {
    if (!key || key_len == 0 || !out || cap < (size_t)TR_TOTP_DIGITS + 1) return false;

    uint8_t msg[8];
    uint64_t value = (uint64_t)counter;
    for (int i = 7; i >= 0; --i) {
        msg[i] = (uint8_t)(value & 0xFF);
        value >>= 8;
    }

    uint8_t digest[20];
    hmac_sha1(key, key_len, msg, sizeof(msg), digest);

    int offset = digest[19] & 0x0F;
    uint32_t truncated = ((uint32_t)(digest[offset] & 0x7F) << 24) |
                         ((uint32_t)digest[offset + 1] << 16) |
                         ((uint32_t)digest[offset + 2] << 8) | (uint32_t)digest[offset + 3];
    uint32_t modulus = 1;
    for (int i = 0; i < TR_TOTP_DIGITS; ++i) modulus *= 10u;

    unsigned code = truncated % modulus;
    for (int i = TR_TOTP_DIGITS - 1; i >= 0; --i) {
        out[i] = (char)('0' + (int)(code % 10u));
        code /= 10u;
    }
    out[TR_TOTP_DIGITS] = '\0';
    return true;
}

bool tr_totp_code_at(const char *secret, int64_t unix_seconds, char *out, size_t cap) {
    if (!secret) return false;
    uint8_t key[TR_TOTP_MAX_TOKEN_LEN];
    size_t key_len = tr_totp_base32_decode(secret, key, sizeof(key));
    if (key_len == 0) return false;
    int64_t counter = unix_seconds / TR_TOTP_PERIOD;
    if (counter < 0) counter = 0;
    return hotp_at(key, key_len, counter, out, cap);
}

bool tr_totp_code_for_token(const char *token, int64_t unix_seconds, char *out, size_t cap) {
    char secret[TR_TOTP_SECRET_MAX];
    if (!tr_totp_secret_for_token(token, secret, sizeof(secret))) return false;
    return tr_totp_code_at(secret, unix_seconds, out, cap);
}

bool tr_totp_normalize_input(const char *candidate, char *out, size_t cap) {
    if (!candidate || !out || cap < (size_t)TR_TOTP_DIGITS + 1) return false;

    char digits[TR_TOTP_CODE_LEN];
    int count = 0;
    for (const char *p = candidate; *p; ++p) {
        char c = *p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '-') continue;
        if (c < '0' || c > '9') return false;
        if (count >= TR_TOTP_DIGITS) return false;
        digits[count++] = c;
    }
    if (count != TR_TOTP_DIGITS) return false;
    memcpy(out, digits, TR_TOTP_CODE_LEN);
    return true;
}

static bool constant_time_equal(const char *a, const char *b, size_t len) {
    unsigned diff = 0;
    for (size_t i = 0; i < len; ++i) diff |= (unsigned)((unsigned char)a[i] ^ (unsigned char)b[i]);
    return diff == 0;
}

bool tr_totp_matches(const char *candidate, const char *token, int64_t unix_seconds, int window) {
    char typed[TR_TOTP_CODE_LEN];
    if (!tr_totp_normalize_input(candidate, typed, sizeof(typed))) return false;

    char secret[TR_TOTP_SECRET_MAX];
    if (!tr_totp_secret_for_token(token, secret, sizeof(secret))) return false;

    uint8_t key[TR_TOTP_MAX_TOKEN_LEN];
    size_t key_len = tr_totp_base32_decode(secret, key, sizeof(key));
    if (key_len == 0) return false;

    if (window < 0) window = 0;
    if (window > 9) window = 9;

    int64_t step = unix_seconds / TR_TOTP_PERIOD;
    if (step < -window) return false;
    char expected[TR_TOTP_CODE_LEN];
    for (int offset = -window; offset <= window; ++offset) {
        int64_t counter = step + offset;
        if (counter < 0) continue;
        if (!hotp_at(key, key_len, counter, expected, sizeof(expected))) return false;
        if (constant_time_equal(typed, expected, (size_t)TR_TOTP_DIGITS)) return true;
    }
    return false;
}

int tr_totp_seconds_remaining(int64_t unix_seconds) {
    int64_t remainder = unix_seconds % TR_TOTP_PERIOD;
    if (remainder < 0) remainder += TR_TOTP_PERIOD;
    return remainder == 0 ? TR_TOTP_PERIOD : (int)(TR_TOTP_PERIOD - remainder);
}

bool tr_totp_otpauth_url(const char *token, const char *label, char *out, size_t cap) {
    if (!out || cap < 64) return false;

    char secret[TR_TOTP_SECRET_MAX];
    if (!tr_totp_secret_for_token(token, secret, sizeof(secret))) return false;

    /* Unreserved characters plus the sub-delims and ':' '@' that authenticator apps accept
     * verbatim in the label; everything else is percent-encoded as UTF-8 bytes. */
    char encoded[256];
    size_t written = 0;
    const char *name = (label && label[0]) ? label : "TailRemote";
    for (const char *p = name; *p; ++p) {
        unsigned char c = (unsigned char)*p;
        bool keep = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                    c == '-' || c == '.' || c == '_' || c == '~' || c == '!' || c == '$' ||
                    c == '&' || c == '\'' || c == '(' || c == ')' || c == '*' || c == '+' ||
                    c == ',' || c == ';' || c == '=' || c == ':' || c == '@';
        if (keep) {
            if (written + 1 >= sizeof(encoded)) return false;
            encoded[written++] = (char)c;
        } else {
            if (written + 3 >= sizeof(encoded)) return false;
            static const char hex[] = "0123456789ABCDEF";
            encoded[written++] = '%';
            encoded[written++] = hex[(c >> 4) & 0x0F];
            encoded[written++] = hex[c & 0x0F];
        }
    }
    if (written == 0) return false;
    encoded[written] = '\0';

    int n = snprintf(out, cap,
                     "otpauth://totp/%s?secret=%s&issuer=%s&algorithm=%s&digits=%d&period=%d",
                     encoded, secret, TR_TOTP_ISSUER, TR_TOTP_ALGORITHM, TR_TOTP_DIGITS,
                     TR_TOTP_PERIOD);
    return n > 0 && (size_t)n < cap;
}
