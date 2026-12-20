#pragma once
// Configurable network endpoints, shared with the macOS and Linux hosts through the
// "network" section of settings.json.
#include "Json.h"
#include <cstdint>
#include <string>
#include <string_view>

namespace tv {

// Tailscale Serve HTTPS port the viewer connects to, and the loopback panel listener
// that the Serve route proxies to. controlServer selects the tailnet control plane
// (official Tailscale or a self-hosted Headscale); tailscaleCLI points at a
// non-default tailscale.exe. Nothing here is hard-coded, so custom port layouts and
// third-party control planes work without recompiling.
inline constexpr uint16_t kNetDefaultHttpsPort = 7443;
inline constexpr uint16_t kNetDefaultLocalPort = 17581;
inline constexpr int kNetMinPort = 1024;
inline constexpr int kNetMaxPort = 65535;
inline constexpr const char* kNetOfficialControlServer = "https://controlplane.tailscale.com";

struct NetworkConfig {
    uint16_t httpsPort = kNetDefaultHttpsPort;
    uint16_t localPort = kNetDefaultLocalPort;
    // Empty means the official Tailscale control plane; otherwise the base URL of a
    // self-hosted control server (for example a Headscale instance).
    std::string controlServer;
    // Empty means the built-in discovery (Program Files / tailscaled service path).
    std::string tailscaleCli;

    bool usesOfficialControlServer() const { return controlServer.empty(); }
    std::string controlServerDisplay() const {
        return controlServer.empty() ? std::string(kNetOfficialControlServer) : controlServer;
    }
};

bool isValidNetPort(int port);

// Empty input clears the value (official control plane). Requires an absolute
// http/https URL without user info, query or fragment; a trailing '/' is trimmed.
bool normalizeControlServer(std::string_view in, std::string& out, std::string* err = nullptr);

// Empty input clears the override. Requires an absolute Windows path (drive letter or
// UNC) that ends in .exe; separators are standardized and '.'/'..' segments resolved.
bool normalizeCliPath(std::string_view in, std::string& out, std::string* err = nullptr);

// Reads settings.json and applies TAILREMOTE_HTTPS_PORT / TAILREMOTE_LOCAL_PORT /
// TAILREMOTE_CONTROL_SERVER / TAILREMOTE_TAILSCALE_CLI overrides.
NetworkConfig loadNetworkConfig();
bool saveNetworkConfig(const NetworkConfig& cfg, std::string* err = nullptr);

// Process-wide copy of the network layout in effect. Handlers keep it current so the
// viewer side (dialling a peer's HTTPS port, WoL relay) and the tailscale CLI lookup
// can read it without threading a config through every call.
void setEffectiveNetworkConfig(const NetworkConfig& cfg);
NetworkConfig effectiveNetworkConfig();
// UTF-8 tailscaleCLI -> UTF-16 for CreateProcessW. Empty means use discovery.
std::wstring effectiveCliPathWide();

// Human-readable Direct Network port rule, e.g.
// "Direct port must be between 1024 and 65535 (excluding 7443, 17581 and 8443)."
void directPortRequirement(uint16_t httpsPort, uint16_t localPort, uint16_t hostPort,
                           std::string& out);

// Viewer-side helpers: peers are reached over the configured Serve HTTPS port.
uint16_t peerHTTPSPort();
std::string peerHTTPSBase(std::string_view dns);

// UTF-16 -> UTF-8 helper for turning a discovered tailscale.exe path into JSON output.
std::string wideToUtf8String(std::wstring_view wide);

// Status block written to /api/status (mirrors the macOS and Linux hosts). `cliResolved`
// is the UTF-8 path of the tailscale binary actually in use, empty when unknown.
void writeNetworkStatus(MutJsonVal payload, const NetworkConfig& cfg, uint16_t directPort,
                        const std::string& cliResolved);

} // namespace tv
