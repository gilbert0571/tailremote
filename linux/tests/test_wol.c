#include "wol/tr_wol.h"
#include "tr_settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            exit(1);                                                              \
        }                                                                         \
    } while (0)

static void test_mac_parsing(void) {
    uint8_t raw[6];
    char norm[18];

    CHECK(tr_wol_parse_mac("aa:bb:cc:dd:ee:ff", raw));
    CHECK(raw[0] == 0xAA && raw[1] == 0xBB && raw[2] == 0xCC &&
          raw[3] == 0xDD && raw[4] == 0xEE && raw[5] == 0xFF);

    CHECK(tr_wol_normalize_mac("0a:1b:2c:3d:4e:5f", norm));
    CHECK(strcmp(norm, "0A:1B:2C:3D:4E:5F") == 0);

    CHECK(!tr_wol_parse_mac("", raw));
    CHECK(!tr_wol_parse_mac("AA-BB-CC-DD-EE-FF", raw));
    CHECK(!tr_wol_parse_mac("AA:BB:CC:DD:EE", raw));
    CHECK(!tr_wol_parse_mac("AA:BB:CC:DD:EE:FF:00", raw));
    CHECK(!tr_wol_parse_mac("GG:BB:CC:DD:EE:FF", raw));
    CHECK(!tr_wol_parse_mac("00:00:00:00:00:00", raw));
    CHECK(!tr_wol_parse_mac("FF:FF:FF:FF:FF:FF", raw));
    CHECK(!tr_wol_parse_mac("ff:ff:ff:ff:ff:ff", raw));
}

static void test_magic_packet(void) {
    uint8_t pkt[TR_WOL_MAGIC_PACKET_LEN];
    const uint8_t expected_mac[6] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC};

    CHECK(sizeof(pkt) == 102);
    CHECK(tr_wol_build_magic_packet("12:34:56:78:9a:bc", pkt));

    for (int i = 0; i < 6; ++i) {
        CHECK(pkt[i] == 0xFF);
    }
    for (int rep = 0; rep < 16; ++rep) {
        CHECK(memcmp(pkt + 6 + rep * 6, expected_mac, 6) == 0);
    }

    CHECK(!tr_wol_build_magic_packet("00:00:00:00:00:00", pkt));
    CHECK(!tr_wol_build_magic_packet("invalid", pkt));
}

static void test_subnet_and_broadcast(void) {
    uint32_t ip = 0, mask = 0, net = 0, bcast = 0;
    int prefix = 0;
    char cidr[20];
    char bcast_str[16];

    CHECK(tr_wol_parse_ipv4("192.168.3.11", &ip));
    CHECK(tr_wol_parse_ipv4("255.255.255.0", &mask));
    CHECK(tr_wol_compute_subnet(ip, mask, &net, &bcast, &prefix, cidr));
    CHECK(prefix == 24);
    CHECK(strcmp(cidr, "192.168.3.0/24") == 0);
    tr_wol_format_ipv4(bcast, bcast_str);
    CHECK(strcmp(bcast_str, "192.168.3.255") == 0);

    CHECK(tr_wol_parse_ipv4("10.20.5.77", &ip));
    CHECK(tr_wol_parse_ipv4("255.255.252.0", &mask));
    CHECK(tr_wol_compute_subnet(ip, mask, &net, &bcast, &prefix, cidr));
    CHECK(prefix == 22);
    CHECK(strcmp(cidr, "10.20.4.0/22") == 0);
    tr_wol_format_ipv4(bcast, bcast_str);
    CHECK(strcmp(bcast_str, "10.20.7.255") == 0);

    CHECK(!tr_wol_compute_subnet(ip, 0x00000000u, NULL, NULL, NULL, NULL));
    CHECK(!tr_wol_compute_subnet(ip, 0xFFFFFFFEu, NULL, NULL, NULL, NULL));
    CHECK(!tr_wol_compute_subnet(ip, 0xFFFFFFFFu, NULL, NULL, NULL, NULL));
    CHECK(!tr_wol_compute_subnet(ip, 0xFF00FF00u, NULL, NULL, NULL, NULL));

    CHECK(!tr_wol_parse_ipv4("01.2.3.4", &ip));
    CHECK(!tr_wol_is_valid_broadcast_ipv4("0.0.0.0"));
    CHECK(!tr_wol_is_valid_broadcast_ipv4("127.0.0.1"));
    CHECK(!tr_wol_is_valid_broadcast_ipv4("127.255.255.255"));
    CHECK(tr_wol_is_valid_broadcast_ipv4("255.255.255.255"));
    CHECK(tr_wol_is_valid_broadcast_ipv4("192.168.3.255"));

    tr_lan_iface_t lan = {
        .name = "wlp1s0",
        .mac = "AA:BB:CC:DD:EE:FF",
        .ip = "192.168.3.11",
        .broadcast = "192.168.3.255",
        .subnet = "192.168.3.0/24",
    };
    CHECK(tr_wol_is_allowed_local_broadcast("255.255.255.255", &lan, 1));
    CHECK(tr_wol_is_allowed_local_broadcast("192.168.3.255", &lan, 1));
    CHECK(!tr_wol_is_allowed_local_broadcast("192.168.4.255", &lan, 1));
    CHECK(!tr_wol_is_allowed_local_broadcast("127.0.0.1", &lan, 1));
}

static void test_request_validation(void) {
    tr_lan_iface_t lan = {
        .name = "wlp1s0",
        .mac = "AA:BB:CC:DD:EE:FF",
        .ip = "192.168.3.11",
        .broadcast = "192.168.3.255",
        .subnet = "192.168.3.0/24",
    };

    char mac[18], bcast[16], err[128];
    int status = 0;

    const char *valid_body = "{\"mac\":\"aa:bb:cc:dd:ee:01\",\"broadcast\":\"192.168.3.255\"}";
    CHECK(tr_wol_validate_request(true, false, valid_body, strlen(valid_body),
                                  &lan, 1, mac, bcast, err, sizeof(err), &status) == -1);
    CHECK(status == 403);

    CHECK(tr_wol_validate_request(false, false, valid_body, strlen(valid_body),
                                  &lan, 1, mac, bcast, err, sizeof(err), &status) == 0);
    CHECK(strcmp(mac, "AA:BB:CC:DD:EE:01") == 0);
    CHECK(strcmp(bcast, "192.168.3.255") == 0);

    const char *bad_json = "not-json";
    CHECK(tr_wol_validate_request(false, false, bad_json, strlen(bad_json),
                                  &lan, 1, mac, bcast, err, sizeof(err), &status) == -1);
    CHECK(status == 400);

    const char *bad_mac = "{\"mac\":\"00:00:00:00:00:00\"}";
    CHECK(tr_wol_validate_request(false, false, bad_mac, strlen(bad_mac),
                                  &lan, 1, mac, bcast, err, sizeof(err), &status) == -1);
    CHECK(status == 400);

    const char *bad_bcast = "{\"mac\":\"aa:bb:cc:dd:ee:01\",\"broadcast\":\"10.0.0.255\"}";
    CHECK(tr_wol_validate_request(false, false, bad_bcast, strlen(bad_bcast),
                                  &lan, 1, mac, bcast, err, sizeof(err), &status) == -1);
    CHECK(status == 400);
}

typedef struct {
    int local_calls;
    int relay_calls;
    bool fail_relay;
    char last_mac[18];
    char last_bcast[16];
    char last_relay_dns[256];
} mock_wake_ctx_t;

static int mock_local_send(const char *mac, const char *broadcast,
                           const tr_lan_iface_t *local_lans, size_t local_lan_count,
                           char *err_buf, size_t err_cap, int *http_status_out,
                           void *ctx) {
    (void)local_lans; (void)local_lan_count; (void)err_buf; (void)err_cap; (void)http_status_out;
    mock_wake_ctx_t *m = (mock_wake_ctx_t *)ctx;
    m->local_calls++;
    snprintf(m->last_mac, sizeof(m->last_mac), "%s", mac ? mac : "");
    snprintf(m->last_bcast, sizeof(m->last_bcast), "%s", broadcast ? broadcast : "");
    return 0;
}

static int mock_relay_send(const char *peer_dns, const char *mac, const char *broadcast,
                           char *via_out, size_t via_cap,
                           char *err_buf, size_t err_cap,
                           void *ctx) {
    mock_wake_ctx_t *m = (mock_wake_ctx_t *)ctx;
    m->relay_calls++;
    snprintf(m->last_relay_dns, sizeof(m->last_relay_dns), "%s", peer_dns ? peer_dns : "");
    snprintf(m->last_mac, sizeof(m->last_mac), "%s", mac ? mac : "");
    snprintf(m->last_bcast, sizeof(m->last_bcast), "%s", broadcast ? broadcast : "");
    if (m->fail_relay) {
        snprintf(err_buf, err_cap, "Relay host returned HTTP 502.");
        return -1;
    }
    snprintf(via_out, via_cap, "relay-box");
    return 0;
}

static void test_cidr_and_relay_and_cache(void) {
    uint32_t net = 0, mask = 0;
    int pref = 0;
    CHECK(tr_wol_parse_cidr("192.168.3.0/24", &net, &mask, &pref));
    CHECK(pref == 24);
    CHECK(!tr_wol_parse_cidr("192.168.3.0/32", &net, &mask, &pref));
    CHECK(!tr_wol_parse_cidr("192.168.3.0/0", &net, &mask, &pref));
    CHECK(tr_wol_ip_in_subnet("192.168.3.42", "192.168.3.0/24"));
    CHECK(!tr_wol_ip_in_subnet("192.168.4.42", "192.168.3.0/24"));
    CHECK(tr_wol_subnets_match("192.168.3.11/24", "192.168.3.0/24"));
    CHECK(!tr_wol_subnets_match("192.168.3.0/24", "192.168.3.0/25"));

    tr_lan_iface_t local_lan = {
        .name = "eth0",
        .mac = "AA:BB:CC:DD:EE:01",
        .ip = "10.0.1.10",
        .broadcast = "10.0.1.255",
        .subnet = "10.0.1.0/24",
    };
    tr_lan_iface_t remote_target = {
        .name = "en0",
        .mac = "11:22:33:44:55:66",
        .ip = "192.168.50.20",
        .broadcast = "192.168.50.255",
        .subnet = "192.168.50.0/24",
    };
    CHECK(!tr_wol_matches_subnet(&local_lan, 1, remote_target.subnet, remote_target.ip));
    CHECK(tr_wol_matches_subnet(&local_lan, 1, "10.0.1.0/24", "10.0.1.99"));

    /* Unequal overlapping prefixes: local /25 vs cached /24 */
    tr_lan_iface_t narrow_lan = {
        .name = "eth0",
        .mac = "AA:BB:CC:DD:EE:09",
        .ip = "192.168.1.10",
        .broadcast = "192.168.1.127",
        .subnet = "192.168.1.0/25",
    };
    CHECK(!tr_wol_matches_subnet(&narrow_lan, 1, "192.168.1.0/24", "192.168.1.200"));
    CHECK(tr_wol_matches_subnet(&narrow_lan, 1, "192.168.1.0/24", "192.168.1.50"));
    CHECK(!tr_wol_matches_subnet(&narrow_lan, 1, "192.168.1.0/24", NULL));
    CHECK(tr_wol_matches_subnet(&narrow_lan, 1, "192.168.1.0/25", NULL));

    /* Local match -> direct local send */
    tr_lan_iface_t local_target = {
        .mac = "AA:BB:CC:DD:EE:02",
        .ip = "10.0.1.55",
        .broadcast = "10.0.1.255",
        .subnet = "10.0.1.0/24",
    };
    mock_wake_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    tr_wol_wake_result_t res;
    tr_wol_wake_interfaces(&local_target, 1, NULL, NULL, 0, "local-box",
                           &local_lan, 1, mock_local_send, mock_relay_send, &ctx, &res);
    CHECK(res.ok && !res.relayed && res.http_status == 200);
    CHECK(strcmp(res.mac, "AA:BB:CC:DD:EE:02") == 0);
    CHECK(strcmp(res.via, "local-box") == 0);
    CHECK(ctx.local_calls == 1 && ctx.relay_calls == 0);

    /* Unequal overlapping prefixes: sender /25 uses its own broadcast (.127), not target's cached .255 */
    tr_lan_iface_t wider_target = {
        .mac = "AA:BB:CC:DD:EE:09",
        .ip = "192.168.1.50",
        .broadcast = "192.168.1.255",
        .subnet = "192.168.1.0/24",
    };
    memset(&ctx, 0, sizeof(ctx));
    tr_wol_wake_interfaces(&wider_target, 1, NULL, NULL, 0, "narrow-box",
                           &narrow_lan, 1, mock_local_send, mock_relay_send, &ctx, &res);
    CHECK(res.ok && !res.relayed && res.http_status == 200);
    CHECK(strcmp(ctx.last_bcast, "192.168.1.127") == 0);
    CHECK(tr_wol_is_allowed_local_broadcast(ctx.last_bcast, &narrow_lan, 1));
    CHECK(!tr_wol_is_allowed_local_broadcast(wider_target.broadcast, &narrow_lan, 1));

    /* Remote target with no matching online peer -> 409 */
    memset(&ctx, 0, sizeof(ctx));
    tr_wol_wake_interfaces(&remote_target, 1, NULL, NULL, 0, "local-box",
                           &local_lan, 1, mock_local_send, mock_relay_send, &ctx, &res);
    CHECK(!res.ok && res.http_status == 409);

    /* Remote target with online peer on same subnet -> relayed */
    tr_wol_online_peer_t relay_peer;
    memset(&relay_peer, 0, sizeof(relay_peer));
    snprintf(relay_peer.id, sizeof(relay_peer.id), "node-relay");
    snprintf(relay_peer.name, sizeof(relay_peer.name), "relay-box");
    snprintf(relay_peer.dns, sizeof(relay_peer.dns), "relay-box.tail.ts.net");
    relay_peer.available = true;
    relay_peer.lan_count = 1;
    tr_lan_iface_t relay_lan = {0};
    relay_peer.lans = &relay_lan;
    snprintf(relay_peer.lans[0].mac, sizeof(relay_peer.lans[0].mac), "22:33:44:55:66:77");
    snprintf(relay_peer.lans[0].ip, sizeof(relay_peer.lans[0].ip), "192.168.50.10");
    snprintf(relay_peer.lans[0].broadcast, sizeof(relay_peer.lans[0].broadcast), "192.168.50.255");
    snprintf(relay_peer.lans[0].subnet, sizeof(relay_peer.lans[0].subnet), "192.168.50.0/24");

    memset(&ctx, 0, sizeof(ctx));
    tr_wol_wake_interfaces(&remote_target, 1, NULL, &relay_peer, 1, "local-box",
                           &local_lan, 1, mock_local_send, mock_relay_send, &ctx, &res);
    CHECK(res.ok && res.relayed && res.http_status == 200);
    CHECK(strcmp(res.via, "relay-box") == 0);
    CHECK(strcmp(ctx.last_relay_dns, "relay-box.tail.ts.net") == 0);
    CHECK(ctx.local_calls == 0 && ctx.relay_calls == 1);

    /* Relay error -> 502 */
    memset(&ctx, 0, sizeof(ctx));
    ctx.fail_relay = true;
    tr_wol_wake_interfaces(&remote_target, 1, NULL, &relay_peer, 1, "local-box",
                           &local_lan, 1, mock_local_send, mock_relay_send, &ctx, &res);
    CHECK(!res.ok && res.http_status == 502);

    /* Expired deadline stops cleanly without invoking relay */
    memset(&ctx, 0, sizeof(ctx));
    tr_wol_wake_interfaces_deadline(&remote_target, 1, NULL, &relay_peer, 1, "local-box",
                                    &local_lan, 1, mock_local_send, mock_relay_send, &ctx,
                                    1, &res);
    CHECK(!res.ok && res.http_status == 502 && ctx.relay_calls == 0);

    /* Multiple eligible target adapters: both local and relay paths wake every eligible MAC */
    tr_lan_iface_t dual_local[2] = {
        { .mac = "AA:BB:CC:DD:EE:11", .ip = "10.0.1.55", .broadcast = "10.0.1.255", .subnet = "10.0.1.0/24" },
        { .mac = "AA:BB:CC:DD:EE:12", .ip = "10.0.1.56", .broadcast = "10.0.1.255", .subnet = "10.0.1.0/24" },
    };
    memset(&ctx, 0, sizeof(ctx));
    tr_wol_wake_interfaces(dual_local, 2, NULL, NULL, 0, "local-box",
                           &local_lan, 1, mock_local_send, mock_relay_send, &ctx, &res);
    CHECK(res.ok && !res.relayed && res.http_status == 200 && ctx.local_calls == 2);

    tr_lan_iface_t dual_remote[2] = {
        { .mac = "11:22:33:44:55:61", .ip = "192.168.50.20", .broadcast = "192.168.50.255", .subnet = "192.168.50.0/24" },
        { .mac = "11:22:33:44:55:62", .ip = "192.168.50.21", .broadcast = "192.168.50.255", .subnet = "192.168.50.0/24" },
    };
    memset(&ctx, 0, sizeof(ctx));
    tr_wol_wake_interfaces(dual_remote, 2, NULL, &relay_peer, 1, "local-box",
                           &local_lan, 1, mock_local_send, mock_relay_send, &ctx, &res);
    CHECK(res.ok && res.relayed && res.http_status == 200 && ctx.relay_calls == 2);

    /* Mixed local + remote adapters wake both local and relayed MACs */
    tr_lan_iface_t mixed_targets[2] = { local_target, remote_target };
    memset(&ctx, 0, sizeof(ctx));
    tr_wol_wake_interfaces(mixed_targets, 2, NULL, &relay_peer, 1, "local-box",
                           &local_lan, 1, mock_local_send, mock_relay_send, &ctx, &res);
    CHECK(res.ok && res.http_status == 200 && ctx.local_calls == 1 && ctx.relay_calls == 1);

    /* Persistent WoL cache + query resolution + 0600 permissions */
    char cache_dir[128];
    snprintf(cache_dir, sizeof(cache_dir), "/tmp/tr_test_wol_cache_%ld", (long)getpid());
    char cache_tmp[160];
    snprintf(cache_tmp, sizeof(cache_tmp), "%s/cache.json", cache_dir);
    setenv("TAILREMOTE_WOL_CACHE_PATH", cache_tmp, 1);

    tr_wol_cached_peer_t item;
    memset(&item, 0, sizeof(item));
    snprintf(item.id, sizeof(item.id), "n12345");
    snprintf(item.name, sizeof(item.name), "Studio-PC");
    snprintf(item.dns, sizeof(item.dns), "studio-pc.tail9a.ts.net");
    snprintf(item.device_type, sizeof(item.device_type), "desktop");
    item.lan_count = 1;
    item.lans = &remote_target;
    item.updated_at = 1700000000;
    CHECK(tr_wol_cache_save(&item, 1));

    struct stat sb;
    CHECK(stat(cache_tmp, &sb) == 0);
    CHECK((sb.st_mode & 0777) == 0600);

    tr_wol_cached_peer_t loaded[4];
    CHECK(tr_wol_cache_load(loaded, 4) == 1);
    CHECK(strcmp(loaded[0].id, "n12345") == 0);
    CHECK(strcmp(loaded[0].lans[0].subnet, "192.168.50.0/24") == 0);

    tr_wol_cached_peer_t found;
    CHECK(tr_wol_cache_find_query(loaded, 1, "studio-pc", &found));
    CHECK(tr_wol_cache_find_query(loaded, 1, "n12345", &found));
    CHECK(tr_wol_cache_find_query(loaded, 1, "11:22:33:44:55:66", &found));
    CHECK(!tr_wol_cache_find_query(loaded, 1, "nonexistent", &found));

    tr_lan_iface_t resolved[4];
    CHECK(tr_wol_resolve_interfaces("studio-pc", &found, resolved, 4) == 1);
    CHECK(strcmp(resolved[0].mac, "11:22:33:44:55:66") == 0);

    /* Locked merge-and-save preserves existing on-disk entries while adding new ones */
    tr_wol_cached_peer_t item2;
    memset(&item2, 0, sizeof(item2));
    snprintf(item2.id, sizeof(item2.id), "n67890");
    snprintf(item2.name, sizeof(item2.name), "Office-Box");
    snprintf(item2.dns, sizeof(item2.dns), "office-box.tail9a.ts.net");
    snprintf(item2.device_type, sizeof(item2.device_type), "desktop");
    item2.lan_count = 1;
    item2.lans = &local_target;
    item2.updated_at = 1700000100;
    CHECK(tr_wol_cache_merge_and_save(&item2, 1));
    tr_wol_cache_free(loaded, 1);
    CHECK(tr_wol_cache_load(loaded, 4) == 2);
    CHECK(tr_wol_cache_find_query(loaded, 2, "studio-pc", &found));
    CHECK(tr_wol_cache_find_query(loaded, 2, "office-box", &found));

    tr_wol_cached_peer_t *many = calloc(100, sizeof(*many));
    CHECK(many != NULL);
    tr_lan_iface_t adapters[16];
    for (int i = 0; i < 16; ++i) {
        adapters[i] = remote_target;
        snprintf(adapters[i].mac, sizeof(adapters[i].mac), "02:22:33:44:55:%02X", i);
    }
    for (int i = 0; i < 100; ++i) {
        snprintf(many[i].id, sizeof(many[i].id), "peer-%d", i);
        snprintf(many[i].name, sizeof(many[i].name), "Peer %d", i);
        many[i].lans = adapters;
        many[i].lan_count = 16;
    }
    CHECK(tr_wol_cache_merge_and_save(many, 100));
    free(many);
    CHECK(stat(cache_tmp, &sb) == 0 && sb.st_size > 131072);
    tr_wol_cached_peer_t *all = NULL;
    size_t all_n = tr_wol_cache_load_alloc(&all);
    CHECK(all_n == 102);
    CHECK(tr_wol_cache_find_query(all, all_n, "peer-80", &found));
    tr_lan_iface_t all_resolved[16];
    CHECK(tr_wol_resolve_interfaces("peer-80", &found, all_resolved, 16) == 16);
    CHECK(strcmp(all_resolved[15].mac, "02:22:33:44:55:0F") == 0);
    tr_wol_cache_free(all, all_n);
    free(all);
    tr_wol_cache_free(loaded, 2);
    unlink(cache_tmp);
    char cache_lock[192];
    snprintf(cache_lock, sizeof(cache_lock), "%s.lock", cache_tmp);
    unlink(cache_lock);
    rmdir(cache_dir);
    unsetenv("TAILREMOTE_WOL_CACHE_PATH");
}

static void check_manual_normalized(const char *input, const char *expect) {
    char out[64];
    out[0] = '\0';
    CHECK(tr_settings_normalized_manual_token(input, out, sizeof(out)));
    CHECK(strcmp(out, expect) == 0);
    CHECK(tr_settings_is_valid_manual_token(out));
}

static void check_manual_rejected(const char *input) {
    char out[64];
    out[0] = '\0';
    CHECK(!tr_settings_normalized_manual_token(input, out, sizeof(out)));
    CHECK(out[0] == '\0');
    char norm[64];
    if (tr_settings_normalize_manual_token(input, norm, sizeof(norm))) {
        CHECK(!tr_settings_is_valid_manual_token(norm));
    }
}

static void test_manual_tokens(void) {
    char out[64];

    /* Separators are dropped, letters uppercased */
    CHECK(tr_settings_normalize_manual_token("my room-24", out, sizeof(out)));
    CHECK(strcmp(out, "MYROOM24") == 0);
    CHECK(tr_settings_is_valid_manual_token(out));

    CHECK(tr_settings_normalize_manual_token("  MY_ROOM\t24\r\n", out, sizeof(out)));
    CHECK(strcmp(out, "MYROOM24") == 0);
    CHECK(tr_settings_normalize_manual_token("my_room_24-", out, sizeof(out)));
    CHECK(strcmp(out, "MYROOM24") == 0);
    CHECK(tr_settings_normalize_manual_token("0123456789", out, sizeof(out)));
    CHECK(strcmp(out, "0123456789") == 0);
    CHECK(tr_settings_normalize_manual_token("", out, sizeof(out)));
    CHECK(out[0] == '\0');
    CHECK(!tr_settings_normalize_manual_token(NULL, out, sizeof(out)));

    /* Unsupported characters are never rewritten */
    CHECK(!tr_settings_normalize_manual_token("AB-CD!EF", out, sizeof(out)));
    CHECK(!tr_settings_normalize_manual_token("AB.CDEF", out, sizeof(out)));
    CHECK(!tr_settings_normalize_manual_token("ab/cdef", out, sizeof(out)));
    CHECK(!tr_settings_normalize_manual_token("room:24", out, sizeof(out)));
    CHECK(!tr_settings_normalize_manual_token("M\xc3\x9cROOM", out, sizeof(out)));
    CHECK(!tr_settings_normalize_manual_token("ROOM\t24;", out, sizeof(out)));

    /* 6..32 letters or digits; a 6-character token stays in the short-token alphabet */
    check_manual_normalized("abcdef", "ABCDEF");
    check_manual_normalized("012345", "012345");
    check_manual_normalized("J K M N P Q", "JKMNPQ");
    check_manual_normalized("AbCdEfGhIjKlMnOpQrStUvWxYz1234", "ABCDEFGHIJKLMNOPQRSTUVWXYZ1234");
    check_manual_normalized("0123456789012345678901234567890", "0123456789012345678901234567890");
    check_manual_rejected("ABCDE");
    check_manual_rejected("abcde");
    check_manual_rejected("01234");
    check_manual_rejected("ABCDOF"); /* 6-char token with O */
    check_manual_rejected("ABClOF"); /* 6-char token with lowercase L and O */
    check_manual_rejected("ABCIOF"); /* 6-char token with I */
    check_manual_rejected("ABLDEF"); /* 6-char token with L */
    check_manual_rejected("ABCUEF"); /* 6-char token with U */
    check_manual_rejected("ABCD OF"); /* 5 visible characters */
    check_manual_rejected("ROOM24!");
    check_manual_rejected("   ");
    check_manual_rejected("");
    /* Only 6-character tokens are held to the generated short-token alphabet */
    CHECK(tr_settings_is_valid_manual_token("ABCDEFG"));  /* 7 chars may contain O, I, L, U */
    CHECK(tr_settings_is_valid_manual_token("ABCIOFG"));
    CHECK(!tr_settings_is_valid_manual_token("012345678901234567890123456789012")); /* 33 chars */
    CHECK(tr_settings_is_valid_manual_token("01234567890123456789012345678901"));  /* 32 chars */
    CHECK(!tr_settings_is_valid_manual_token("MY ROOM24")); /* normalization is required first */
    CHECK(!tr_settings_is_valid_manual_token(""));
    CHECK(!tr_settings_is_valid_manual_token(NULL));

    /* Requirement text used verbatim by the HTTP 400 response and the panel toast */
    CHECK(strcmp(TR_MANUAL_TOKEN_REQUIREMENT,
                 "Access token must be 6-32 letters or digits (a 6-character token cannot contain O, I, or L).") == 0);
}

static void check_port_json(const char *json_num, uint16_t host_port, bool expect_ok, uint16_t expect_port) {
    char buf[128];
    snprintf(buf, sizeof(buf), "{\"port\":%s}", json_num);
    tr_jv_t *doc = tr_json_parse(buf, strlen(buf));
    CHECK(doc != NULL);
    uint16_t out = 0;
    bool ok = tr_settings_parse_direct_port_jv(tr_jv_get(doc, "port"), host_port, NULL, &out);
    CHECK(ok == expect_ok);
    if (expect_ok) CHECK(out == expect_port);
    tr_json_free(doc);
}

static void test_settings_persistence(void) {
    char settings_dir[128];
    char settings_tmp[160];
    char settings_lock[192];
    snprintf(settings_dir, sizeof(settings_dir), "/tmp/tr_test_settings_%ld", (long)getpid());
    snprintf(settings_tmp, sizeof(settings_tmp), "%s/settings.json", settings_dir);
    snprintf(settings_lock, sizeof(settings_lock), "%s.lock", settings_tmp);
    setenv("TAILREMOTE_SETTINGS_PATH", settings_tmp, 1);

    /* Defaults: Tailscale Serve HTTPS 7443 + loopback listener 7442 are reserved. */
    CHECK(tr_settings_is_valid_direct_port(8443, 7442, NULL));
    CHECK(tr_settings_is_valid_direct_port(7444, 7442, NULL));
    CHECK(tr_settings_is_valid_direct_port(17581, 7442, NULL));
    CHECK(!tr_settings_is_valid_direct_port(80, 7442, NULL));
    CHECK(!tr_settings_is_valid_direct_port(1023, 7442, NULL));
    CHECK(!tr_settings_is_valid_direct_port(65536, 7442, NULL));
    CHECK(!tr_settings_is_valid_direct_port(7443, 7442, NULL));
    CHECK(!tr_settings_is_valid_direct_port(7442, 7442, NULL));

    /* Configured network ports replace the reserved set. */
    tr_network_settings_t net;
    tr_network_settings_default(&net);
    CHECK(net.https_port == 7443 && net.local_port == 7442);
    net.https_port = 9443;
    net.local_port = 9042;
    CHECK(tr_settings_is_valid_direct_port(7443, 8443, &net));
    CHECK(tr_settings_is_valid_direct_port(8444, 8443, &net));
    CHECK(!tr_settings_is_valid_direct_port(9443, 8443, &net));
    CHECK(!tr_settings_is_valid_direct_port(9042, 8443, &net));
    CHECK(!tr_settings_is_valid_direct_port(8443, 8443, &net)); /* the live listener */
    char req[128];
    tr_settings_direct_port_requirement(8443, &net, req, sizeof(req));
    CHECK(strstr(req, "9443") && strstr(req, "9042") && strstr(req, "8443"));

    /* Exact JSON port validation: reject fractional, int64-truncating, non-numeric */
    check_port_json("8443", 7442, true, 8443);
    check_port_json("8443.0", 7442, true, 8443);
    check_port_json("8443.5", 7442, false, 0);
    check_port_json("4294975739", 7442, false, 0); /* (1<<32) + 8443 */
    check_port_json("1e20", 7442, false, 0);
    check_port_json("-8443", 7442, false, 0);
    check_port_json("\"8443\"", 7442, false, 0);
    check_port_json("true", 7442, false, 0);
    check_port_json("7443", 7442, false, 0);
    check_port_json("7442", 7442, false, 0);
    check_port_json("17581", 7442, true, 17581);

    tr_direct_settings_t unset_cfg;
    tr_settings_load_direct(&unset_cfg);
    CHECK(!unset_cfg.has_enabled);
    CHECK(!unset_cfg.enabled);
    CHECK(tr_settings_resolve_direct_enabled(&unset_cfg, false) == true);
    CHECK(tr_settings_resolve_direct_enabled(&unset_cfg, true) == false);

    CHECK(tr_settings_save_share_tab_is_direct(true));
    tr_settings_load_direct(&unset_cfg);
    CHECK(!unset_cfg.has_enabled);
    CHECK(tr_settings_resolve_direct_enabled(&unset_cfg, false) == true);
    CHECK(tr_settings_resolve_direct_enabled(&unset_cfg, true) == false);

    tr_direct_settings_t ds;
    memset(&ds, 0, sizeof(ds));
    ds.enabled = false;
    ds.port = 7444;
    CHECK(tr_settings_save_direct(&ds));
    tr_direct_settings_t disabled_cfg;
    tr_settings_load_direct(&disabled_cfg);
    CHECK(disabled_cfg.has_enabled);
    CHECK(!disabled_cfg.enabled);
    CHECK(tr_settings_resolve_direct_enabled(&disabled_cfg, false) == false);
    CHECK(tr_settings_resolve_direct_enabled(&disabled_cfg, true) == false);

    memset(&ds, 0, sizeof(ds));
    ds.enabled = true;
    ds.port = 8444;
    snprintf(ds.token, sizeof(ds.token), "0123456789abcdef0123456789abcdef");
    CHECK(tr_settings_save_direct(&ds));

    struct stat sb;
    CHECK(stat(settings_dir, &sb) == 0);
    CHECK((sb.st_mode & 0777) == 0700);
    CHECK(stat(settings_tmp, &sb) == 0);
    CHECK((sb.st_mode & 0777) == 0600);
    CHECK(stat(settings_lock, &sb) == 0);
    CHECK((sb.st_mode & 0777) == 0600);

    CHECK(chmod(settings_dir, 0755) == 0);
    CHECK(chmod(settings_tmp, 0644) == 0);
    tr_direct_settings_t repaired;
    tr_settings_load_direct(&repaired);
    CHECK(repaired.enabled == true && repaired.port == 8444);
    CHECK(stat(settings_dir, &sb) == 0);
    CHECK((sb.st_mode & 0777) == 0700);
    CHECK(stat(settings_tmp, &sb) == 0);
    CHECK((sb.st_mode & 0777) == 0600);

    CHECK(tr_settings_save_share_tab_is_direct(true));
    CHECK(tr_settings_load_share_tab_is_direct());

    tr_direct_settings_t loaded;
    tr_settings_load_direct(&loaded);
    CHECK(loaded.enabled == true);
    CHECK(loaded.port == 8444);
    CHECK(strcmp(loaded.token, "0123456789abcdef0123456789abcdef") == 0);
    CHECK(loaded.token_pinned == false);

    /* Fixed (pinned) token round-trips through save/load and survives restarts */
    tr_direct_settings_t pinned;
    memset(&pinned, 0, sizeof(pinned));
    pinned.enabled = true;
    pinned.port = 8444;
    pinned.token_pinned = true;
    snprintf(pinned.token, sizeof(pinned.token), "MYROOM24");
    CHECK(tr_settings_save_direct(&pinned));
    tr_settings_load_direct(&loaded);
    CHECK(loaded.token_pinned == true);
    CHECK(strcmp(loaded.token, "MYROOM24") == 0);
    CHECK(loaded.enabled == true && loaded.port == 8444);

    /* Turning Direct Network off keeps a pinned token in settings (off -> on reuse) */
    pinned.enabled = false;
    CHECK(tr_settings_save_direct(&pinned));
    tr_settings_load_direct(&loaded);
    CHECK(loaded.enabled == false);
    CHECK(loaded.token_pinned == true);
    CHECK(strcmp(loaded.token, "MYROOM24") == 0);

    /* Unpinning clears the flag but keeps the current token */
    pinned.token_pinned = false;
    CHECK(tr_settings_save_direct(&pinned));
    tr_settings_load_direct(&loaded);
    CHECK(loaded.token_pinned == false);
    CHECK(strcmp(loaded.token, "MYROOM24") == 0);

    /* shareTab rewrite must not drop the pinned flag */
    pinned.token_pinned = true;
    CHECK(tr_settings_save_direct(&pinned));
    CHECK(tr_settings_save_share_tab_is_direct(true));
    tr_settings_load_direct(&loaded);
    CHECK(loaded.token_pinned == true);
    CHECK(strcmp(loaded.token, "MYROOM24") == 0);
    CHECK(tr_settings_save_share_tab_is_direct(false));

    /* tokenPinned defaults to false when the key is absent from settings.json */
    const char *legacy_json = "{\"directNetwork\":{\"enabled\":true,\"port\":8444,\"token\":\"OLDTOKEN\"}}";
    CHECK(tr_settings_write_atomic_0600(settings_tmp, legacy_json, strlen(legacy_json)));
    tr_settings_load_direct(&loaded);
    CHECK(loaded.token_pinned == false);
    CHECK(strcmp(loaded.token, "OLDTOKEN") == 0);

    /* Malformed tokenPinned values fall back to false */
    const char *bad_pin_json = "{\"directNetwork\":{\"enabled\":true,\"port\":8444,\"token\":\"OLDTOKEN\",\"tokenPinned\":\"yes\"}}";
    CHECK(tr_settings_write_atomic_0600(settings_tmp, bad_pin_json, strlen(bad_pin_json)));
    tr_settings_load_direct(&loaded);
    CHECK(loaded.token_pinned == false);

    /* Two-factor sign-in (totpEnabled) defaults to on for settings files written before the
       flag existed, and an explicit false has to survive every save path. */
    CHECK(tr_settings_write_atomic_0600(settings_tmp, legacy_json, strlen(legacy_json)));
    tr_settings_load_direct(&loaded);
    CHECK(loaded.totp_enabled == true);

    /* No settings file, a file without directNetwork, and a corrupt file all
       keep two-factor on. */
    unlink(settings_tmp);
    tr_settings_load_direct(&loaded);
    CHECK(loaded.totp_enabled == true);
    const char *no_direct_json = "{\"network\":{\"httpsPort\":7443}}";
    CHECK(tr_settings_write_atomic_0600(settings_tmp, no_direct_json, strlen(no_direct_json)));
    tr_settings_load_direct(&loaded);
    CHECK(loaded.totp_enabled == true);
    const char *broken_json = "{ not json";
    CHECK(tr_settings_write_atomic_0600(settings_tmp, broken_json, strlen(broken_json)));
    tr_settings_load_direct(&loaded);
    CHECK(loaded.totp_enabled == true);
    CHECK(tr_settings_write_atomic_0600(settings_tmp, legacy_json, strlen(legacy_json)));

    const char *totp_off_json = "{\"directNetwork\":{\"enabled\":true,\"port\":8444,\"token\":\"OLDTOKEN\",\"totpEnabled\":false}}";
    CHECK(tr_settings_write_atomic_0600(settings_tmp, totp_off_json, strlen(totp_off_json)));
    tr_settings_load_direct(&loaded);
    CHECK(loaded.totp_enabled == false);

    /* Malformed totpEnabled values fall back to the default: on. */
    const char *bad_totp_json = "{\"directNetwork\":{\"enabled\":true,\"port\":8444,\"token\":\"OLDTOKEN\",\"totpEnabled\":\"yes\"}}";
    CHECK(tr_settings_write_atomic_0600(settings_tmp, bad_totp_json, strlen(bad_totp_json)));
    tr_settings_load_direct(&loaded);
    CHECK(loaded.totp_enabled == true);

    pinned.totp_enabled = false;
    CHECK(tr_settings_save_direct(&pinned));
    tr_settings_load_direct(&loaded);
    CHECK(loaded.totp_enabled == false);
    CHECK(tr_settings_save_share_tab_is_direct(true));
    tr_settings_load_direct(&loaded);
    CHECK(loaded.totp_enabled == false);
    CHECK(tr_settings_save_share_tab_is_direct(false));
    pinned.enabled = true;
    pinned.totp_enabled = true;
    CHECK(tr_settings_save_direct(&pinned));
    tr_settings_load_direct(&loaded);
    CHECK(loaded.totp_enabled == true);
    CHECK(loaded.enabled == true && loaded.port == 8444);

    CHECK(tr_settings_save_share_tab_is_direct(false));
    CHECK(!tr_settings_load_share_tab_is_direct());
    tr_settings_load_direct(&loaded);
    CHECK(loaded.enabled == true && loaded.port == 8444);

    /* Corrupted fractional/overflow port in settings.json falls back to the default port */
    const char *bad_port_json = "{\"directNetwork\":{\"enabled\":true,\"port\":4294974740,\"token\":\"abc\"}}";
    CHECK(tr_settings_write_atomic_0600(settings_tmp, bad_port_json, strlen(bad_port_json)));
    tr_settings_load_direct(&loaded);
    CHECK(loaded.enabled == true && loaded.port == TR_DIRECT_DEFAULT_PORT);

    unlink(settings_tmp);
    unlink(settings_lock);
    rmdir(settings_dir);
    unsetenv("TAILREMOTE_SETTINGS_PATH");
}


static char *read_file_text(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    static char buf[65536];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    return buf;
}

static void test_network_settings(void) {
    char settings_dir[128];
    char settings_tmp[160];
    char settings_lock[192];
    snprintf(settings_dir, sizeof(settings_dir), "/tmp/tr_test_net_%ld", (long)getpid());
    snprintf(settings_tmp, sizeof(settings_tmp), "%s/settings.json", settings_dir);
    snprintf(settings_lock, sizeof(settings_lock), "%s.lock", settings_tmp);
    setenv("TAILREMOTE_SETTINGS_PATH", settings_tmp, 1);

    /* Control server URL normalization */
    char url[TR_NET_MAX_URL_LEN];
    CHECK(tr_network_normalize_control_server("", url, sizeof(url)) && url[0] == '\0');
    CHECK(tr_network_normalize_control_server("  https://head.example.com:8087/  ", url, sizeof(url)) &&
          strcmp(url, "https://head.example.com:8087") == 0);
    CHECK(tr_network_normalize_control_server("http://192.168.1.5:8443", url, sizeof(url)) &&
          strcmp(url, "http://192.168.1.5:8443") == 0);
    CHECK(tr_network_normalize_control_server("https://[fd7a:115c:a1e0::9]:8443/h", url, sizeof(url)) &&
          strcmp(url, "https://[fd7a:115c:a1e0::9]:8443/h") == 0);
    CHECK(!tr_network_normalize_control_server("head.example.com", url, sizeof(url)));
    CHECK(!tr_network_normalize_control_server("ftp://head.example.com", url, sizeof(url)));
    CHECK(!tr_network_normalize_control_server("https://user:pw@head.example.com", url, sizeof(url)));
    CHECK(!tr_network_normalize_control_server("https://head.example.com/?a=b", url, sizeof(url)));
    CHECK(!tr_network_normalize_control_server("https://head.example.com:0", url, sizeof(url)));
    CHECK(!tr_network_normalize_control_server("https://head.example.com:99999", url, sizeof(url)));
    CHECK(!tr_network_normalize_control_server("https://head.example.com x", url, sizeof(url)));

    /* tailscale CLI path normalization */
    char path[TR_NET_MAX_CLI_LEN];
    CHECK(tr_network_normalize_cli_path("", path, sizeof(path)) && path[0] == '\0');
    CHECK(tr_network_normalize_cli_path("  /usr/sbin/tailscale ", path, sizeof(path)) &&
          strcmp(path, "/usr/sbin/tailscale") == 0);
    CHECK(tr_network_normalize_cli_path("/opt//a/./b", path, sizeof(path)) &&
          strcmp(path, "/opt/a/b") == 0);
    CHECK(tr_network_normalize_cli_path("/opt/x/../y", path, sizeof(path)) &&
          strcmp(path, "/opt/y") == 0);
    CHECK(!tr_network_normalize_cli_path("tailscale", path, sizeof(path)));

    /* Defaults + explicit save/load round-trip */
    tr_network_settings_t net;
    tr_network_settings_default(&net);
    CHECK(net.https_port == TR_NET_DEFAULT_HTTPS_PORT && net.local_port == TR_NET_DEFAULT_LOCAL_PORT);
    CHECK(net.control_server[0] == '\0' && net.tailscale_cli[0] == '\0');

    tr_network_settings_t set;
    tr_network_settings_default(&set);
    set.https_port = 9443;
    set.local_port = 9042;
    snprintf(set.control_server, sizeof(set.control_server), "https://head.example.com:8087");
    snprintf(set.tailscale_cli, sizeof(set.tailscale_cli), "/opt/tailscale/bin/tailscale");
    CHECK(tr_network_settings_save(&set));

    tr_network_settings_t got;
    tr_network_settings_load(&got);
    CHECK(got.https_port == 9443);
    CHECK(got.local_port == 9042);
    CHECK(strcmp(got.control_server, "https://head.example.com:8087") == 0);
    CHECK(strcmp(got.tailscale_cli, "/opt/tailscale/bin/tailscale") == 0);

    /* Unknown keys must survive every save path. */
    {
        FILE *f = fopen(settings_tmp, "wb");
        CHECK(f != NULL);
        fputs("{\"customKey\":\"keepme\",\"nested\":{\"a\":[1,2,3]},\"network\":{\"httpsPort\":9443}}",
              f);
        fclose(f);
    }
    tr_direct_settings_t ds;
    memset(&ds, 0, sizeof(ds));
    ds.enabled = true;
    ds.port = 8443;
    snprintf(ds.token, sizeof(ds.token), "ABCDEF123456");
    ds.token_pinned = true;
    CHECK(tr_settings_save_direct(&ds));
    CHECK(tr_settings_save_share_tab_is_direct(true));
    const char *text = read_file_text(settings_tmp);
    CHECK(text != NULL && strstr(text, "\"customKey\":\"keepme\""));
    CHECK(text != NULL && strstr(text, "\"nested\""));
    CHECK(text != NULL && strstr(text, "\"httpsPort\":9443"));
    CHECK(text != NULL && strstr(text, "\"tokenPinned\":true"));
    CHECK(text != NULL && strstr(text, "\"totpEnabled\":false"));

    tr_direct_settings_t back;
    tr_settings_load_direct(&back);
    CHECK(back.enabled && back.port == 8443 && back.token_pinned);
    CHECK(back.totp_enabled == false);
    CHECK(strcmp(back.token, "ABCDEF123456") == 0);
    /* A saved direct port that collides with the configured https port falls back. */
    CHECK(!tr_settings_is_valid_direct_port(9443, 7442, &got));

    unlink(settings_tmp);
    unlink(settings_lock);
    rmdir(settings_dir);
    unsetenv("TAILREMOTE_SETTINGS_PATH");
}

int main(void) {
    test_mac_parsing();
    test_magic_packet();
    test_subnet_and_broadcast();
    test_request_validation();
    test_cidr_and_relay_and_cache();
    test_manual_tokens();
    test_settings_persistence();
    test_network_settings();
    printf("test_wol: all assertions passed\n");
    return 0;
}
