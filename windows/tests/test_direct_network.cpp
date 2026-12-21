#include "DirectNetwork.h"
#include "SettingsStore.h"
#include "Tailnet.h"
#include "WinFs.h"
#include <winsock2.h>
#include <iphlpapi.h>
#include <aclapi.h>
#include <sddl.h>
#include <cstdio>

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

    // 2. Physical LAN ranks ahead of virtual Ethernet (VMnet1/VMnet8) and VPN
    DirectInterface vmnet1{"VMware Network Adapter VMnet1", "192.168.152.1", "LAN \xC2\xB7 192.168.152.1"};
    DirectInterface vmnet8{"VMware Network Adapter VMnet8", "192.168.248.1", "LAN \xC2\xB7 192.168.248.1"};
    DirectInterface vEthernet{"vEthernet (External)", "192.168.1.50", "LAN \xC2\xB7 192.168.1.50"};
    DirectInterface wlan{"WLAN", "192.168.1.20", "LAN \xC2\xB7 192.168.1.20"};
    DirectInterface isolatedEth{"Ethernet", "192.168.10.2", "LAN \xC2\xB7 192.168.10.2"};
    DirectInterface tailscale{"Tailscale", "100.64.0.1", "VPN \xC2\xB7 100.64.0.1"};
    DirectInterface priv{"Custom", "10.0.0.5", "Private \xC2\xB7 10.0.0.5"};
    DirectInterface other{"Other", "203.0.113.5", "Other \xC2\xB7 203.0.113.5"};

    int rWlanGw = directInterfaceRank(wlan, IF_TYPE_IEEE80211, true, true);
    int rEthNoGw = directInterfaceRank(isolatedEth, IF_TYPE_ETHERNET_CSMACD, true, false);
    int rVethGw = directInterfaceRank(vEthernet, IF_TYPE_ETHERNET_CSMACD, false, true);
    int rVmnet1 = directInterfaceRank(vmnet1, IF_TYPE_ETHERNET_CSMACD, false, false);
    int rVmnet8 = directInterfaceRank(vmnet8, IF_TYPE_ETHERNET_CSMACD, false, false);
    int rVpn = directInterfaceRank(tailscale, IF_TYPE_TUNNEL, false, false);
    int rPriv = directInterfaceRank(priv, IF_TYPE_OTHER, false, false);
    int rOther = directInterfaceRank(other, IF_TYPE_OTHER, false, false);

    CHECK(rWlanGw == 0);
    CHECK(rEthNoGw == 1);
    CHECK(rVethGw == 2);
    CHECK(rVmnet1 == 3);
    CHECK(rVmnet8 == 3);
    CHECK(rVpn == 4);
    CHECK(rPriv == 5);
    CHECK(rOther == 6);

    // Physical LAN with gateway < physical LAN without gateway < virtual LAN with gateway < VMnet < VPN < Private < Other
    CHECK(rWlanGw < rEthNoGw);
    CHECK(rEthNoGw < rVethGw);
    CHECK(rVethGw < rVmnet1);
    CHECK(rVmnet1 < rVpn);
    CHECK(rVpn < rPriv);
    CHECK(rPriv < rOther);

    // 3. Link-local IPv4 host resolution (RFC 3927 169.254.0.0/16)
    CHECK(isLinkLocalDirectIPv4("169.254.1.2"));
    CHECK(!isLinkLocalDirectIPv4("192.168.1.2"));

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

    // 4. Manual access tokens: normalization, validation, and tolerant matching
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

    // 5. Per-boot local management key persistence & safe removal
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

    std::puts("test_direct_network: ALL PASSED");
    return 0;
}
