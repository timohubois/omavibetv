#include "usb.hpp"
#include "telemetry.hpp"
#ifdef OMAVIBETV_USB_INSTALL
#include "stock.hpp"
#include <openssl/hmac.h>
#endif
#include <algorithm>
#include <arpa/inet.h>
#include <cstdio>
#include <curl/curl.h>
#include <glib.h>
#include <fstream>
#include <ctime>
#include <memory>
#include <netdb.h>
#include <sys/random.h>
#include "private_pipe.hpp"
#include <thread>
#include <unistd.h>
#ifndef OMAVIBETV_SIMULATED
#include <NetworkManager.h>
#endif

namespace tv {
namespace {
using namespace std::chrono_literals;
struct Credentials {
    std::string ssid, key;
};

// Only the explicitly confirmed USB operation can reach NetworkManager. Do not
// involve a shell, logs or command-line arguments in transferring a PSK.
Credentials currentNetwork() {
#ifdef OMAVIBETV_SIMULATED
    return {"test-network", "synthetic-test-key"};
#else
    std::unique_ptr<NMClient, decltype(&g_object_unref)> client(nm_client_new(nullptr, nullptr),
                                                                g_object_unref);
    require(client != nullptr, "wifi_unavailable");
    const auto *active = nm_client_get_active_connections(client.get());
    NMRemoteConnection *network = nullptr;
    for (unsigned i = 0; i < active->len; ++i) {
        auto *connection = NM_ACTIVE_CONNECTION(active->pdata[i]);
        if (nm_active_connection_get_state(connection) != NM_ACTIVE_CONNECTION_STATE_ACTIVATED ||
            g_strcmp0(nm_active_connection_get_connection_type(connection),
                      NM_SETTING_WIRELESS_SETTING_NAME))
            continue;
        require(!network, "wifi_unavailable");
        network = nm_active_connection_get_connection(connection);
    }
    require(network, "wifi_unavailable");
    auto *wireless = nm_connection_get_setting_wireless(NM_CONNECTION(network));
    auto *security = nm_connection_get_setting_wireless_security(NM_CONNECTION(network));
    require(wireless && security &&
                !g_strcmp0(nm_setting_wireless_security_get_key_mgmt(security), "wpa-psk") &&
                (!nm_setting_wireless_get_mode(wireless) ||
                 !g_strcmp0(nm_setting_wireless_get_mode(wireless), NM_SETTING_WIRELESS_MODE_INFRA)),
            "wifi_unsupported");
    auto *ssid = nm_setting_wireless_get_ssid(wireless);
    require(ssid, "wifi_unavailable");
    constexpr auto section = NM_SETTING_WIRELESS_SECURITY_SETTING_NAME;
    std::unique_ptr<GVariant, decltype(&g_variant_unref)> secrets(
        nm_remote_connection_get_secrets(network, section, nullptr, nullptr), g_variant_unref);
    require(secrets != nullptr, "wifi_unavailable");
    std::unique_ptr<GVariant, decltype(&g_variant_unref)> values(
        g_variant_lookup_value(secrets.get(), section, G_VARIANT_TYPE_VARDICT), g_variant_unref);
    const char *key = nullptr;
    require(values && g_variant_lookup(values.get(), NM_SETTING_WIRELESS_SECURITY_PSK, "&s", &key),
            "wifi_unavailable");
    return {{static_cast<const char *>(g_bytes_get_data(ssid, nullptr)), g_bytes_get_size(ssid)},
            key};
#endif
}

std::string hex(std::string_view bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    for (unsigned char c : bytes) {
        result += digits[c >> 4];
        result += digits[c & 15];
    }
    return result;
}

} // namespace

// TZif v2+ stores a POSIX rule in its final newline-delimited field.
std::string timezoneRule() {
    std::ifstream tz("/etc/localtime", std::ios::binary | std::ios::ate);
    require(tz && tz.tellg() > 0 && tz.tellg() < 65536, "unsupported_zone");
    std::string data(size_t(tz.tellg()), '\0');
    require(tz.seekg(0).read(data.data(), data.size()) && data.starts_with("TZif") &&
                data.back() == '\n',
            "unsupported_zone");
    data.pop_back();
    auto rule = data.substr(data.rfind('\n') + 1);
    require(!rule.empty() && rule.size() <= 80 &&
                rule.find_first_not_of(
                    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-,:./<>") ==
                    rule.npos,
            "unsupported_zone");
    return rule;
}

namespace {
bool privateIp(const std::string &ip) {
    in_addr address{};
    if (ip.size() > 15 || ip.find('\0') != ip.npos || inet_pton(AF_INET, ip.c_str(), &address) != 1)
        return false;
    const auto n = ntohl(address.s_addr);
#ifdef OMAVIBETV_SIMULATED
    return n == INADDR_LOOPBACK;
#else
    return (n >> 24) == 10 || (n >> 20) == 0xac1 || (n >> 16) == 0xc0a8;
#endif
}

Json pair(std::span<char *> args) {
    require(args.size() == 11 && std::string_view(args[4]) == "--save-current-wifi",
            "confirmation_required");
    const std::string id(args[2]);
    validateId(id);
    auto profile = syncProfile(args.subspan(5));
    profile["brightness"] = brightness(args[3]);
    privatePipe(STDOUT_FILENO);
    const auto zone = timezoneRule();
    Json result;
    withSession(args[1], 460800, false, [&](Session &session) {
        require(session.id == id, "wrong_device");
        require(session.source == Firmware::Oma, "wifi_firmware_required");
        verifyApplication(session);
        validateBoard(session.restart(), Firmware::Oma);
        require(syncAfterBoot(session, profile), "sync_unconfirmed");
        checkCancellation();
        auto credentials = currentNetwork();
        auto valid = [](const std::string &s, size_t min, size_t max) {
            return s.size() >= min && s.size() <= max &&
                   std::none_of(s.begin(), s.end(),
                                [](unsigned char c) { return c < 32 || c == 127; });
        };
        require(valid(credentials.ssid, 1, 32) && valid(credentials.key, 8, 64),
                "wifi_unsupported");
        if (credentials.key.size() == 64) {
            require(credentials.key.find_first_not_of("0123456789abcdefABCDEF") ==
                        std::string::npos,
                    "wifi_unsupported");
            for (char &c : credentials.key)
                c = std::tolower(c);
        }
        char bytes[32];
        require(getrandom(bytes, sizeof(bytes), 0) == sizeof(bytes), "random_failed");
        const auto token = hex({bytes, sizeof(bytes)});
        checkCancellation();
        auto reply = session.exchange({{"kind", "request"},
                                       {"op", "join"},
                                       {"ssid", hex(credentials.ssid)},
                                       {"key", hex(credentials.key)},
                                       {"zone", zone},
                                       {"device", id},
                                       {"token", token}});
        const auto deadline = std::chrono::steady_clock::now() + 25s;
        while (true) {
            require(identifyHello(reply, "applied") == Firmware::Oma, "wifi_failed");
            auto ip = reply.value("ip", "");
            if (!ip.empty()) {
                require(privateIp(ip), "wifi_unsupported");
                checkCancellation();
                const auto saved = session.exchange({{"kind", "request"}, {"op", "saveWifi"}});
                require(identifyHello(saved, "applied") == Firmware::Oma &&
                            saved.value("wifiSaved", false) && saved.value("ip", "") == ip,
                        "wifi_storage_failed");
                // The paired client receives its session token via its private stdout pipe only.
                result = {{"device", id},
                          {"wifiSaved", true},
                          {"ip", ip},
                          {"token", token},
                          {"brightness", profile["brightness"]}};
                return;
            }
            checkCancellation();
            if (std::chrono::steady_clock::now() >= deadline) {
                session.exchange({{"kind", "request"}, {"op", "disconnect"}});
                throw Error("wifi_failed");
            }
            std::this_thread::sleep_for(500ms);
            reply = session.exchange({{"kind", "request"}, {"op", "status"}});
        }
    });
    return result;
}

constexpr size_t replyLimit = 1024;

size_t collect(char *data, size_t size, size_t count, void *context) {
    auto &result = *static_cast<std::string *>(context);
    if (size * count > replyLimit - result.size())
        return 0;
    result.append(data, size * count);
    return size * count;
}

class LanRequest {
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers{nullptr, curl_slist_free_all};
    std::string response;
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle{curl_easy_init(), curl_easy_cleanup};

  public:
    LanRequest(const std::string& ip, const char* path, long timeout) {
        require(privateIp(ip), "invalid_address");
        require(handle != nullptr, "lan_failed");
        std::string url = "http://" + ip;
#ifdef OMAVIBETV_SIMULATED
        const char* port = getenv("TEST_PORT");
        require(port && strlen(port) <= 5 && strspn(port, "0123456789") == strlen(port),
                "invalid_address");
        url += std::string(":") + port;
#endif
        url += path;
        response.reserve(replyLimit);
        option(CURLOPT_PROXY, "");
        option(CURLOPT_URL, url.c_str());
        option(CURLOPT_TIMEOUT_MS, timeout);
        option(CURLOPT_CONNECTTIMEOUT_MS, 800L);
        option(CURLOPT_WRITEFUNCTION, collect);
        option(CURLOPT_WRITEDATA, &response);
    }

    void option(CURLoption key, auto value) {
        require(curl_easy_setopt(handle.get(), key, value) == CURLE_OK, "lan_failed");
    }

    void header(const char* line) {
        auto* list = curl_slist_append(headers.get(), line);
        require(list, "lan_failed");
        if (!headers) headers.reset(list);
    }

    void post(std::string_view token, std::string_view body) {
        if (!token.empty()) header(std::string("Authorization: Bearer ").append(token).c_str());
        option(CURLOPT_HTTPHEADER, headers.get());
        option(CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(body.size()));
        option(CURLOPT_POSTFIELDS, body.data());
    }

    CURLcode perform() { return curl_easy_perform(handle.get()); }

    long status() const {
        long result = 0;
        require(curl_easy_getinfo(handle.get(), CURLINFO_RESPONSE_CODE, &result) == CURLE_OK, "lan_failed");
        return result;
    }

    curl_off_t uploaded() const {
        curl_off_t result = 0;
        require(curl_easy_getinfo(handle.get(), CURLINFO_SIZE_UPLOAD_T, &result) == CURLE_OK, "lan_failed");
        return result;
    }

    Json json() const { return Json::parse(response, nullptr, false); }
};

Json http(const std::string& ip, std::string_view token = {}, const Json& request = nullptr, long timeout = 1800) {
    const bool control = !token.empty();
    const bool pairing = !control && !request.is_null();
    LanRequest transfer(ip, control ? "/api/v1/control" : pairing ? "/api/v1/pair" : "/api/v1/info", timeout);
    std::string body;
    if (control || pairing) {
        body = request.dump();
        require(body.size() <= 255, "command_rejected");
        transfer.header("Content-Type: application/json");
        transfer.post(token, body);
    }
    require(transfer.perform() == CURLE_OK, "lan_failed");
    const auto status = transfer.status();
    if ((pairing || (control && request.value("op","") == "allow")) && status == 429) throw Error("pairing_busy");
    if (pairing && status != 200) throw Error("pairing_failed");
    if (control && status == 401) throw Error("access_revoked");
    if (control && status == 500 && request.value("op","") == "viewPrefs") throw Error("settings_save_failed");
    if (control && status >= 400) throw Error("command_rejected");
    require(status == 200, "lan_failed");
    auto json = transfer.json();
    require(json.is_object(), "lan_failed");
    return json;
}

// Only send a credential after checking the product, API and identity.
// This prevents accidents, not impersonation on an untrusted LAN.
struct Capabilities {
    bool supported = false, ready = false, urgent = false, weekday = false, night = false;
};

std::string locate(const std::string &ip, std::string &id, Capabilities& caps,
                   bool allowRediscovery = false, long timeout = 1800) {
    auto matches = [&](const std::string& candidate) {
        try {
            auto info = http(candidate, {}, nullptr, timeout);
            if (info["product"] != "omavibetv" || info["api"] != 1 || !info["device"].is_string())
                return false;
            const auto actual = info["device"].get<std::string>();
            validateId(actual);
            caps.urgent = info["urgent"] == true;
            caps.weekday = info["weekday"] == true;
            caps.night = info["night"] == true;
            caps.supported = info["preview"] == true && info.contains("challenge") && info["challenge"].is_boolean();
            caps.ready = caps.supported && info["challenge"] == true;
            if (id == "auto") id = actual;
            return actual == id;
        } catch (const Error &) {
            return false;
        }
    };
    if (ip != "auto") {
        require(privateIp(ip), "invalid_address");
        if (matches(ip)) return ip;
        if (!allowRediscovery) throw Error("lan_failed");
    }
#ifndef OMAVIBETV_SIMULATED
    addrinfo hints{}, *list = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (!getaddrinfo("omavibetv.local", nullptr, &hints, &list)) {
        std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> guard(list, freeaddrinfo);
        char address[INET_ADDRSTRLEN];
        for (auto *p = list; p; p = p->ai_next) {
            if (inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in *>(p->ai_addr)->sin_addr,
                          address, sizeof(address)) && ip != address && privateIp(address) &&
                matches(address)) return address;
        }
    }
#endif
    throw Error("lan_failed");
}

Json manageWifi(std::span<char*> args) {
    const std::string_view op(args[0]);
    const bool invite = op == "invite", enable = op == "wifi-on";
    require(invite ? args.size() == 3 : args.size() == 4 &&
                std::string_view(args[3]) == (enable ? "--confirm-wifi-on" : "--confirm-forget"),
            "confirmation_required");
    std::string ip;
    const std::string id(args[2]);
    validateId(id);
    withSession(args[1], 460800, false, [&](Session& s) {
        require(s.id == id, "wrong_device");
        require(s.source == Firmware::Oma, "wifi_firmware_required");
        verifyApplication(s);
        auto boot = s.restart();
        validateBoard(boot, Firmware::Oma);
        checkCancellation();
        if (invite || enable) {
            require(boot.value("wifiSaved", false), "wifi_unavailable");
            const auto deadline = std::chrono::steady_clock::now() + 25s;
            while (boot.value("ip", "").empty()) {
                require(std::chrono::steady_clock::now() < deadline, "wifi_unavailable");
                std::this_thread::sleep_for(500ms);
                checkCancellation();
                boot = s.exchange({{"op","status"},{"kind","request"}});
                require(identifyHello(boot, "applied") == Firmware::Oma, "wifi_unavailable");
            }
            ip = boot.at("ip");
            require(privateIp(ip), "invalid_address");
            // Enabling Wi-Fi only reboots and waits for the saved network.
            if (enable) {
                require(boot.value("wifiSaved", false), "wifi_unavailable");
                return;
            }
            auto reply = s.exchange({{"op","invite"},{"kind","request"}});
            require(identifyHello(reply,"applied") == Firmware::Oma && reply.at("ip") == ip, "wifi_unavailable");
            return;
        }
        auto reply = s.exchange({{"op","forgetWifi"},{"kind","request"}});
        require(identifyHello(reply, "applied") == Firmware::Oma &&
                reply.at("wifiSaved") == false, "wifi_storage_failed");
    });
    if (invite) return {{"device",id},{"ip",ip},{"invited",true}};
    if (enable) return {{"device",id},{"ip",ip},{"wifiSaved",true}};
    return {{"device",id}};
}

bool wifiAction(const Json& op) {
    return op == "wifiOff" || op == "forgetNetwork";
}

Json signal(std::string_view action, [[maybe_unused]] bool& needsPin, [[maybe_unused]] bool autoLocation) {
    if (action == "status") return {{"op","hello"}};
    if (action == "system" || action == "agents" || action == "weather") {
#ifndef OMAVIBETV_SIMULATED
        return telemetry(action, &needsPin, autoLocation);
#else
        if (action == "weather" && !autoLocation)
            return {{"op","weather"},{"place","Example"},{"now",4},{"unit","C"},{"code",2},
                    {"weekday",4},{"night",true},{"forecast","1,6,61,-2,3,3,0,4,0"}};
        if (action == "agents") return Json::array({"cursor|Cursor #1*|Pro|Monthly,30,3600|Auto,82,3600",
            "deepseek|DeepSeek||Balance USD 10.00|", "local|Local||Today 120k|"});
        throw Error("data_unavailable");
#endif
    }
    if (!action.starts_with("{"))
        return {{"op","brightness"},{"percent",brightness(action)}};
    require(action.size() <= 230, "command_rejected");
    unsigned keys = 0;
    auto body = Json::parse(action, [&](int depth, Json::parse_event_t event, Json&) {
        if (depth == 1 && event == Json::parse_event_t::key) ++keys;
        return true;
    }, false);
    require(body.is_object() && body.contains("op"), "command_rejected");
    const auto& op = body.at("op");
    require((wifiAction(op) && keys == 2 && body.size() == 2 && body.contains("confirmed") &&
             body.at("confirmed") == true) ||
            (op == "otaCancel" && body.size() == 1) || op == "view" || op == "viewPrefs" || op == "webPreview" || op == "webSession" || op == "restart" || op == "allow" || op == "revoke" ||
            (op == "preferences" && (!body.contains("lockFollow") || body.at("lockFollow").is_boolean())) ||
            (op == "lock" && body.size() == 2 && body.contains("locked") && body.at("locked").is_boolean()) ||
            ((op == "system" || op == "agents" || op == "weather") && body.size()==2 &&
             body.contains("clear") && body.at("clear") == true), "command_rejected");
    return body;
}

std::string canonicalSha(std::string_view sha, const char* error) {
    require(sha.size() == 64 && sha.find_first_not_of("0123456789abcdefABCDEF") == sha.npos, error);
    std::string lower(sha);
    for (auto& ch : lower)
        if (ch >= 'A' && ch <= 'F') ch += 'a' - 'A';
    return lower;
}

std::string applicationSha(const Json& reply, const char* error) {
    if (!reply.contains("appSha256")) return {};
    const auto& sha = reply.at("appSha256");
    require(sha.is_string(), error);
    return canonicalSha(sha.get_ref<const std::string&>(), error);
}

bool earlierApplication(std::string_view sha) {
    return std::ranges::any_of(earlierOma, [&](const ImagePin& pin) { return pin.digest == sha; });
}

bool validSsidHex(std::string_view ssid) {
    // Network names are arbitrary bytes. Decode for presentation only in the UI.
    return !ssid.empty() && ssid.size() <= 64 && !(ssid.size() % 2) &&
           ssid.find_first_not_of("0123456789abcdef") == ssid.npos;
}

Json resultFor(const Json& reply, const std::string& id, const std::string& ip, std::string_view bearer = {}) {
    require(reply.contains("device") && reply.at("device") == id &&
            reply.contains("brightness") && reply.at("brightness").is_number_unsigned() &&
            reply.at("brightness") <= 100 && reply.contains("clockSet") &&
            reply.at("clockSet").is_boolean(), "lan_failed");
    Json result{{"device", id}, {"ip",ip}};
    const auto sha = bearer.empty() ? std::string{} : applicationSha(reply, "lan_failed");
    if (!bearer.empty()) {
        require(sha != bearer, "lan_failed");  // Do not reflect a credential as an application hash.
        if (!sha.empty()) result["applicationSha256"] = sha;
        if (reply.contains("ssidHex")) {
            const auto& ssid = reply.at("ssidHex");
            require(ssid.is_string(), "lan_failed");
            const auto& encoded = ssid.get_ref<const std::string&>();
            require(encoded != bearer && validSsidHex(encoded), "lan_failed");
            privatePipe(STDOUT_FILENO);
            result["ssidHex"] = ssid;
        }
        result["ota"] = sha.empty() ? "usb" : sha == omaSha256 ? "current" :
                        earlierApplication(sha) ? "available" : "unknown";
    }
    for (const auto* key : {"brightness", "workspace", "rotation", "available", "font", "fontOverride", "pairing", "clock", "agentPage", "agentPages", "signal",
                            "viewIndex", "viewCount", "viewKind"}) {
        if (!reply.contains(key)) continue;
        require(reply.at(key).is_number_integer(), "lan_failed");
        result[key] = reply.at(key);
    }
    if (reply.contains("webRequest")) {
        const auto& request = reply.at("webRequest");
        require(request.is_number_unsigned() && (request == 0 || (request >= 100000 && request <= 999999)), "lan_failed");
        result["webRequest"] = request;
    }
    for (const auto* key : {"webSession","sessionPreview","phone","desktop","power","clockSet","follow","lockFollow","locked","saveFailed","wifiSaved","pairDesktop","hour12","preview","duo","setup"}) {
        if (!reply.contains(key)) continue;
        require(reply.at(key).is_boolean(), "lan_failed");
        result[key] = reply.at(key);
    }
    for (std::string_view key : {"layouts", "intervals", "resumeIntervals", "visible"}) {
        if (!reply.contains(key)) continue;
        const auto& values = reply.at(key);
        require(values.is_array() && values.size() == 4, "lan_failed");
        for (const auto& value : values) {
            require(value.is_number_unsigned() && value <= 30, "lan_failed");
            if (key == "resumeIntervals")
                require(value == 5 || value == 10 || value == 15 || value == 30, "lan_failed");
        }
        result[key] = values;
    }
    if (reply.contains("colors")) {
        const auto colors = reply.value("colors", "");
        require((colors.size() == 24 || colors.size() == 30) && colors.find_first_not_of("0123456789abcdefABCDEF") == colors.npos, "lan_failed");
        result["colors"] = colors;
    }
    if (reply.contains("firmware")) {
        const auto& version = reply.at("firmware");
        const bool supportsModes = version == omaVersion || version == previousVersion || version == durableVersion || version == fixedVersion || version == polishVersion ||
                                   version == modesPatchVersion || version == modesVersion;
        const bool knownVersion = supportsModes || version == factsVersion || version == flowVersion ||
                                  version == adaptiveVersion;
        require(knownVersion || (!sha.empty() && version.is_string()), "wifi_firmware_required");
        if (knownVersion && version != adaptiveVersion)
            require(reply.contains("lockFollow") && reply.contains("locked") &&
                    reply.contains("saveFailed") && reply.contains("resumeIntervals"), "lan_failed");
        if (supportsModes) {
            require(reply.contains("mode") && reply.contains("workspaceSeconds") &&
                    reply.contains("viewToken") && reply.contains("rotation"), "lan_failed");
            const auto& mode = reply.at("mode");
            const auto& seconds = reply.at("workspaceSeconds");
            const auto& token = reply.at("viewToken");
            require(mode.is_number_unsigned() && mode <= 2u &&
                    seconds.is_number_unsigned() && (seconds == 5 || seconds == 10 || seconds == 30 || seconds == 60) &&
                    token.is_number_unsigned() && token >= 1u && token <= 2147483647u &&
                    reply.at("rotation") == (mode == 2 ? seconds : Json(0)), "lan_failed");
            result["mode"] = mode;
            result["workspaceSeconds"] = seconds;
            result["viewToken"] = token;
        }
        if (knownVersion) result["firmware"] = version;
    }
    return result;
}

#ifdef OMAVIBETV_USB_INSTALL
struct OtaCredentials {
    char bearer[64], code[20];
    ~OtaCredentials() {
        OPENSSL_cleanse(bearer, sizeof(bearer));
        OPENSSL_cleanse(code, sizeof(code));
    }
};

template <size_t length>
void readPrivateLine(char (&line)[length], std::string_view alphabet, const char* error) {
    for (auto& ch : line) {
        const int byte = std::fgetc(stdin);
        require(byte != EOF && alphabet.find(static_cast<char>(byte)) != alphabet.npos, error);
        ch = static_cast<char>(byte);
    }
    require(std::fgetc(stdin) == '\n', error);
}

std::string installedRecoveryKey(const std::string& id) {
    Json ledger{{"pending", Json::array()}, {"recoverable", Json::array()}};
    listRecovery(ledger);
    const auto& installed = ledger.at("recoverable");
    require(std::ranges::find(installed, Json(id)) != installed.end(), "ota_recovery");
    // listRecovery rejects conflicting (including pending) markers for this ID.
    return ledger.at("recoveryByDevice").at(id).get<std::string>();
}

stock::Images otaRecovery(const std::string& id, const stock::Backup* expected = nullptr) try {
    const auto key = installedRecoveryKey(id);
    const auto path = stock::recoveryDir() / ("omavibetv-stock-" + key + ".zip");
    auto recovery = stock::load(path);
    require(recovery.backup.key() == key && (recovery.backup.device.empty() || recovery.backup.device == id) &&
                (!expected || recovery.backup == *expected), "ota_recovery");
    stock::requireStoredRecovery(path, recovery.backup);
    require(installedRecoveryKey(id) == key, "ota_recovery");
    return recovery;
} catch (const Error&) {
    throw Error("ota_recovery");
} catch (const fs::filesystem_error&) {
    throw Error("ota_recovery");
}

const Json statusRequest{{"kind", "request"}, {"op", "hello"}};

void requireOtaSource(const Json& status, const std::string& id, const std::string& source) {
    const Json missing;
    auto field = [&](const char* key) -> const Json& {
        const auto value = status.find(key);
        return value == status.end() ? missing : *value;
    };
    require(field("device") == id && applicationSha(status, "ota_failed") == source &&
                field("desktop") == true && field("wifiSaved") == true &&
                field("locked") == false && field("setup") == false &&
                field("pairing").is_number_unsigned() && field("pairing") == 0 &&
                (!status.contains("pairDesktop") || field("pairDesktop") == false) &&
                (!status.contains("webRequest") || (field("webRequest").is_number_unsigned() && field("webRequest") == 0)) &&
                field("saveFailed") == false && field("power") == true,
            "ota_failed");
}

void sendOta(const std::string& ip, std::string_view token, std::string_view code,
             const std::string& source, const std::string& target, View image) {
    const auto transition = source + target;
    unsigned char mac[32];
    unsigned length = 0;
    require(HMAC(EVP_sha256(), code.data(), static_cast<int>(code.size()),
                 reinterpret_cast<const unsigned char*>(transition.data()), transition.size(), mac, &length) &&
                length == sizeof(mac), "ota_failed");
    auto body = target + hex({reinterpret_cast<const char*>(mac), sizeof(mac)});
    OPENSSL_cleanse(mac, sizeof(mac));
    body.append(reinterpret_cast<const char*>(image.data()), image.size());

    LanRequest transfer(ip, "/api/v1/update", 110000);
    transfer.option(CURLOPT_HTTP_VERSION, static_cast<long>(CURL_HTTP_VERSION_1_1));
    transfer.header("Content-Type: application/octet-stream");
    transfer.header("Expect:");
    transfer.post(token, body);
    // This is a new easy handle on a fresh connection, with no redirects or
    // authentication negotiation. Never replay a physical authorization.
    const auto result = transfer.perform();
    const auto status = transfer.status();
    // A valid 200 acknowledgment and a missing/malformed one are equally
    // inconclusive: only a fresh authenticated boot at the target is success.
    // An explicit rejection or an incomplete upload cannot stage the image.
    require((status == 200 || (status == 0 && result != CURLE_OK)) &&
                transfer.uploaded() == static_cast<curl_off_t>(body.size()), "ota_failed");
}

bool confirmOta(const std::string& ip, std::string& id, std::string_view token, const std::string& target) {
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + 50s;
    auto timeout = [&] {
        return std::min(1800L, static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                   deadline - Clock::now()).count()));
    };
    while (true) {
        const auto budget = timeout();
        if (budget <= 0) break;
        try {
            // Confirm the same product and ID before sending credentials on
            // each new connection, even if another device takes over the IP.
            Capabilities caps;
            locate(ip, id, caps, false, budget);
            const auto timeLeft = timeout();
            if (timeLeft <= 0) break;
            const auto reply = http(ip, token, statusRequest, timeLeft);
            if (reply.contains("device") && reply.at("device") == id &&
                reply.contains("desktop") && reply.at("desktop") == true &&
                applicationSha(reply, "ota_failed") == target)
                return true;
        } catch (const Error&) {
            // Losing the LAN connection is expected during reboot.
        }
        std::this_thread::sleep_until(std::min(deadline, Clock::now() + 1s));
    }
    return false;
}

Json ota(std::span<char*> args, bool requestCode) {
    require(requestCode ? args.size() == 6 : args.size() == 7 && std::string_view(args[6]) == "--confirm-ota",
            requestCode ? "usage" : "confirmation_required");
    std::string id(args[1]);
    validateId(id);
    const auto source = canonicalSha(args[3], "ota_failed");
    const auto target = canonicalSha(args[4], "ota_failed");
    require(target == omaSha256 && source != target && earlierApplication(source), "ota_failed");

    OtaCredentials credentials;
    privatePipe(STDIN_FILENO);
    readPrivateLine(credentials.bearer, "0123456789abcdef", "private_pipe_required");
    const std::string_view token(credentials.bearer, sizeof(credentials.bearer));
    if (!requestCode) {
        readPrivateLine(credentials.code, "0123456789ABCDEFGHJKMNPQRSTVWXYZ", "ota_failed");
        require(std::fgetc(stdin) == EOF && std::feof(stdin), "ota_failed");
    }

    const auto recovery = otaRecovery(id);
    const auto custom = stock::loadInstall(recovery, args[5]);
    {
        stock::MemoryTarget rehearsal(&recovery);
        stock::restore(custom, rehearsal.id, rehearsal, false, false);
        stock::restore(recovery, rehearsal.id, rehearsal, false, false);
    }
    Capabilities caps;
    const auto ip = locate(args[2], id, caps, true);
    requireOtaSource(http(ip, token, statusRequest), id, source);
    // Check again after discovery/authentication. The package must still be
    // restorable under the same exact installed receipt before either POST.
    otaRecovery(id, &recovery.backup);
    checkCancellation();
    Json result{{"operation", args[0]}, {"device", id}};
    if (requestCode) {
        const auto reply = http(ip, token, {{"kind", "request"}, {"op", "otaCode"}});
        require(reply.contains("device") && reply.at("device") == id &&
                    reply.contains("otaCode") && reply.at("otaCode") == true, "ota_failed");
    } else {
        sendOta(ip, token, {credentials.code, sizeof(credentials.code)}, source, target, custom.firmware);
        require(confirmOta(ip, id, token, target), "ota_unconfirmed");
        result["applicationSha256"] = target;
    }
    return result;
}
#endif
} // namespace

Json network(std::span<char *> args) {
    const std::string_view op(args[0]);
#ifdef OMAVIBETV_USB_INSTALL
    if (op == "ota-code" || op == "ota") return ota(args, op == "ota-code");
#endif
    if (op == "wifi") return pair(args);
    if (op == "invite" || op == "forget-wifi" || op == "wifi-on") return manageWifi(args);
    if (op == "discover" || op == "challenge") {
        require(args.size() == 3, "usage");
        std::string target(args[1]);
        if (target != "auto") validateId(target);
        Capabilities capability;
        const auto address = locate(args[2], target, capability);
        Json result{{"device", target}, {"ip", address}, {"challenge", capability.ready},
                    {"supported", capability.supported}};
        if (op == "challenge") {
            require(capability.supported, "wifi_firmware_required");
            require(capability.ready, "pairing_busy");
            const auto response = http(address, {}, {{"kind","request"},{"op","challenge"},{"client","desktop"}});
            require(response.contains("device") && response.at("device") == target &&
                    response.contains("pairing") && response.at("pairing").is_number_unsigned() &&
                    response.at("pairing") > 0 && response.at("pairing") <= 120, "pairing_failed");
            result["pairing"] = response.at("pairing");
        }
        return result;
    }
    const bool pairing = op == "pair";
    require(pairing ? args.size() == 3 : args.size() == 4 || args.size() == 9, "usage");
    std::string id(args[1]);
    if (!pairing || id != "auto") validateId(id);
    char secret[66]{};
    const int size = pairing ? 6 : 64;
    privatePipe(STDIN_FILENO);
    require(fgets(secret, sizeof(secret), stdin) &&
                strspn(secret, pairing ? "0123456789" : "0123456789abcdef") == size_t(size) &&
                secret[size] == '\n', "private_pipe_required");
    secret[size] = 0;
    if (pairing) {
        privatePipe(STDOUT_FILENO);
        Capabilities capability;
        auto ip = locate(args[2], id, capability);
        require(capability.supported, "wifi_firmware_required");
        require(capability.ready, "pairing_busy");
        char bytes[32];
        require(getrandom(bytes, sizeof(bytes), 0) == sizeof(bytes), "random_failed");
        const auto token = hex({bytes, sizeof(bytes)});
        auto result = resultFor(http(ip, {}, {{"kind","request"},{"op","pair"},{"client","desktop"},
                                             {"token",token},{"code",secret}}), id, ip);
        require(result.value("desktop",false), "pairing_failed");
        result["token"] = token;
        return result;
    }
    const bool sync = args.size() == 9;
    auto profile = sync ? syncProfile(args.subspan(3)) : Json(nullptr);
    Capabilities capability;
    auto ip = locate(args[2], id, capability, true);
    if (sync) {
        auto& palette = profile.at("palette");
        if (!capability.urgent) palette.erase("urgent");
        const auto ack = resultFor(http(ip, secret, palette), id, ip, secret);
        const int font = ack.value("fontOverride", -1);
        require(ack.contains("font") && ack.at("font") == (font < 0 ? palette.at("font") : Json(font)),
                "sync_unconfirmed");
    }
    bool needsPin = false;
    const bool autoLocation = !sync && std::string_view(args[3]) == "weather-auto";
    const std::string_view action = autoLocation ? "weather" : args[3];
    const bool feed = action == "system" || action == "weather";
    if (feed) privatePipe(STDOUT_FILENO);
    auto command = sync ? clockRequest(profile) : signal(action, needsPin, autoLocation);
    if (action == "weather") {
        if (!capability.weekday) command.erase("weekday");
        if (!capability.night) command.erase("night");
    }
    const bool invite = command.is_object() && command["op"] == "allow" && command["client"] == "phone";
    if (invite || command.is_array()) privatePipe(STDOUT_FILENO);
    if (command.is_array()) {
        // A refresh spans bounded frames. Send two cards when they fit and
        // acknowledge only a complete snapshot. Larger lists cycle in banks.
        const size_t count = std::min<size_t>(64, command.size());
        if (!count) {
            command = {{"op","agents"},{"clear",true}};
        } else {
            const size_t banks = (command.size() + 63) / 64;
            const size_t first = (std::time(nullptr) / 270 % banks) * 64;
            const size_t total = std::min(count, command.size() - first);
            uint32_t batch;
            require(getrandom(&batch, sizeof(batch), 0) == sizeof(batch), "random_failed");
            Json result;
            for (size_t i = 0; i < total;) {
                Json frame{{"kind","request"}, {"op","agents"}, {"batch",batch},
                           {"at",i}, {"of",total}, {"a",command.at(first+i)}};
                ++i;
                if (i < total) {
                    frame["b"] = command.at(first+i);
                    if (frame.dump().size() <= 255) ++i;
                    else frame.erase("b");
                }
                result = resultFor(http(ip, secret, frame), id, ip, secret);
            }
            require(result.value("agentPages", 0u) == (total+1)/2, "sync_unconfirmed");
            // Echo only this acknowledged, sanitized bank to the local UI,
            // never a value supplied by the device or a second collection.
            result["frame"] = Json(command.begin() + first, command.begin() + first + total);
            return result;
        }
    }
    command["kind"] = "request";
    const auto response = http(ip, secret, command);
    if (wifiAction(command.at("op"))) {
        require(response.contains("device") && response.at("device") == id, "lan_failed");
        require(response.contains("wifiAction") && response.at("wifiAction") == command.at("op"),
                "sync_unconfirmed");
        return {{"device",id},{"wifiAction",command.at("op")}};
    }
    auto reply = resultFor(response, id, ip, secret);
    if (invite && response.contains("browserCode")) {
        const auto& code = response.at("browserCode");
        require(code.is_number_unsigned() && code >= 100000 && code <= 999999 &&
                reply.value("pairing", 0) > 0 && !reply.value("pairDesktop", true), "sync_unconfirmed");
        reply["browserCode"] = code;
    }
    if (feed) reply["frame"] = command;
    if (sync) require(reply.at("clockSet") == true, "sync_unconfirmed");
    if (command["op"] == "brightness")
        require(reply.at("brightness") == command.at("percent"), "sync_unconfirmed");
    if (command.value("clear",false) && !std::string_view(args[3]).starts_with("{"))
        throw Error(needsPin ? "weather_location" : "data_unavailable");
    return reply;
}
} // namespace tv
