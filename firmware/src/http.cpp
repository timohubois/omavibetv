#include "http.h"
#include "remote.h"
#include <ArduinoJson.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

namespace tv {
namespace {
constexpr char cookieName[] = "omavibetv=";
constexpr char prefix[] = "Set-Cookie: omavibetv=";
constexpr char attributes[] = "; HttpOnly; SameSite=Strict; Path=/; Max-Age=31536000\r\n";

// ArduinoJson copies strings out of read-only input. Wipe the bounded pool on
// every exit, including malformed requests with partial credentials.
class CommandDocument final : public JsonDocument {
    alignas(void *) char pool[JSON_OBJECT_SIZE(9) + 256];

  public:
    CommandDocument() : JsonDocument(pool, sizeof(pool)) {}
    ~CommandDocument() {
        volatile char *bytes = pool;
        for (size_t i = 0; i < sizeof(pool); ++i)
            bytes[i] = 0;
    }
};

// Only canonical RFC 1918 addresses or the device's exact mDNS name. Port 80
// is optional because browsers omit the default port when serializing Origin.
bool localHost(char *value, char (&out)[16]) {
    char *port = strchr(value, ':');
    if (port) {
        if (strcmp(port, ":80"))
            return false;
        *port = 0;
    }
    if (strlen(value) >= sizeof(out))
        return false;
    if (strcmp(value, "omavibetv.local")) {
        unsigned ip[4]{};
        const char *p = value;
        for (int i = 0; i < 4; ++i) {
            if (*p < '0' || *p > '9')
                return false;
            const char *start = p;
            while (*p >= '0' && *p <= '9') {
                ip[i] = ip[i] * 10 + *p++ - '0';
                if (ip[i] > 255 || (p - start > 1 && *start == '0'))
                    return false;
            }
            if (*p++ != (i == 3 ? '\0' : '.'))
                return false;
        }
        if (ip[0] != 10 && !(ip[0] == 172 && ip[1] >= 16 && ip[1] <= 31) &&
            !(ip[0] == 192 && ip[1] == 168))
            return false;
    }
    strcpy(out, value);
    return true;
}

bool token(const char *s) {
    return s && strlen(s) == 64 && strspn(s, "0123456789abcdef") == 64;
}
} // namespace

void Http::reset(uint32_t address) { *this = Http{}; peer = address; }

bool Http::browser() const {
    return route == Route::Browser || route == Route::App ||
           (route == Route::Pair && (*origin || marker || cookies));
}

bool Http::authorized(const Digest &verifier, const Remote *remote) {
    if (!auth || (browser() && !remote)) return false;
    auto matches = [&](const Digest &expected) {
        unsigned diff = 0;
        for (size_t i = 0; i < candidate.size(); ++i)
            diff |= candidate[i] ^ expected[i];
        return !diff && expected != Digest{};
    };
    temporary = browser() && remote->sameComputer(peer) && matches(remote->webVerifier());
    return temporary || matches(remote ? remote->verifier(browser()) : verifier);
}

int Http::feed(char c, const Digest &verifier, State &state, Remote *remote) {
    if (++total > 1536 || !c)
        return 400;
    if (body) {
        if (c == '\r' || c == '\n')
            return 400;
        line[used++] = c;
        if (used < length)
            return 0;
        line[used] = 0;
        // Check the current verifier, not one cached before a revoke or reset.
        int status = 0;
        if (route != Route::Pair && !authorized(verifier, remote))
            status = 401;
        else if (remote)
            status = command(state, *remote);
        else if (route != Route::Control)
            status = 403;
        if (!status) {
            const auto reply = request(line, state, nullptr);
            status = reply == Reply::Applied || reply == Reply::Hello ? 200 : 400;
        }
        memset(line, 0, used);
        return status;
    }
    if (!cr) {
        if (c == '\r') {
            cr = true;
            return 0;
        }
        if (c < 32 || c > 126 || used >= sizeof(line) - 1)
            return 400;
        line[used++] = c;
        return 0;
    }
    if (c != '\n')
        return 400;
    cr = false;
    if (!used) {
        if (route == Route::Update && (!remote || !authorized(verifier, remote))) return 401;
        return beginBody();
    }
    line[used] = 0;
    const int status = header(verifier, remote);
    memset(line, 0, used);
    used = 0;
    return status;
}

int Http::header(const Digest &verifier, const Remote *remote) {
    if (route == Route::First) {
        if (!strcmp(line, "GET /api/v1/info HTTP/1.1"))
            route = Route::Info;
        else if (!strcmp(line, "GET / HTTP/1.1"))
            route = Route::App;
        else if (!strcmp(line, "POST /api/v1/control HTTP/1.1"))
            route = Route::Control;
        else if (!strcmp(line, "POST /api/v1/update HTTP/1.1"))
            route = Route::Update;
        else if (!strcmp(line, "POST /api/v1/remote HTTP/1.1"))
            route = Route::Browser;
        else if (!strcmp(line, "POST /api/v1/pair HTTP/1.1"))
            route = Route::Pair;
        else
            return 404;
        return 0;
    }
    char *value = strchr(line, ':');
    if (!value || value == line || value[-1] == ' ')
        return 400;
    *value++ = 0;
    while (*value == ' ')
        ++value;
    if (!strcasecmp(line, "Authorization")) {
        if ((route != Route::Control && route != Route::Update) || auth || strlen(value) != 71 || strncmp(value, "Bearer ", 7))
            return 401;
        candidate = digest(value + 7, 64);
        auth = true;
        if (!authorized(verifier, remote))
            return 401;
    } else if (!strcasecmp(line, "Content-Type")) {
        if (json || strcasecmp(value, route == Route::Update ? "application/octet-stream" : "application/json"))
            return 415;
        json = true;
    } else if (!strcasecmp(line, "Content-Length")) {
        if (length || !*value || strlen(value) > (route == Route::Update ? 7u : 3u))
            return 400;
        for (; *value; ++value) {
            if (*value < '0' || *value > '9')
                return 400;
            length = length * 10 + *value - '0';
        }
        if (!length || (route == Route::Update ? length > 1044464 + 128 : length >= sizeof(line)))
            return 413;
    } else if (!strcasecmp(line, "Transfer-Encoding") || !strcasecmp(line, "Expect"))
        return 400;
    else if (!strcasecmp(line, "Origin")) {
        if (route != Route::Pair && route != Route::Browser)
            return 400;
        if (*origin || strncmp(value, "http://", 7) || !localHost(value + 7, origin))
            return 403;
    } else if (route == Route::Pair || route == Route::Browser) {
        if (!strcasecmp(line, "Host")) {
            if (hostSeen)
                return 403;
            hostSeen = true;
            // Pairing can also be a non-browser POST. A non-local Host stays
            // empty and cannot match the mandatory Origin of a browser POST.
            localHost(value, host);
        } else if (!strcasecmp(line, "X-OmaVibeTV")) {
            if (marker || strcmp(value, "1"))
                return 403;
            marker = true;
        } else if (!strcasecmp(line, "Cookie")) {
            if (cookies)
                return 400;
            cookies = true;
            // A new sign-in must not overwrite an already paired browser.
            while (value) {
                char *next = strchr(value, ';');
                if (next)
                    *next++ = 0;
                while (*value == ' ')
                    ++value;
                if (!strncmp(value, cookieName, sizeof(cookieName) - 1)) {
                    const char *secret = value + sizeof(cookieName) - 1;
                    if (auth || !token(secret))
                        return 401;
                    candidate = digest(secret, 64);
                    auth = true;
                }
                value = next;
            }
        }
    }
    return 0;
}

int Http::beginBody() {
    if (route == Route::Info)
        return 204; // Only public device identity, never configuration.
    if (route == Route::App)
        return 205;
    if (route == Route::First)
        return 400;
    if (browser() && (!marker || !*origin || strcmp(host, origin)))
        return 403;
    if (route != Route::Pair && !auth)
        return 401;
    if (!length || !json)
        return 400;
    if (route == Route::Update) return length >= 0x1018 + 128 ? 214 : 400;
    body = true;
    return 0;
}

// Zero means forward the original frame to the shared LAN command parser.
// Return first so that the two JSON documents never share the small ESP stack.
int Http::command(State &state, Remote &remote) {
    if (line[0] != '{' || line[length - 1] != '}' || strpbrk(line + 1, "{\\") ||
        strchr(line, '}') != line + length - 1)
        return 400;
    CommandDocument doc;
    const char *input = line;
    if (deserializeJson(doc, input, DeserializationOption::NestingLimit(1)) || doc["kind"] != "request")
        return 400;
    const bool phone = doc["client"] == "phone";
    const bool desktop = doc["client"] == "desktop";
    if (route == Route::Pair) {
        if (doc["op"] == "continue") {
            if (!browser() || doc.size() != 2 || authorized({}, &remote)) return 403;
            char *out = response + sizeof(prefix) - 1;
            const int status = remote.requestWeb(state, peer, out);
            if (status == 209) {
                memcpy(response, prefix, sizeof(prefix) - 1);
                strcpy(out + 64, "; HttpOnly; SameSite=Strict; Path=/\r\n");
            } else memset(response, 0, sizeof(response));
            return status;
        }
        if (doc["op"] == "challenge") {
            if (browser() || !desktop || doc.size() != 3) return 403;
            return remote.requestDesktop(state) ? 206 : 429;
        }
        if (doc["op"] != "pair" || (!phone && !desktop) || doc.size() != (phone ? 4u : 5u))
            return 400;
        if (phone != browser())
            return 403;
        const char *code = doc["code"];
        const char *secret = doc["token"];
        if (!code || strlen(code) != 6 || strspn(code, "0123456789") != 6 ||
            (desktop && !token(secret)))
            return 400;
        static_assert(sizeof(prefix) - 1 + 64 + sizeof(attributes) <= sizeof(response));
        char *out = response + sizeof(prefix) - 1;
        int status = remote.pair(state, strtoul(code, nullptr, 10), secret, out);
        if (phone && status == 200) {
            memcpy(response, prefix, sizeof(prefix) - 1);
            strcpy(out + 64, attributes);
        } else
            memset(response, 0, sizeof(response));
        return status;
    }
    if (doc["op"] == "revoke" && doc["client"] == "session" && doc.size() == 3) {
        if (browser() && !temporary) return 403;
        remote.endWeb();
        if (!browser()) return 200;
        strcpy(response, "Set-Cookie: omavibetv=; HttpOnly; SameSite=Strict; Path=/; Max-Age=0\r\n");
        return 211;
    }
    if (temporary) {
        if (remote.webRequest())
            return doc["op"] == "hello" && doc.size() == 2 ? 210 : 403;
        if (doc["op"] == "revoke" || doc["op"] == "network" || doc["op"] == "restart")
            return 403;
    }
    if (doc["op"] == "wifiOff" || doc["op"] == "forgetNetwork") {
        if (browser() || doc.size() != 3 || !doc["confirmed"].is<bool>() || !doc["confirmed"].as<bool>() ||
            state.otaKey[0] || state.ota.phase != OtaPhase::Idle || state.views.locked() || remote.remaining() || remote.webRequest())
            return 403;
        return doc["op"] == "wifiOff" ? 215 : 216;
    }
    if (doc["op"] == "otaCancel") {
        if (browser() || doc.size() != 2) return 403;
        memset(state.otaKey, 0, sizeof(state.otaKey));
        return 200;
    }
    if (doc["op"] == "otaCode") return !browser() && doc.size() == 2 ? 213 : 403;
    if (doc["op"] == "webSession") {
        if (browser() || doc.size() != 4 || !doc["request"].is<uint32_t>() || !doc["allow"].is<bool>())
            return 403;
        return remote.decideWeb(peer, doc["request"], doc["allow"]) ? 200 : 403;
    }
    if (doc["op"] == "lock") {
        if (browser()) return 403;
        if (doc.size() != 3 || !doc["locked"].is<bool>()) return 400;
        state.views.desktopLocked = state.views.lockFollow && doc["locked"].as<bool>();
        return 200;
    }
    if (doc["op"] == "preview" || doc["op"] == "titles") {
        if (!browser() || !(temporary ? remote.sessionPreview : remote.preview) || state.setupKey[0] ||
            state.otaKey[0] || state.ota.phase != OtaPhase::Idle || state.views.pairCode || !state.views.screenOn()) return 403;
        if (doc["op"] == "preview") return doc.size() == 2 ? 207 : 403;
        if (doc.size() != 5 || !doc["target"].is<uint8_t>() || !doc["start"].is<uint8_t>() ||
            !doc["viewToken"].is<uint32_t>()) return 400;
        target = doc["target"];
        start = doc["start"];
        return state.views.validPage(target, start, doc["viewToken"]) ? 212 : 400;
    }
    if (doc["op"] == "webPreview") {
        if (browser() || state.setupKey[0] || !doc["enabled"].is<bool>()) return 403;
        if (doc["client"] == "session" && doc.size() == 4 && remote.webSession() && remote.sameComputer(peer))
            remote.sessionPreview = doc["enabled"];
        else if (doc.size() == 3 && remote.paired(true))
            remote.preview = doc["enabled"];
        else return 403;
        return 200;
    }
    if (doc["op"] == "viewPrefs") {
        if (state.setupKey[0]) return 403;
        if (doc.size() != 6 || !doc["target"].is<uint8_t>() || !doc["layout"].is<uint8_t>() ||
            !doc["interval"].is<uint8_t>() || !doc["visible"].is<uint8_t>()) return 400;
        target = doc["target"];
        prefs = {doc["layout"], doc["interval"], doc["visible"]};
        return prefs.valid(target) ? 208 : 400;
    }
    if (doc["op"] == "allow" || doc["op"] == "revoke") {
        if (doc.size() != 3)
            return 400;
        const bool allow = doc["op"] == "allow";
        // The optional browser can remove itself, not administer computers.
        if (browser() && (allow || !phone)) return 403;
        if (allow && doc["client"] == "cancel") {
            remote.cancel(state);
            return 200;
        }
        if (!phone && !desktop)
            return 400;
        if (allow) {
            if (remote.remaining() || !remote.allow(state, phone)) return 429;
            // Only the authenticated desktop that started this invitation
            // gets its browser code, never a later status or pairing request.
            invited = phone;
            return 200;
        }
        if (!remote.revoke(state, phone))
            return 500;
        if (phone && browser())
            strcpy(response, "Set-Cookie: omavibetv=; HttpOnly; SameSite=Strict; Path=/; Max-Age=0\r\n");
        return 200;
    }
    if (doc["op"] == "restart" && doc.size() == 3 && doc["confirmed"].is<bool>() && doc["confirmed"] == true)
        return 203;
    if (doc["op"] == "network")
        return browser() && decodeNetwork(doc.as<JsonObjectConst>(), network) ? 202 : 400;
    if (doc["op"] == "preferences" && doc.size() == 3 && doc["save"].is<bool>() && doc["save"] == true)
        return 201;
    if (doc["op"] == "brightness" && doc["percent"].as<int>() < 5) return 400;
    if (browser() && doc["op"] != "hello" && doc["op"] != "view" && doc["op"] != "brightness" &&
        doc["op"] != "preferences" && doc["op"] != "network")
        return 403;
    return 0;
}
} // namespace tv
