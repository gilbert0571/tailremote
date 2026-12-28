#include "DirectNetwork.h"
#include "Tailnet.h"
#include "mdns/DirectMdns.h"
#include "SettingsStore.h"
#include "WinFs.h"
#include "../../shared/TOTP.h"
#include <winsock2.h>
#include <windns.h>
#include <aclapi.h>
#include <sddl.h>
#include <atomic>
#include <cstdio>
#include <string>

using namespace tv;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "FAIL: %s (%s:%d)\n", #cond, __FILE__, __LINE__); \
            return 1;                                                        \
        }                                                                    \
    } while (0)

int main() {
    // 1. Excluded IPv4 ranges (loopback, link-local, RFC 2544 benchmark/proxy TUN 198.18.0.0/15)
    CHECK(isExcludedDirectIPv4("127.0.0.1"));
    CHECK(isExcludedDirectIPv4("169.254.1.2"));
    CHECK(isExcludedDirectIPv4("198.18.0.1"));
    CHECK(isExcludedDirectIPv4("198.19.255.254"));

    CHECK(!isExcludedDirectIPv4("198.17.255.254"));
    CHECK(!isExcludedDirectIPv4("198.20.0.1"));
    CHECK(!isExcludedDirectIPv4("198.180.1.1"));
    CHECK(!isExcludedDirectIPv4("192.168.1.10"));
    CHECK(!isExcludedDirectIPv4("100.64.0.1"));

    // 2. Link-local IPv4 host resolution (RFC 3927 169.254.0.0/16)
    CHECK(isLinkLocalDirectIPv4("169.254.1.2"));
    CHECK(!isLinkLocalDirectIPv4("192.168.1.2"));

    DirectInterface wlan{"WLAN", "192.168.1.20", "LAN \xC2\xB7 192.168.1.20"};
    DirectInterface llEth{"Ethernet", "169.254.10.20", "Ethernet \xC2\xB7 169.254.10.20"};
    DirectInterface llAlt{"Ethernet 2", "169.254.88.5", "Ethernet 2 \xC2\xB7 169.254.88.5"};
    const std::vector<DirectInterface> active{wlan};
    const std::vector<DirectInterface> emptyActive{};
    const std::vector<DirectInterface> linkLocal{llEth, llAlt};
    const std::vector<DirectInterface> emptyLinkLocal{};

    // Explicit local 169.254.x.x Host header matches active local link-local interface
    CHECK(resolveDirectHostIP("169.254.10.20:7444", "169.254.42.9", active, linkLocal) == "169.254.10.20");
    CHECK(resolveDirectHostIP("[::ffff:169.254.10.20]:7444", "::ffff:169.254.42.9", active, linkLocal) == "169.254.10.20");
    CHECK(resolveDirectHostIP("169.254.88.5:7444", "169.254.42.9", active, linkLocal) == "169.254.88.5");
    CHECK(resolveDirectHostIP("169.254.10.20:7444", "169.254.42.9", emptyActive, linkLocal) == "169.254.10.20");

    // Link-local peer with non-IP Host header resolves to local link-local interface (/24 preferred, then /16)
    CHECK(resolveDirectHostIP("host.local:7444", "169.254.88.99", active, linkLocal) == "169.254.88.5");
    CHECK(resolveDirectHostIP("host.local:7444", "::ffff:169.254.88.99", active, linkLocal) == "169.254.88.5");
    CHECK(resolveDirectHostIP("host.local:7444", "169.254.42.9", active, linkLocal) == "169.254.10.20");
    CHECK(resolveDirectHostIP("host.local:7444", "169.254.42.9", emptyActive, linkLocal) == "169.254.10.20");

    // Spoofed/non-local 169.254.x.x Host header is rejected
    CHECK(resolveDirectHostIP("169.254.99.99:7444", "192.168.1.55", active, linkLocal) == "192.168.1.20");
    CHECK(resolveDirectHostIP("169.254.99.99:7444", "192.168.1.55", emptyActive, linkLocal).empty());
    CHECK(resolveDirectHostIP("169.254.10.20:7444", "192.168.1.55", active, emptyLinkLocal) == "192.168.1.20");

    // Normal non-link-local requests never fall back to link-local interfaces
    CHECK(resolveDirectHostIP("192.168.1.20:7444", "192.168.1.55", active, linkLocal) == "192.168.1.20");
    CHECK(resolveDirectHostIP("host.local:7444", "192.168.1.55", emptyActive, linkLocal).empty());

    // 3. Per-boot local management key persistence & safe removal
    {
        wchar_t tempRoot[MAX_PATH]{};
        DWORD n = GetTempPathW(ARRAYSIZE(tempRoot), tempRoot);
        CHECK(n > 0 && n < ARRAYSIZE(tempRoot));
        const std::wstring dir = fs::join(tempRoot, L"tr-local-key-test-" + std::to_wstring(GetCurrentProcessId()));
        const std::wstring keyPath = fs::join(dir, L"local.key");
        const std::string keyA = settings::generateLocalKey();
        const std::string keyB = settings::generateLocalKey();
        CHECK(settings::isValidLocalKey(keyA));
        CHECK(settings::isValidLocalKey(keyB));
        CHECK(keyA != keyB);
        CHECK(!settings::isValidLocalKey("short"));
        CHECK(settings::writeLocalKey(keyA, keyPath));
        CHECK(settings::readLocalKey(keyPath) == keyA);
        CHECK(settings::writeLocalKey(keyB, keyPath));
        CHECK(settings::readLocalKey(keyPath) == keyB);

        auto applyTestSddl = [](const std::wstring& target, const wchar_t* sddl) -> bool {
            PSECURITY_DESCRIPTOR sd = nullptr;
            if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, nullptr) || !sd) {
                return false;
            }
            PACL dacl = nullptr;
            BOOL present = FALSE, defaulted = FALSE;
            bool ok = GetSecurityDescriptorDacl(sd, &present, &dacl, &defaulted) && present && dacl &&
                      SetNamedSecurityInfoW(const_cast<LPWSTR>(target.c_str()), SE_FILE_OBJECT,
                                            DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                                            nullptr, nullptr, dacl, nullptr) == ERROR_SUCCESS;
            LocalFree(sd);
            return ok;
        };

        // Pre-login SYSTEM/Admins-only ACL followed by post-login refresh grants active user access.
        CHECK(applyTestSddl(dir, L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)"));
        CHECK(applyTestSddl(keyPath, L"D:P(A;;FA;;;SY)(A;;FA;;;BA)"));
        CHECK(settings::refreshLocalKeyAcl(keyPath));
        CHECK(settings::verifyLocalKeyAcl(dir, true));
        CHECK(settings::verifyLocalKeyAcl(keyPath, true));
        CHECK(settings::readLocalKey(keyPath) == keyB);

        // Unauthorized Users read ACE is rejected by read+write ACL verification and repaired on refresh.
        CHECK(applyTestSddl(keyPath, L"D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;FR;;;BU)"));
        CHECK(settings::verifyLocalKeyAcl(keyPath, false));
        CHECK(!settings::verifyLocalKeyAcl(keyPath, true));
        CHECK(settings::refreshLocalKeyAcl(keyPath));
        CHECK(settings::verifyLocalKeyAcl(keyPath, true));

        settings::removeLocalKey(keyA, keyPath);
        CHECK(settings::readLocalKey(keyPath) == keyB);
        settings::removeLocalKey(keyB, keyPath);
        CHECK(settings::readLocalKey(keyPath).empty());
        RemoveDirectoryW(dir.c_str());
    }

    // 4. Direct Network mDNS TXT contract and live Windows DNS-SD publish/resolve/withdraw
    {
        auto props = buildDirectMdnsTxtProperties("Workstation", "192.168.1.42", 7444, "http");
        CHECK(props.size() == 5);
        CHECK(props[0].first == "name" && props[0].second == "Workstation");
        CHECK(props[1].first == "os" && props[1].second == "Windows");
        CHECK(props[2].first == "host" && props[2].second == "192.168.1.42");
        CHECK(props[3].first == "port" && props[3].second == "7444");
        CHECK(props[4].first == "scheme" && props[4].second == "http");
        for (const auto& [k, v] : props) {
            CHECK(k != "token");
        }
        CHECK(buildDirectMdnsInstanceName("My.PC") == L"My-PC._tailremote._tcp.local");

        const std::string instanceLabel = "TailRemoteTest-" + std::to_string(GetCurrentProcessId());
        const std::wstring expectedInstance = buildDirectMdnsInstanceName(instanceLabel);

        DirectMdnsAdvertiser adv;
        CHECK(!adv.isAdvertising());
        const bool started = adv.start(instanceLabel, "192.168.1.42", 17444, "http");
        CHECK(started);
        CHECK(adv.isAdvertising());

        struct ResolveResult {
            bool matched = false;
            bool sawOsWindows = false;
            bool sawPort = false;
            bool sawToken = false;
        };
        auto resolveInstance = [&](const std::wstring& fullName, ResolveResult& out) -> bool {
            HMODULE dnsapi = GetModuleHandleW(L"dnsapi.dll");
            if (!dnsapi) dnsapi = LoadLibraryW(L"dnsapi.dll");
            if (!dnsapi) return false;
            using FnResolve = DNS_STATUS(WINAPI*)(PDNS_SERVICE_RESOLVE_REQUEST, PDNS_SERVICE_CANCEL);
            using FnResolveCancel = DNS_STATUS(WINAPI*)(PDNS_SERVICE_CANCEL);
            using FnFree = VOID(WINAPI*)(PDNS_SERVICE_INSTANCE);
            auto fnResolve = reinterpret_cast<FnResolve>(GetProcAddress(dnsapi, "DnsServiceResolve"));
            auto fnCancel = reinterpret_cast<FnResolveCancel>(GetProcAddress(dnsapi, "DnsServiceResolveCancel"));
            auto fnFree = reinterpret_cast<FnFree>(GetProcAddress(dnsapi, "DnsServiceFreeInstance"));
            if (!fnResolve || !fnCancel || !fnFree) return false;

            struct ResolveState {
                HANDLE event = nullptr;
                FnFree freeFn = nullptr;
                DNS_SERVICE_CANCEL cancel{};
                std::atomic<bool> matched{false};
                std::atomic<bool> sawOsWindows{false};
                std::atomic<bool> sawPort{false};
                std::atomic<bool> sawToken{false};
                std::atomic<int> refs{2};

                void release() {
                    if (refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                        if (event) CloseHandle(event);
                        delete this;
                    }
                }

                static VOID WINAPI callback(DWORD status, PVOID ctx, PDNS_SERVICE_INSTANCE inst) {
                    auto* s = static_cast<ResolveState*>(ctx);
                    if (status == ERROR_SUCCESS && inst) {
                        s->matched.store(true, std::memory_order_release);
                        for (DWORD i = 0; i < inst->dwPropertyCount; ++i) {
                            if (!inst->keys[i] || !inst->values[i]) continue;
                            std::wstring k(inst->keys[i]);
                            std::wstring v(inst->values[i]);
                            if (k == L"os" && v == L"Windows") s->sawOsWindows.store(true, std::memory_order_release);
                            if (k == L"port" && v == L"17444") s->sawPort.store(true, std::memory_order_release);
                            if (k == L"token") s->sawToken.store(true, std::memory_order_release);
                        }
                        if (s->freeFn) s->freeFn(inst);
                    }
                    if (s->event) SetEvent(s->event);
                    s->release();
                }
            };

            auto* st = new ResolveState();
            st->event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            st->freeFn = fnFree;

            DNS_SERVICE_RESOLVE_REQUEST rreq{};
            rreq.Version = DNS_QUERY_REQUEST_VERSION1;
            rreq.InterfaceIndex = 0;
            rreq.QueryName = const_cast<PWSTR>(fullName.c_str());
            rreq.pResolveCompletionCallback = ResolveState::callback;
            rreq.pQueryContext = st;

            DNS_STATUS rc = fnResolve(&rreq, &st->cancel);
            if (rc == DNS_REQUEST_PENDING) {
                if (st->event && WaitForSingleObject(st->event, 3000) != WAIT_OBJECT_0) {
                    fnCancel(&st->cancel);
                    WaitForSingleObject(st->event, 1000);
                }
                out.matched = st->matched.load(std::memory_order_acquire);
                out.sawOsWindows = st->sawOsWindows.load(std::memory_order_acquire);
                out.sawPort = st->sawPort.load(std::memory_order_acquire);
                out.sawToken = st->sawToken.load(std::memory_order_acquire);
                st->release();
            } else {
                out.matched = st->matched.load(std::memory_order_acquire);
                out.sawOsWindows = st->sawOsWindows.load(std::memory_order_acquire);
                out.sawPort = st->sawPort.load(std::memory_order_acquire);
                out.sawToken = st->sawToken.load(std::memory_order_acquire);
                st->release();
                st->release();
            }
            return out.matched;
        };

        ResolveResult rctx{};
        CHECK(resolveInstance(expectedInstance, rctx));
        CHECK(rctx.sawOsWindows);
        CHECK(rctx.sawPort);
        CHECK(!rctx.sawToken);

        adv.stop();
        CHECK(!adv.isAdvertising());

        bool directCleared = false;
        for (int attempt = 0; attempt < 40; ++attempt) {
            ResolveResult afterCtx{};
            if (!resolveInstance(expectedInstance, afterCtx)) {
                directCleared = true;
                break;
            }
            Sleep(50);
        }
        CHECK(directCleared);

        const std::string devId1 = settings::loadOrCreateDeviceId();
        CHECK(settings::isValidDeviceId(devId1));
        CHECK(settings::loadOrCreateDeviceId() == devId1);

        const std::string serveUrl = "https://win-box.tail1234.ts.net:7443";
        auto tsProps = buildDirectMdnsTxtProperties("Workstation", {}, 7443, {}, serveUrl);
        CHECK(tsProps.size() == 3);
        CHECK(tsProps[0].first == "name" && tsProps[0].second == "Workstation");
        CHECK(tsProps[1].first == "os" && tsProps[1].second == "Windows");
        CHECK(tsProps[2].first == "url" && tsProps[2].second == serveUrl);
        for (const auto& [k, v] : tsProps) {
            CHECK(k != "host" && k != "port" && k != "scheme" && k != "token");
        }

        auto dualProps = buildDirectMdnsTxtProperties("Workstation", "192.168.1.42", 7444, "http", serveUrl, "dev-win-0123456789");
        CHECK(dualProps.size() == 7);
        bool sawDualUrl = false, sawDualHost = false, sawDualPort = false, sawDualScheme = false, sawDualId = false;
        for (const auto& [k, v] : dualProps) {
            if (k == "url" && v == serveUrl) sawDualUrl = true;
            if (k == "host" && v == "192.168.1.42") sawDualHost = true;
            if (k == "port" && v == "7444") sawDualPort = true;
            if (k == "scheme" && v == "http") sawDualScheme = true;
            if (k == "id" && v == "dev-win-0123456789") sawDualId = true;
            CHECK(k != "token");
        }
        CHECK(sawDualUrl && sawDualHost && sawDualPort && sawDualScheme && sawDualId);

        const std::string tsLabel = "TailRemoteTS-" + std::to_string(GetCurrentProcessId());
        const std::wstring tsExpected = buildDirectMdnsInstanceName(tsLabel);
        CHECK(adv.start(tsLabel, {}, 7443, {}, serveUrl, devId1));
        CHECK(adv.isAdvertising());

        auto resolveTailscale = [&](const std::wstring& fullName) -> bool {
            HMODULE dnsapi = GetModuleHandleW(L"dnsapi.dll");
            if (!dnsapi) dnsapi = LoadLibraryW(L"dnsapi.dll");
            if (!dnsapi) return false;
            using FnResolve = DNS_STATUS(WINAPI*)(PDNS_SERVICE_RESOLVE_REQUEST, PDNS_SERVICE_CANCEL);
            using FnResolveCancel = DNS_STATUS(WINAPI*)(PDNS_SERVICE_CANCEL);
            using FnFree = VOID(WINAPI*)(PDNS_SERVICE_INSTANCE);
            auto fnResolve = reinterpret_cast<FnResolve>(GetProcAddress(dnsapi, "DnsServiceResolve"));
            auto fnCancel = reinterpret_cast<FnResolveCancel>(GetProcAddress(dnsapi, "DnsServiceResolveCancel"));
            auto fnFree = reinterpret_cast<FnFree>(GetProcAddress(dnsapi, "DnsServiceFreeInstance"));
            if (!fnResolve || !fnCancel || !fnFree) return false;

            struct TsState {
                HANDLE event = nullptr;
                FnFree freeFn = nullptr;
                std::wstring expectedId;
                DNS_SERVICE_CANCEL cancel{};
                std::atomic<bool> ok{false};
                std::atomic<int> refs{2};
                void release() {
                    if (refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                        if (event) CloseHandle(event);
                        delete this;
                    }
                }
                static VOID WINAPI cb(DWORD status, PVOID ctx, PDNS_SERVICE_INSTANCE inst) {
                    auto* s = static_cast<TsState*>(ctx);
                    if (status == ERROR_SUCCESS && inst) {
                        bool sawOs = false, sawUrl = false, sawId = false, sawBad = false;
                        for (DWORD i = 0; i < inst->dwPropertyCount; ++i) {
                            if (!inst->keys[i] || !inst->values[i]) continue;
                            std::wstring k(inst->keys[i]);
                            std::wstring v(inst->values[i]);
                            if (k == L"os" && v == L"Windows") sawOs = true;
                            if (k == L"url" && v == L"https://win-box.tail1234.ts.net:7443") sawUrl = true;
                            if (k == L"id" && v == s->expectedId) sawId = true;
                            if (k == L"host" || k == L"port" || k == L"scheme" || k == L"token") sawBad = true;
                        }
                        if (inst->wPort == 7443 && sawOs && sawUrl && sawId && !sawBad) {
                            s->ok.store(true, std::memory_order_release);
                        }
                        if (s->freeFn) s->freeFn(inst);
                    }
                    if (s->event) SetEvent(s->event);
                    s->release();
                }
            };

            auto* st = new TsState();
            st->event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            st->freeFn = fnFree;
            st->expectedId.assign(devId1.begin(), devId1.end());

            DNS_SERVICE_RESOLVE_REQUEST rreq{};
            rreq.Version = DNS_QUERY_REQUEST_VERSION1;
            rreq.InterfaceIndex = 0;
            rreq.QueryName = const_cast<PWSTR>(fullName.c_str());
            rreq.pResolveCompletionCallback = TsState::cb;
            rreq.pQueryContext = st;

            bool ok = false;
            DNS_STATUS rc = fnResolve(&rreq, &st->cancel);
            if (rc == DNS_REQUEST_PENDING) {
                if (st->event && WaitForSingleObject(st->event, 3000) != WAIT_OBJECT_0) {
                    fnCancel(&st->cancel);
                    WaitForSingleObject(st->event, 1000);
                }
                ok = st->ok.load(std::memory_order_acquire);
                st->release();
            } else {
                ok = st->ok.load(std::memory_order_acquire);
                st->release();
                st->release();
            }
            return ok;
        };

        CHECK(resolveTailscale(tsExpected));
        adv.stop();
        CHECK(!adv.isAdvertising());
        bool tsCleared = false;
        for (int attempt = 0; attempt < 20; ++attempt) {
            if (!resolveTailscale(tsExpected)) {
                tsCleared = true;
                break;
            }
            Sleep(100);
        }
        CHECK(tsCleared);
    }

    {
        auto emptyDoc = JsonDoc::parse("{}");
        auto unsetNoTS = parseDirectConfig(emptyDoc.root(), false);
        CHECK(unsetNoTS.enabled);
        CHECK(unsetNoTS.port == DirectConfig::kDefaultPort);

        auto unsetWithTS = parseDirectConfig(emptyDoc.root(), true);
        CHECK(!unsetWithTS.enabled);
        CHECK(unsetWithTS.port == DirectConfig::kDefaultPort);

        auto missingBoolDoc = JsonDoc::parse(R"({"directNetwork":{"port":8444}})");
        CHECK(parseDirectConfig(missingBoolDoc.root(), false).enabled);
        CHECK(!parseDirectConfig(missingBoolDoc.root(), true).enabled);

        auto explicitFalseDoc = JsonDoc::parse(R"({"directNetwork":{"enabled":false,"port":7444,"token":"A3K9M7"}})");
        auto explicitFalseNoTS = parseDirectConfig(explicitFalseDoc.root(), false);
        CHECK(!explicitFalseNoTS.enabled);
        CHECK(explicitFalseNoTS.token == "A3K9M7");

        auto partialFalseDoc = JsonDoc::parse(R"({"directNetwork":{"enabled":false}})");
        auto partialFalseNoTS = parseDirectConfig(partialFalseDoc.root(), false);
        CHECK(!partialFalseNoTS.enabled);
        CHECK(partialFalseNoTS.port == DirectConfig::kDefaultPort);

        auto explicitTrueDoc = JsonDoc::parse(R"({"directNetwork":{"enabled":true,"port":8444,"token":"B4M7N9"}})");
        auto explicitTrueWithTS = parseDirectConfig(explicitTrueDoc.root(), true);
        CHECK(explicitTrueWithTS.enabled);
        CHECK(explicitTrueWithTS.port == 8444);
        CHECK(explicitTrueWithTS.token == "B4M7N9");
    }

    // 5. Manual access tokens: normalization, validation, and tolerant matching
    CHECK(kManualDirectTokenRequirement.find("6-32") != std::string_view::npos);
    auto typedA = normalizeManualDirectCandidate(" myroom24 ");
    CHECK(typedA.has_value() && *typedA == "MYROOM24");
    auto typedB = normalizeManualDirectCandidate("my-room_24");
    CHECK(typedB.has_value() && *typedB == "MYROOM24");
    auto typedC = normalizeManualDirectCandidate("my\troom24\r\n");
    CHECK(typedC.has_value() && *typedC == "MYROOM24");
    CHECK(!normalizeManualDirectCandidate("ab+cdef").has_value());
    CHECK(!normalizedManualDirectToken("hall").has_value());                 // too short
    CHECK(!normalizedManualDirectToken("ABCDE").has_value());                // 5 characters
    CHECK(!normalizedManualDirectToken(std::string(33, 'A')).has_value());   // too long
    CHECK(isValidManualDirectToken(std::string(32, 'A')));
    auto manualA = normalizedManualDirectToken("myroom24");
    CHECK(manualA.has_value() && *manualA == "MYROOM24");
    // A 6-character token must survive the short-token alphabet viewers apply.
    CHECK(!normalizedManualDirectToken("ROOM2O").has_value());
    CHECK(!isValidManualDirectToken("ABCIOC"));
    CHECK(isValidManualDirectToken("ABCIOCX"));
    CHECK(!isValidManualDirectToken("ABC-12"));
    CHECK(!isValidManualDirectToken("secret123"));
    CHECK(isValidManualDirectToken("A3K9M7") && isShortDirectToken("A3K9M7"));
    CHECK(!isShortDirectToken("MYROOM24"));

    // Viewers type manual passcodes the same forgiving way they type generated codes.
    CHECK(directTokenMatches("myroom24", "MYROOM24"));
    CHECK(directTokenMatches("MY-ROOM 24", "MYROOM24"));
    CHECK(!directTokenMatches("MYROOM25", "MYROOM24"));
    CHECK(!directTokenMatches("MYROOM244", "MYROOM24"));
    CHECK(!directTokenMatches("MYROOM24!", "MYROOM24"));
    // Legacy tokens keep their exact-match behaviour.
    CHECK(directTokenMatches("secret123", "secret123"));
    CHECK(!directTokenMatches("SECRET123", "secret123"));
    CHECK(!directTokenMatches("secret 123", "secret123"));
    // Generated 6-character codes stay tolerant of O/I/L typing.
    CHECK(directTokenMatches("a3k9m7", "A3K9M7"));
    CHECK(directTokenMatches("O3K9M7", "03K9M7"));

    // Settings JSON spells the pinned flag exactly like saveDirectConfig()/loadDirectConfig() do.
    {
        const std::string pinnedToken = "MYROOM24";
        auto doc = MutJsonDoc::object();
        auto sub = doc.root().addObj("directNetwork");
        sub.set("enabled", true)
           .set("port", int(DirectConfig::kDefaultPort))
           .set("token", pinnedToken)
           .set("tokenPinned", true);
        auto back = JsonDoc::parse(doc.dump());
        CHECK(back.isObject());
        auto saved = back["directNetwork"];
        CHECK(saved.isObject());
        CHECK(saved.str("token") == pinnedToken);
        CHECK(saved.boolean("tokenPinned", false));
        CHECK(saved.i32("port", 0) == int(DirectConfig::kDefaultPort));

        // Settings written before this feature carry no tokenPinned key, which must load unpinned.
        auto legacy = JsonDoc::parse(R"({"directNetwork":{"enabled":true,"port":8444,"token":"A3K9M7"}})");
        CHECK(legacy["directNetwork"].isObject());
        CHECK(!legacy["directNetwork"].boolean("tokenPinned", false));
    }

    // 6. Configurable network layout: ports, control plane, tailscale CLI override
    {
        CHECK(DirectConfig::kDefaultPort == 8444);
        CHECK(kNetDefaultHttpsPort == 7443);
        CHECK(kNetDefaultLocalPort == 17581);
        CHECK(isValidNetPort(1024) && isValidNetPort(65535));
        CHECK(!isValidNetPort(1023) && !isValidNetPort(65536));

        // Reserved ports follow the configured layout instead of hard-coded defaults.
        CHECK(isValidDirectPort(8443, 7443, 17581, 0));
        CHECK(!isValidDirectPort(7443, 7443, 17581, 0));
        CHECK(!isValidDirectPort(17581, 7443, 17581, 0));
        CHECK(isValidDirectPort(17581, 8443, 28080, 0));
        CHECK(!isValidDirectPort(28080, 8443, 28080, 0));
        CHECK(!isValidDirectPort(29090, 8443, 28080, 29090));
        CHECK(!isValidDirectPort(7443));
        CHECK(isValidDirectPort(DirectConfig::kDefaultPort));

        std::string requirement;
        directPortRequirement(8443, 28080, 0, requirement);
        CHECK(requirement.find("1024") != std::string::npos);
        CHECK(requirement.find("8443") != std::string::npos);
        CHECK(requirement.find("28080") != std::string::npos);
        CHECK(requirement.find("7443") == std::string::npos);

        // Control plane: empty = official Tailscale, anything else is self-hosted.
        std::string normalized, err;
        CHECK(normalizeControlServer("", normalized) && normalized.empty());
        CHECK(normalizeControlServer("   ", normalized) && normalized.empty());
        CHECK(normalizeControlServer("https://controlplane.tailscale.com", normalized) &&
              normalized == kNetOfficialControlServer);
        CHECK(normalizeControlServer("https://gs.example.com:8443/", normalized) &&
              normalized == "https://gs.example.com:8443");
        CHECK(normalizeControlServer("  HTTP://headscale.lan ", normalized) &&
              normalized == "http://headscale.lan");
        CHECK(normalizeControlServer("https://[fd7a::1]:8443", normalized) &&
              normalized == "https://[fd7a::1]:8443");
        CHECK(!normalizeControlServer("gs.example.com:8443", normalized, &err));
        CHECK(!normalizeControlServer("https://user@gs.example.com", normalized, &err));
        CHECK(!normalizeControlServer("https://gs.example.com:8443/admin?x=1", normalized, &err));
        CHECK(!normalizeControlServer("https://gs.example.com:99999", normalized, &err));
        CHECK(!normalizeControlServer("https://gs.example.com:", normalized, &err));
        CHECK(!normalizeControlServer("ftp://gs.example.com", normalized, &err));

        // tailscale CLI override: absolute Windows paths to an .exe only.
        CHECK(normalizeCliPath("", normalized) && normalized.empty());
        CHECK(normalizeCliPath(R"(C:\Program Files\Tailscale\tailscale.exe)", normalized) &&
              normalized == R"(C:\Program Files\Tailscale\tailscale.exe)");
        CHECK(normalizeCliPath(R"(C:/opt/Tailscale/bin/../bin/Tailscale.EXE)", normalized) &&
              normalized == R"(C:\opt\Tailscale\bin\Tailscale.EXE)");
        CHECK(normalizeCliPath(R"(\\nas\tools\tailscale.exe)", normalized) &&
              normalized == R"(\\nas\tools\tailscale.exe)");
        CHECK(!normalizeCliPath(R"(C:\Program Files\Tailscale\tailscale)", normalized, &err));
        CHECK(!normalizeCliPath(R"(Program Files\tailscale.exe)", normalized, &err));
        CHECK(!normalizeCliPath(R"(C:\tools\tailscale.cmd)", normalized, &err));

        // Effective config drives the viewer-side HTTPS port and the CLI lookup.
        NetworkConfig custom;
        custom.httpsPort = 8443;
        custom.controlServer = "https://gs.example.com:8443";
        custom.tailscaleCli = R"(C:\tools\tailscale.exe)";
        setEffectiveNetworkConfig(custom);
        CHECK(peerHTTPSPort() == 8443);
        CHECK(peerHTTPSBase("pc.tailnet.ts.net") == "https://pc.tailnet.ts.net:8443");
        CHECK(!effectiveNetworkConfig().usesOfficialControlServer());
        CHECK(effectiveNetworkConfig().controlServerDisplay() == "https://gs.example.com:8443");
        CHECK(effectiveCliPathWide() == std::wstring(R"(C:\tools\tailscale.exe)"));
        setEffectiveNetworkConfig(NetworkConfig{});
        CHECK(peerHTTPSPort() == 7443);
        CHECK(effectiveCliPathWide().empty());
        CHECK(effectiveNetworkConfig().controlServerDisplay() == kNetOfficialControlServer);

        // Serve route evaluation honours the configured ports.
        auto serveDoc = JsonDoc::parse(R"({
            "TCP": { "8443": { "HTTPS": true } },
            "Web": { "pc.tailnet.ts.net:8443": { "Handlers": { "/": { "Proxy": "http://127.0.0.1:28080" } } } }
        })");
        CHECK(serveDoc.isObject());
        CHECK(evaluateServeConfig(serveDoc.root(), "pc.tailnet.ts.net:8443", 8443, 28080) ==
              ServeRouteState::AlreadyConfigured);
        CHECK(evaluateServeConfig(serveDoc.root(), "pc.tailnet.ts.net:7443", 7443, 17581) ==
              ServeRouteState::NeedsConfigure);
    }

    // 7. Two-factor sign-in (RFC 6238): the saved flag, the links viewers get, the rolling codes
    {
        // A settings file from before 2FA carries no key, and 2FA stays on; explicit values win.
        auto legacyTwoFactor = JsonDoc::parse(R"({"directNetwork":{"enabled":true,"port":8444,"token":"A3K9M7"}})");
        CHECK(parseDirectConfig(legacyTwoFactor.root(), true).totpEnabled);
        auto twoFactorOn = JsonDoc::parse(R"({"directNetwork":{"enabled":true,"port":8444,"token":"A3K9M7","totpEnabled":true}})");
        CHECK(parseDirectConfig(twoFactorOn.root(), true).totpEnabled);
        auto twoFactorOff = JsonDoc::parse(R"({"directNetwork":{"enabled":true,"port":8444,"token":"A3K9M7","totpEnabled":false}})");
        CHECK(!parseDirectConfig(twoFactorOff.root(), true).totpEnabled);

        // saveDirectConfig() spells the key exactly the way parseDirectConfig() reads it back.
        auto savedTwoFactor = MutJsonDoc::object();
        auto savedSub = savedTwoFactor.root().addObj("directNetwork");
        savedSub.set("enabled", true)
                .set("port", int(DirectConfig::kDefaultPort))
                .set("token", "A3K9M7")
                .set("tokenPinned", false)
                .set("totpEnabled", false);
        auto reloadedTwoFactor = JsonDoc::parse(savedTwoFactor.dump());
        CHECK(reloadedTwoFactor.isObject());
        CHECK(!parseDirectConfig(reloadedTwoFactor.root(), true).totpEnabled);

        // With 2FA on the seed token never travels, so the shared address stays the bare origin.
        CHECK(directAccessURL("192.168.1.20", 8444, "A3K9M7", true) == "http://192.168.1.20:8444");
        CHECK(directAccessURL("192.168.1.20", 8444, "A3K9M7", true).find("/t/") == std::string::npos);
        CHECK(directAccessURL("192.168.1.20", 8444, "MYROOM24", true).find("?token=") == std::string::npos);
        // With 2FA off the legacy one-click link stays: /t/ for a short token, ?token= for a longer one.
        CHECK(directAccessURL("192.168.1.20", 8444, "A3K9M7", false) == "http://192.168.1.20:8444/t/A3K9M7");
        CHECK(directAccessURL("192.168.1.20", 8444, "MYROOM24", false) == "http://192.168.1.20:8444/?token=MYROOM24");

        // The QR payload then swaps that one-click link for the authenticator enrollment.
        CHECK(directAccessQRURL("192.168.1.20", 8444, "A3K9M7", false) == "HTTP://192.168.1.20:8444/T/A3K9M7");
        CHECK(directAccessQRURL("192.168.1.20", 8444, "MYROOM24", false) == "http://192.168.1.20:8444/?token=MYROOM24");
        auto enrollment = directAccessQRURL("192.168.1.20", 8444, "A3K9M7", true);
        CHECK(enrollment.starts_with("otpauth://totp/"));
        CHECK(enrollment.ends_with("?secret=IEZUWOKNG4&issuer=tailRemote&algorithm=SHA1&digits=6&period=30"));

        // The seed token becomes the Base32 secret, and the enrollment label is the host name.
        CHECK(directTOTPSecret("A3K9M7") == "IEZUWOKNG4");
        CHECK(directTOTPEnrollURL("A3K9M7", "Mac-Studio") ==
              "otpauth://totp/Mac-Studio?secret=IEZUWOKNG4&issuer=tailRemote&algorithm=SHA1&digits=6&period=30");
        CHECK(directTOTPEnrollURL("A3K9M7", "My Mac").starts_with("otpauth://totp/My%20Mac?secret=IEZUWOKNG4"));
        CHECK(directTOTPSecret("").empty());
        CHECK(directTOTPEnrollURL("", "Studio").empty());
        CHECK(directTOTPCode("", 59).empty());
        const std::string hostName = directLocalHostName();
        CHECK(!hostName.empty());
        CHECK(hostName.find(' ') == std::string::npos);
        CHECK(hostName.size() <= 63);

        // RFC 6238 reference table. Base32("12345678901234567890") is the RFC's own seed, so the
        // token-derived secret and the shared C layer are covered by the very same numbers.
        static const struct {
            int64_t at;
            const char* code;
        } kRFC6238[] = {
            {59, "287082"},           {1111111109LL, "081804"}, {1111111111LL, "050471"},
            {1234567890LL, "005924"}, {2000000000LL, "279037"}, {20000000000LL, "353130"},
        };
        const std::string rfcSeed = "12345678901234567890";
        CHECK(directTOTPSecret(rfcSeed) == "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ");
        for (const auto& entry : kRFC6238) {
            CHECK(directTOTPCode(rfcSeed, entry.at) == entry.code);
        }
        char referenceCode[TR_TOTP_CODE_LEN]{};
        CHECK(tr_totp_code_at("GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ", 59, referenceCode, sizeof(referenceCode)));
        CHECK(std::string(referenceCode) == "287082");

        // Rolling codes tolerate one step of clock skew on either side, never two, and the seed
        // token is never a passcode on its own.
        const std::string seed = "A3K9M7";
        const int64_t stamp = 1700000001LL;
        const std::string currentCode = directTOTPCode(seed, stamp);
        CHECK(currentCode == "938650");
        CHECK(directTOTPMatches(currentCode, seed, stamp));
        CHECK(directTOTPMatches("93 86-50", seed, stamp));
        CHECK(directTOTPMatches(directTOTPCode(seed, stamp - 30), seed, stamp));
        CHECK(directTOTPMatches(directTOTPCode(seed, stamp + 30), seed, stamp));
        CHECK(!directTOTPMatches(directTOTPCode(seed, stamp - 60), seed, stamp));
        CHECK(!directTOTPMatches(directTOTPCode(seed, stamp + 60), seed, stamp));
        CHECK(!directTOTPMatches(seed, seed, stamp));
        CHECK(!directTOTPMatches("000000", seed, stamp));
        CHECK(!directTOTPMatches(std::string{}, seed, stamp));

        // A viewer may type the code with separators, but it must be exactly six digits.
        CHECK(isValidDirectTOTPInput("123 456"));
        CHECK(isValidDirectTOTPInput("123-456"));
        CHECK(isValidDirectTOTPInput("123456"));
        CHECK(!isValidDirectTOTPInput("12345"));
        CHECK(!isValidDirectTOTPInput("1234567"));
        CHECK(!isValidDirectTOTPInput("abc123"));
        CHECK(!isValidDirectTOTPInput(""));
        CHECK(kTOTPCodeRequirement.find("6-digit") != std::string_view::npos);

        // The countdown shown next to the code always points at the next rollover.
        CHECK(directTOTPSecondsLeft(59) == 1);
        CHECK(directTOTPSecondsLeft(60) == 30);
        CHECK(directTOTPSecondsLeft(61) == 29);
        const int secondsLeft = directTOTPSecondsLeft();
        CHECK(secondsLeft >= 1 && secondsLeft <= 30);

        // Panel status keeps the seed token behind the loopback API and publishes the rolling code
        // plus a token-free share link; viewers never get anything reusable for longer than 30 s.
        DirectConfig panelCfg;
        panelCfg.enabled = true;
        panelCfg.port = DirectConfig::kDefaultPort;
        panelCfg.token = seed;
        auto panelOn = JsonDoc::parse(directStatusDoc(panelCfg, {}, true).dump());
        CHECK(panelOn.isObject());
        auto onStatus = panelOn.root();
        CHECK(onStatus.boolean("totpEnabled", false));
        CHECK(onStatus.str("token") == seed);
        CHECK(isValidDirectTOTPInput(onStatus.str("totpCode")));
        CHECK(onStatus.i32("totpSecondsLeft", 0) >= 1);
        CHECK(onStatus.i32("totpSecondsLeft", 0) <= 30);
        CHECK(onStatus["urls"].size() == onStatus["addresses"].size());
        bool shareLinksStayTokenFree = true;
        onStatus["urls"].forEachArray([&shareLinksStayTokenFree, &seed](JsonVal url) {
            const std::string link = url.str();
            if (link.find(seed) != std::string::npos || link.find("/t/") != std::string::npos ||
                link.find("?token=") != std::string::npos)
                shareLinksStayTokenFree = false;
        });
        CHECK(shareLinksStayTokenFree);

        // Without 2FA the panel falls back to the one-click link and stops publishing codes.
        panelCfg.totpEnabled = false;
        auto panelOff = JsonDoc::parse(directStatusDoc(panelCfg, {}, true).dump());
        auto offStatus = panelOff.root();
        CHECK(!offStatus.boolean("totpEnabled", true));
        CHECK(!offStatus.contains("totpCode"));
        bool shareLinksCarryToken = true;
        offStatus["urls"].forEachArray([&shareLinksCarryToken, &seed](JsonVal url) {
            if (url.str().find(seed) == std::string::npos) shareLinksCarryToken = false;
        });
        CHECK(shareLinksCarryToken);

        // The viewer-facing status never repeats the seed token or the rolling code.
        panelCfg.totpEnabled = true;
        auto viewerDoc = JsonDoc::parse(directStatusDoc(panelCfg, "offline", false).dump());
        auto viewerStatus = viewerDoc.root();
        CHECK(!viewerStatus.contains("token"));
        CHECK(!viewerStatus.contains("totpCode"));
        CHECK(viewerStatus.str("error") == "offline");
    }

    std::puts("test_direct_network: ALL PASSED");
    return 0;
}
