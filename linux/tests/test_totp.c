#include "TOTP.h"

/* RFC 6238 (HMAC-SHA1) vectors plus the Direct Network rule that turns the access token into a
 * TOTP seed. Must stay byte-for-byte in step with macos/Tests/HostHTTPServerTests/TOTPTests.swift
 * and the Windows host, so a viewer gets the same code from every TailRemote platform. */

#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

static const char *kReferenceSecret = "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ";

static void test_rfc6238_reference_vectors(void) {
    /* The RFC table is 8 digits; these are the same counters truncated modulo 10^6. */
    static const struct { int64_t unix_seconds; const char *code; } kVectors[] = {
        {59, "287082"},
        {1111111109LL, "081804"},
        {1111111111LL, "050471"},
        {1234567890LL, "005924"},
        {2000000000LL, "279037"},
        {20000000000LL, "353130"},
    };
    for (size_t i = 0; i < sizeof(kVectors) / sizeof(kVectors[0]); ++i) {
        char code[TR_TOTP_CODE_LEN];
        assert(tr_totp_code_at(kReferenceSecret, kVectors[i].unix_seconds, code, sizeof(code)));
        assert(strcmp(code, kVectors[i].code) == 0);
    }
}

static void test_base32_round_trip_and_secret_derivation(void) {
    char secret[TR_TOTP_SECRET_MAX];
    assert(tr_totp_base32_encode((const uint8_t *)"12345678901234567890", 20, secret, sizeof(secret)) == 32);
    assert(strcmp(secret, kReferenceSecret) == 0);

    assert(tr_totp_secret_for_token("A3K9M7", secret, sizeof(secret)));
    assert(strcmp(secret, "IEZUWOKNG4") == 0);

    uint8_t bytes[64];
    assert(tr_totp_base32_decode("IEZUWOKNG4", bytes, sizeof(bytes)) == 6);
    assert(memcmp(bytes, "A3K9M7", 6) == 0);
    /* Decoding tolerates lower case, spaces, hyphens and '=' padding. */
    assert(tr_totp_base32_decode(" iezu wokn-g4= ", bytes, sizeof(bytes)) == 6);
    assert(memcmp(bytes, "A3K9M7", 6) == 0);

    assert(!tr_totp_secret_for_token("", secret, sizeof(secret)));
    assert(!tr_totp_secret_for_token(NULL, secret, sizeof(secret)));
    char long_token[TR_TOTP_MAX_TOKEN_LEN + 2];
    memset(long_token, 'A', sizeof(long_token) - 1);
    long_token[sizeof(long_token) - 1] = '\0';
    assert(!tr_totp_secret_for_token(long_token, secret, sizeof(secret)));
    assert(!tr_totp_code_for_token("", 59, secret, sizeof(secret)));

    /* Truncated output is refused rather than silently clipped. */
    assert(tr_totp_base32_encode((const uint8_t *)"A3K9M7", 6, secret, 5) == 0);
}

static void test_qr_payload_matches_the_product_format(void) {
    char url[TR_TOTP_URL_MAX];
    assert(tr_totp_otpauth_url("A3K9M7", "Mac-Studio", url, sizeof(url)));
    assert(strcmp(url,
                  "otpauth://totp/Mac-Studio?secret=IEZUWOKNG4&issuer=tailRemote"
                  "&algorithm=SHA1&digits=6&period=30") == 0);

    assert(tr_totp_otpauth_url("A3K9M7", "My Mac", url, sizeof(url)));
    const char *kPrefix = "otpauth://totp/My%20Mac?secret=IEZUWOKNG4&issuer=tailRemote";
    assert(strncmp(url, kPrefix, strlen(kPrefix)) == 0);

    /* Fallback label keeps the payload valid when the host name is unknown. */
    assert(tr_totp_otpauth_url("A3K9M7", NULL, url, sizeof(url)));
    const char *kFallback = "otpauth://totp/TailRemote?secret=IEZUWOKNG4";
    assert(strncmp(url, kFallback, strlen(kFallback)) == 0);

    assert(!tr_totp_otpauth_url("", "Studio", url, sizeof(url)));
    /* A buffer that cannot hold the payload must not produce half a URL. */
    char small[64];
    assert(!tr_totp_otpauth_url("A3K9M7", "Studio", small, sizeof(small)));
}

static void test_matches_accepts_neighbouring_steps(void) {
    const char *token = "A3K9M7";
    const int64_t now = 1700000001LL;
    char code[TR_TOTP_CODE_LEN];
    assert(tr_totp_code_for_token(token, now, code, sizeof(code)));

    assert(tr_totp_matches(code, token, now, TR_TOTP_WINDOW));
    assert(tr_totp_matches(code, token, now + 29, TR_TOTP_WINDOW));
    char spaced[TR_TOTP_CODE_LEN + 4];
    snprintf(spaced, sizeof(spaced), " %s ", code);
    assert(tr_totp_matches(spaced, token, now, TR_TOTP_WINDOW));
    char dashed[TR_TOTP_CODE_LEN + 2];
    snprintf(dashed, sizeof(dashed), "%c%c-%c%c%c%c", code[0], code[1], code[2], code[3], code[4], code[5]);
    assert(tr_totp_matches(dashed, token, now, TR_TOTP_WINDOW));

    /* Two steps away is outside the tolerance; the seed itself must never be a passcode. */
    assert(!tr_totp_matches(code, token, now + 60, TR_TOTP_WINDOW));
    assert(!tr_totp_matches(token, token, now, TR_TOTP_WINDOW));
    assert(!tr_totp_matches("000000", token, now, TR_TOTP_WINDOW));
    assert(!tr_totp_matches("12345", token, now, TR_TOTP_WINDOW));
    assert(!tr_totp_matches("1234567", token, now, TR_TOTP_WINDOW));
    assert(!tr_totp_matches("abcdef", token, now, TR_TOTP_WINDOW));
    assert(!tr_totp_matches("", token, now, TR_TOTP_WINDOW));
    assert(!tr_totp_matches(NULL, token, now, TR_TOTP_WINDOW));

    /* Zero window means the current step only. */
    char previous[TR_TOTP_CODE_LEN];
    assert(tr_totp_code_for_token(token, now - 30, previous, sizeof(previous)));
    assert(tr_totp_matches(previous, token, now, 1));
    assert(!tr_totp_matches(previous, token, now, 0));
}

static void test_normalize_and_countdown(void) {
    char digits[TR_TOTP_CODE_LEN];
    assert(tr_totp_normalize_input("28 70-82", digits, sizeof(digits)));
    assert(strcmp(digits, "287082") == 0);
    assert(!tr_totp_normalize_input("28708", digits, sizeof(digits)));
    assert(!tr_totp_normalize_input("2870821", digits, sizeof(digits)));
    assert(!tr_totp_normalize_input("28a082", digits, sizeof(digits)));
    assert(!tr_totp_normalize_input("", digits, sizeof(digits)));

    assert(tr_totp_seconds_remaining(59) == 1);
    assert(tr_totp_seconds_remaining(60) == 30);
    assert(tr_totp_seconds_remaining(61) == 29);
}

int main(void) {
    test_rfc6238_reference_vectors();
    test_base32_round_trip_and_secret_derivation();
    test_qr_payload_matches_the_product_format();
    test_matches_accepts_neighbouring_steps();
    test_normalize_and_countdown();
    printf("test_totp: ok\n");
    return 0;
}
