#pragma once

#include <nlohmann/json.hpp>
#include <filesystem>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

namespace tv {
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Bytes = std::span<unsigned char>;
using View = std::span<const unsigned char>;
constexpr size_t flashSize = 4 * 1024 * 1024;
enum class Firmware { StockProbe, Stock, Stock58, Legacy, VolatileWifi, SavedWifi, Native, Remote, Agents, Direct, Views, Follow, Unified, Urgent, Feedback, Session, Tabs, Adaptive, Flow, Facts, Modes, ModesPatch, Polish, Fixed, Durable, Previous, Oma };
constexpr size_t appSize = 481840;
constexpr size_t legacySize = 326768;
constexpr size_t volatileSize = 365056;
constexpr size_t savedSize = 369344;
constexpr size_t nativeSize = 411104;
constexpr size_t remoteSize = 439232;
constexpr size_t agentsSize = 457296;
constexpr size_t directSize = 457232;
constexpr size_t viewsSize = 664736;
constexpr size_t followSize = 665024;
constexpr size_t unifiedSize = 623696;
constexpr size_t urgentSize = 624544;
constexpr size_t feedbackSize = 625088;
constexpr size_t sessionSize = 627904;
constexpr size_t tabsSize = 628944;
constexpr size_t adaptiveSize = 629776;
constexpr size_t flowSize = 632208;
constexpr size_t factsSize = 633792;
constexpr size_t modesSize = 637216;
constexpr size_t modesPatchSize = 637584;
constexpr size_t polishSize = 638544;
constexpr size_t fixedSize = 638448;
constexpr size_t durableSize = 638864;
constexpr size_t previousSize = 638976;
constexpr size_t omaSize = 649312;
constexpr std::string_view legacyVersion = "0.1.0-dev";
constexpr std::string_view volatileVersion = "0.2.0-dev";
constexpr std::string_view savedVersion = "0.3.0-dev";
constexpr std::string_view nativeVersion = "0.4.0-dev";
constexpr std::string_view remoteVersion = "0.5.0-dev";
constexpr std::string_view agentsVersion = "0.6.0-dev";
constexpr std::string_view directVersion = "0.7.0-dev";
constexpr std::string_view viewsVersion = "0.8.0-dev";
constexpr std::string_view followVersion = "0.8.1-dev";
constexpr std::string_view unifiedVersion = "0.8.2-dev";
constexpr std::string_view urgentVersion = "0.8.3-dev";
constexpr std::string_view feedbackVersion = "0.8.4-dev";
constexpr std::string_view sessionVersion = "0.8.5-dev";
constexpr std::string_view tabsVersion = "0.8.6-dev";
constexpr std::string_view adaptiveVersion = "0.8.7-dev";
constexpr std::string_view flowVersion = "0.8.8-dev";
constexpr std::string_view factsVersion = "0.8.9-dev";
constexpr std::string_view modesVersion = "0.9.0-dev";
constexpr std::string_view modesPatchVersion = "0.9.1-dev";
constexpr std::string_view polishVersion = "0.9.2-dev";
constexpr std::string_view fixedVersion = "0.9.3-dev";
constexpr std::string_view durableVersion = "0.9.4-dev";
constexpr std::string_view previousVersion = "0.9.5-dev";
constexpr std::string_view omaVersion = "1.0.0";
extern const std::string_view durableSha256;
extern const std::string_view fixedSha256;
extern const std::string_view polishSha256;
extern const std::string_view modesPatchSha256;
extern const std::string_view modesSha256;
extern const std::string_view factsSha256;
extern const std::string_view flowSha256;
extern const std::string_view adaptiveSha256;
extern const std::string_view tabsSha256;
extern const std::string_view sessionSha256;
extern const std::string_view feedbackSha256;
extern const std::string_view urgentSha256;
extern const std::string_view unifiedSha256;
extern const std::string_view followSha256;
extern const std::string_view viewsSha256;
extern const std::string_view directSha256;
extern const std::string_view agentsSha256;
extern const std::string_view remoteSha256;
constexpr bool compatibleProfile(Firmware source) {
    return source == Firmware::SavedWifi || source == Firmware::Native ||
           source == Firmware::Remote || source == Firmware::Agents || source == Firmware::Direct ||
           source == Firmware::Views || source == Firmware::Follow ||
           source == Firmware::Unified || source == Firmware::Urgent ||
           source == Firmware::Feedback || source == Firmware::Session ||
           source == Firmware::Tabs || source == Firmware::Adaptive ||
           source == Firmware::Flow || source == Firmware::Facts ||
           source == Firmware::Modes || source == Firmware::ModesPatch ||
           source == Firmware::Polish || source == Firmware::Fixed || source == Firmware::Durable || source == Firmware::Previous || source == Firmware::Oma;
}
extern const std::string_view nativeSha256;
extern const std::string_view savedSha256;
extern const std::string_view volatileSha256;
extern const std::string_view legacySha256;
struct ImagePin {
    size_t size;
    std::string_view digest;
};
// Earlier local 1.0.0 builds are recognized sources, never install targets.
extern const ImagePin earlierOma[6];
extern const std::string_view omaSha256;
constexpr unsigned bootRate = 115200;
constexpr size_t idLength = 32;

struct Error : std::runtime_error {
    using runtime_error::runtime_error;
};
struct TransferError : Error {
    using Error::Error;
};
inline void require(bool ok, const char* code) {
    if (!ok)
        throw Error(code);
}

void emit(Json event);
std::string hash(View data);
void validateId(std::string_view id);
void checkApp(View image, Firmware firmware);
Firmware identifyHello(const Json& msg, std::string_view kind = "hello");
void validateBoard(const Json& hello, Firmware expected);
std::string deviceId(uint32_t mac0, uint32_t mac1, uint32_t mac3);
extern const std::string_view previousSha256;

size_t imageSize(Firmware firmware);
std::string_view imageHash(Firmware firmware);
Json detect();
Json network(std::span<char*> args);
void listRecovery(Json& result);
int brightness(std::string_view level);
std::string timezoneRule();
Json clockRequest(const Json& profile);
Json syncProfile(std::span<char*> args);
Json info(const fs::path& port, const Json& profile, std::string expectedId = {});
Json restoreUsb(const fs::path& port, const fs::path& package, const std::string& id, bool resume);
Json installUsb(const fs::path& port, const fs::path& package, const fs::path& image,
                const std::string& id, const Json& profile, std::string_view operation);
} // namespace tv
