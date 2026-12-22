#pragma once
#include <cstdint>
#include "Json.h"
#include "NetworkSettings.h"
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tv {

struct DirectConfig {
    static constexpr uint16_t kDefaultPort = 8444;
    bool enabled = false;
    bool tokenPinned = false;
    uint16_t port = kDefaultPort;
    std::string token;
};

struct DirectInterface {
    std::string name;
    std::string address;
    std::string label;
};

inline constexpr std::string_view kManualDirectTokenRequirement =
    "Access token must be 6-32 letters or digits (a 6-character token cannot contain O, I, or L).";
inline constexpr std::string_view kDirectPinnedTokenConflict =
    "Access token is fixed. Release the fixed token before generating a new one.";

// Port rules. The 4-argument form adds the configured Tailscale Serve HTTPS port, the
// loopback listener port and the live host listener port to the reserved set; the
// single-argument form keeps the built-in defaults (7443 / 17581).
bool isValidDirectPort(int port);
bool isValidDirectPort(int port, uint16_t httpsPort, uint16_t localPort, uint16_t hostPort = 0);
std::string generateDirectToken(std::string* err = nullptr);
bool isShortDirectToken(std::string_view token);
std::string normalizeShortDirectCandidate(std::string_view candidate);
bool isValidManualDirectToken(std::string_view token);
std::optional<std::string> normalizeManualDirectCandidate(std::string_view candidate);
std::optional<std::string> normalizedManualDirectToken(std::string_view candidate);
bool directTokenMatches(std::string_view candidate, std::string_view expected);
bool constantTimeEqual(std::string_view a, std::string_view b);

// `net` (optional) carries the configured port layout used to validate a saved port.
DirectConfig parseDirectConfig(JsonVal root, bool tailscaleInstalled, const NetworkConfig& net = {});
DirectConfig loadDirectConfig();
DirectConfig loadDirectConfig(const NetworkConfig& net);
bool saveDirectConfig(const DirectConfig& cfg, std::string* err = nullptr);

bool isExcludedDirectIPv4(std::string_view ip);
bool isLinkLocalDirectIPv4(std::string_view ip);
int directInterfaceRank(const DirectInterface& item, uint32_t ifType, bool isHardware, bool hasGateway);

std::vector<DirectInterface> listDirectInterfaces();
std::string resolveDirectHostIP(const std::string& hostHeader, const std::string& clientIP);
std::string resolveDirectHostIP(const std::string& hostHeader,
                                const std::string& clientIP,
                                const std::vector<DirectInterface>& active,
                                const std::vector<DirectInterface>& linkLocal);
std::string directBaseURL(const std::string& ip, uint16_t port);
std::string directShareURL(const std::string& ip, uint16_t port, const std::string& token);
std::string directQRURL(const std::string& ip, uint16_t port, const std::string& token);
void writeDirectStatus(MutJsonVal out, const DirectConfig& cfg, const std::string& error, bool includeToken);
MutJsonDoc directStatusDoc(const DirectConfig& cfg, const std::string& error, bool includeToken);

} // namespace tv
