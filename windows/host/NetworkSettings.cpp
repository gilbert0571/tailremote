#include "NetworkSettings.h"
#include "SettingsStore.h"
#include "Json.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <mutex>
#include <vector>
#include <windows.h>

namespace tv {
namespace {

constexpr size_t kNetMaxUrlLen = 256;
constexpr size_t kNetMaxCliLen = 1024;

std::string trimAsciiWs(std::string_view in) {
    size_t begin = 0, end = in.size();
    while (begin < end && (in[begin] == ' ' || in[begin] == '\t' || in[begin] == '\r' || in[begin] == '\n')) ++begin;
    while (end > begin && (in[end - 1] == ' ' || in[end - 1] == '\t' || in[end - 1] == '\r' || in[end - 1] == '\n')) --end;
    return std::string(in.substr(begin, end - begin));
}

bool equalNoCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    }
    return true;
}

bool parsePortDigits(std::string_view text) {
    if (text.empty() || text.size() > 5) return false;
    int value = 0;
    for (char c : text) {
        if (c < '0' || c > '9') return false;
        value = value * 10 + (c - '0');
    }
    return value >= kNetMinPort && value <= kNetMaxPort;
}

std::string envValue(const char* name) {
    char buf[4096];
    DWORD n = GetEnvironmentVariableA(name, buf, DWORD(sizeof(buf) - 1));
    if (n == 0 || n >= sizeof(buf) - 1) return {};
    buf[n] = '\0';
    return std::string(buf);
}

// Lexical standardization (no filesystem access) for backslash-separated Windows paths.
std::string standardizeCliPath(std::string_view in) {
    std::string work(in);
    std::replace(work.begin(), work.end(), '/', '\\');
    const bool unc = work.starts_with(R"(\\)");
    std::vector<std::string> segments;
    size_t pos = 0;
    while (pos < work.size()) {
        size_t next = work.find('\\', pos);
        if (next == std::string::npos) next = work.size();
        std::string segment = work.substr(pos, next - pos);
        pos = next + 1;
        if (segment.empty() || segment == ".") continue;
        if (segment == "..") {
            if (!segments.empty()) segments.pop_back();
            continue;
        }
        segments.push_back(std::move(segment));
    }
    std::string out = unc ? R"(\\)" : std::string();
    for (size_t i = 0; i < segments.size(); ++i) {
        if (i) out.push_back('\\');
        out.append(segments[i]);
    }
    return out;
}

} // namespace

bool isValidNetPort(int port) { return port >= kNetMinPort && port <= kNetMaxPort; }

bool normalizeControlServer(std::string_view in, std::string& out, std::string* err) {
    auto fail = [&](const char* msg) {
        if (err) *err = msg;
        return false;
    };
    const std::string trimmed = trimAsciiWs(in);
    if (trimmed.empty()) {
        out.clear();
        return true;
    }
    if (trimmed.size() > kNetMaxUrlLen) return fail("Control server URL is too long.");
    const size_t sep = trimmed.find("://");
    if (sep == std::string::npos) return fail("Control server must be an http:// or https:// URL.");
    const std::string scheme = trimmed.substr(0, sep);
    if (!equalNoCase(scheme, "https") && !equalNoCase(scheme, "http"))
        return fail("Control server must be an http:// or https:// URL.");
    std::string_view rest(trimmed);
    rest.remove_prefix(sep + 3);
    if (rest.empty() || rest.find("://") != std::string_view::npos)
        return fail("Control server must be a single http:// or https:// URL.");
    // The value is interpolated into command lines and log output, so reject anything
    // that is not part of a plain host[:port][/path] URL. '@' (userinfo), '?', '#',
    // spaces and '%' are deliberately excluded.
    for (unsigned char c : rest) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == '-' || c == '.' || c == '_' || c == ':' || c == '/' || c == '[' || c == ']';
        if (!ok) return fail("Control server URL contains unsupported characters.");
    }
    const size_t slash = rest.find('/');
    std::string_view host = slash == std::string_view::npos ? rest : rest.substr(0, slash);
    if (host.empty()) return fail("Control server URL is missing a host.");
    int brackets = 0;
    std::string_view portPart;
    bool hasPort = false;
    for (size_t i = 0; i < host.size(); ++i) {
        const char c = host[i];
        if (c == '[') {
            if (brackets) return fail("Control server URL has an invalid IPv6 host.");
            brackets = 1;
            continue;
        }
        if (c == ']') {
            if (!brackets) return fail("Control server URL has an invalid IPv6 host.");
            brackets = 0;
            continue;
        }
        if (c == ':' && !brackets) {
            hasPort = true;
            portPart = host.substr(i + 1);
        }
    }
    if (brackets) return fail("Control server URL has an invalid IPv6 host.");
    if (hasPort && !parsePortDigits(portPart)) return fail("Control server port must be between 1024 and 65535.");

    while (rest.size() > 1 && rest.back() == '/') rest.remove_suffix(1);
    out = std::string(scheme) + "://" + std::string(rest);
    // Keep the scheme lower-case so comparisons against the official URL stay reliable.
    std::transform(out.begin(), out.begin() + int(sep + 3), out.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    return true;
}

bool normalizeCliPath(std::string_view in, std::string& out, std::string* err) {
    auto fail = [&](const char* msg) {
        if (err) *err = msg;
        return false;
    };
    const std::string trimmed = trimAsciiWs(in);
    if (trimmed.empty()) {
        out.clear();
        return true;
    }
    if (trimmed.size() > kNetMaxCliLen) return fail("tailscale CLI path is too long.");
    for (unsigned char c : trimmed) {
        if (c < 0x20 || c == 0x7f) return fail("tailscale CLI path contains control characters.");
        if (c == '"' || c == '|' || c == '<' || c == '>' || c == '?' || c == '*' || c == '\'' || c == '`')
            return fail("tailscale CLI path contains unsupported characters.");
    }
    const std::string path = standardizeCliPath(trimmed);
    const bool driveRooted = path.size() >= 3 &&
                             ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) &&
                             path[1] == ':' && path[2] == '\\';
    if (!driveRooted && !path.starts_with(R"(\\)"))
        return fail("tailscale CLI path must be an absolute Windows path.");
    const size_t slash = path.find_last_of('\\');
    const std::string leaf = slash == std::string::npos ? path : path.substr(slash + 1);
    if (leaf.size() < 5 || !equalNoCase(std::string_view(leaf).substr(leaf.size() - 4), ".exe"))
        return fail("tailscale CLI path must point at an .exe file.");
    out = path;
    return true;
}

NetworkConfig loadNetworkConfig() {
    NetworkConfig cfg;
    auto doc = settings::read();
    auto sub = doc["network"];
    if (sub.isObject()) {
        const int https = sub.i32("httpsPort", 0);
        if (isValidNetPort(https)) cfg.httpsPort = static_cast<uint16_t>(https);
        const int local = sub.i32("localPort", 0);
        if (isValidNetPort(local)) cfg.localPort = static_cast<uint16_t>(local);
        cfg.controlServer = trimAsciiWs(sub.str("controlServer"));
        cfg.tailscaleCli = trimAsciiWs(sub.str("tailscaleCLI"));
    }

    // Environment overrides win over the settings file, like the other hosts.
    const std::string httpsEnv = envValue("TAILREMOTE_HTTPS_PORT");
    if (!httpsEnv.empty()) {
        try {
            size_t used = 0;
            const int value = std::stoi(httpsEnv, &used);
            if (used == httpsEnv.size() && isValidNetPort(value)) cfg.httpsPort = static_cast<uint16_t>(value);
        } catch (...) {}
    }
    // Legacy alias kept for the Windows panel/tray harness: TAILREMOTE_LOCAL_PORT wins.
    if (const std::string legacyPanelEnv = envValue("TAILREMOTE_PANEL_PORT"); !legacyPanelEnv.empty()) {
        try {
            size_t used = 0;
            const int value = std::stoi(legacyPanelEnv, &used);
            if (used == legacyPanelEnv.size() && isValidNetPort(value)) cfg.localPort = static_cast<uint16_t>(value);
        } catch (...) {}
    }
    const std::string localEnv = envValue("TAILREMOTE_LOCAL_PORT");
    if (!localEnv.empty()) {
        try {
            size_t used = 0;
            const int value = std::stoi(localEnv, &used);
            if (used == localEnv.size() && isValidNetPort(value)) cfg.localPort = static_cast<uint16_t>(value);
        } catch (...) {}
    }
    const std::string controlEnv = envValue("TAILREMOTE_CONTROL_SERVER");
    if (!controlEnv.empty()) {
        std::string normalized;
        if (normalizeControlServer(controlEnv, normalized)) cfg.controlServer = normalized;
    }
    const std::string cliEnv = envValue("TAILREMOTE_TAILSCALE_CLI");
    if (!cliEnv.empty()) {
        std::string normalized;
        if (normalizeCliPath(cliEnv, normalized)) cfg.tailscaleCli = normalized;
    }
    return cfg;
}

bool saveNetworkConfig(const NetworkConfig& cfg, std::string* err) {
    return settings::update([&](MutJsonVal root) {
        auto sub = root.addObj("network");
        sub.set("httpsPort", cfg.httpsPort)
           .set("localPort", cfg.localPort)
           .set("controlServer", cfg.controlServer)
           .set("tailscaleCLI", cfg.tailscaleCli);
    }, err);
}

namespace {
std::mutex g_netMutex;
NetworkConfig g_effective;
} // namespace

void setEffectiveNetworkConfig(const NetworkConfig& cfg) {
    std::lock_guard lock(g_netMutex);
    g_effective = cfg;
}

NetworkConfig effectiveNetworkConfig() {
    std::lock_guard lock(g_netMutex);
    return g_effective;
}

std::wstring effectiveCliPathWide() {
    const std::string utf8 = effectiveNetworkConfig().tailscaleCli;
    if (utf8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), int(utf8.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring wide(size_t(n), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), int(utf8.size()), wide.data(), n) <= 0)
        return {};
    return wide;
}

uint16_t peerHTTPSPort() {
    const uint16_t port = effectiveNetworkConfig().httpsPort;
    return port ? port : kNetDefaultHttpsPort;
}

std::string peerHTTPSBase(std::string_view dns) {
    if (dns.empty()) return {};
    return "https://" + std::string(dns) + ":" + std::to_string(peerHTTPSPort());
}

std::string wideToUtf8String(std::wstring_view wide) {
    if (wide.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string utf8(size_t(n), '\0');
    if (WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), utf8.data(), n, nullptr, nullptr) <= 0)
        return {};
    return utf8;
}

void writeNetworkStatus(MutJsonVal payload, const NetworkConfig& cfg, uint16_t directPort,
                        const std::string& cliResolved) {
    payload.set("httpsPort", cfg.httpsPort)
           .set("localPort", cfg.localPort)
           .set("directPort", directPort)
           .set("controlServer", cfg.controlServer)
           .set("controlServerDisplay", cfg.controlServerDisplay())
           .set("officialControlServer", cfg.usesOfficialControlServer())
           .set("tailscaleCLI", cfg.tailscaleCli);
    if (!cliResolved.empty()) payload.set("tailscaleCLIResolved", cliResolved);
}

void directPortRequirement(uint16_t httpsPort, uint16_t localPort, uint16_t hostPort, std::string& out) {
    out = std::string("Direct port must be between ") + std::to_string(kNetMinPort) + " and " +
          std::to_string(kNetMaxPort) + " (excluding ";
    std::vector<uint16_t> added;
    auto add = [&](uint16_t port) {
        if (port == 0) return;
        if (std::find(added.begin(), added.end(), port) != added.end()) return;
        if (!added.empty()) out += ", ";
        added.push_back(port);
        out += std::to_string(port);
    };
    add(httpsPort);
    add(localPort);
    add(hostPort);
    out += ").";
}

} // namespace tv
