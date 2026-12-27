#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ESP8266mDNS.h>
#include <StreamDev.h>
#include <sys/time.h>
#include <memory>
#include <eboot_command.h>
#include <flash_hal.h>
#include "ota.h"
#include <sntp.h>
#include "network.h"
#include "http.h"
#include "settings.h"
#include "remote.h"
#include "page.h"
#include "preview.h"

namespace tv {
namespace {
WiFiServer server(80);
WiFiClient client;
Http http;
Join active{};
Remote remote;
bool setupAP = false, changing = false, initial = false;
uint32_t setupSince;
Digest mobile{};
char data[1024];
char ip[16];
bool savedProfile = false;
uint32_t started, lastClock, lastAttempt;
IPAddress bound;
bool mdns = false;

struct Flash {
    bool read(unsigned address, uint8_t* buf, unsigned size) {
        return ESP.flashRead(address, buf, size);
    }
    bool replace(unsigned address, uint8_t* buf) {
        if (address < ota::target || address >= ota::source + ota::limit || address % ota::sector)
            return false;
        yield();
        return ESP.flashEraseSector(address / ota::sector) && ESP.flashWrite(address, buf, ota::sector);
    }
};
Flash flash;
char runningHash[65]{};
unsigned runningSize = 0;

bool identify() {
    if (*runningHash) return true;
    if (ESP.getFlashChipRealSize() != 0x400000 || FS_PHYS_ADDR != ota::source ||
        FS_PHYS_SIZE != 0x1fa000 || EEPROM_start != 0x405fb000 || SPI_FLASH_SEC_SIZE != ota::sector)
        return false;
    alignas(4) uint8_t header[24];
    if (!flash.read(ota::sector, header, sizeof(header))) return false;
    runningSize = ota::imageSize(header);
    std::unique_ptr<uint8_t[]> buf(new (std::nothrow) uint8_t[ota::sector]);
    return runningSize && buf && ota::fingerprint(flash, 0, runningSize, buf.get(), runningHash);
}

bool canUpdate(const State& state) {
    return savedProfile && !setupAP && !changing && remote.paired(false) && !remote.remaining() && !remote.webRequest() &&
           state.link == Link::Online && state.views.screenOn() && !state.edits.failed;
}

bool upload(State& state, void (*refresh)()) {
    ota::Approval approval(state);
    const auto length = http.uploadSize();
    if (!canUpdate(state) || !approval.active(millis()) || !identify() || !flushDisplayEdits(state, true))
        return false;
    std::unique_ptr<uint8_t[]> buf(new (std::nothrow) uint8_t[ota::sector]);
    auto receive = [](uint8_t *out, unsigned count) {
        uint32_t last = millis();
        while (count) {
            if (millis() - started >= 90000 || millis() - last >= 4000) return false;
            const int n = client.read(out, count);
            if (n > 0) {
                last = millis();
                out += n;
                count -= n;
            } else if (!client.connected()) return false;
            else delay(1);
        }
        return true;
    };
    ota::ProgressRefresh progress;
    auto report = [&](OtaPhase phase, unsigned done = 0, unsigned total = 1) {
        if (progress.update(state.ota, millis(), phase, done, total)) refresh();
    };
    report(OtaPhase::Preparing);
    if (!buf || !ota::stage(flash, receive, length, approval, millis, runningSize, runningHash, buf.get(), report))
        return false;
    // The existing eboot skips identical sector zero. No RTC boot request
    // until both images have passed independent, complete flash readback.
    eboot_command command{};
    command.action = ACTION_COPY_RAW;
    command.args[0] = ota::target;
    command.args[1] = 0;
    command.args[2] = length - ota::prefix;
    eboot_command_write(&command);
    eboot_command saved{};
    if (eboot_command_read(&saved) == 0 && saved.action == command.action &&
        !memcmp(saved.args, command.args, 3 * sizeof(uint32_t))) {
        report(OtaPhase::Rebooting);
        return true;
    }
    eboot_command_clear();
    return false;
}

void closeServer() {
    remote.desktopSeen(0);
    if (client)
        client.abort();
    server.stop();
    if (mdns)
        MDNS.end();
    mdns = false;
    bound = IPAddress();
    ip[0] = 0;
    http.reset();
}

bool access(const Digest& desktop, const Digest& phone) {
    if (!savedProfile || !saveAccess(desktop, phone)) return false;
    active.verifier = desktop;
    mobile = phone;
    return true;
}

void describe(const State& state) {
    auto boolean = [](bool v) { return v ? "true" : "false"; };
    auto rgb = [](unsigned c) {
        return ((c & 0xf800) << 8) | ((c & 0x7e0) << 5) | ((c & 31) << 3);
    };
    const auto& c = state.colors;
    const auto& v = state.views;
    const auto page = v.current();
    const auto& p = v.prefs;
    const auto& resume = v.resumeIntervals;
    snprintf_P(data, sizeof(data), PSTR(
        "{\"device\":\"%s\",\"firmware\":\"1.0.0\",\"brightness\":%u,\"font\":%u,"
        "\"clockSet\":%s,\"power\":%s,\"workspace\":%u,\"rotation\":%u,\"available\":%u,"
        "\"agentPage\":%u,\"agentPages\":%u,\"signal\":%u,\"hour12\":%s,\"pairDesktop\":%s,"
        "\"colors\":\"%06x%06x%06x%06x%06x\",\"follow\":%s,\"clock\":%u,\"fontOverride\":%d,"
        "\"phone\":%s,\"desktop\":%s,\"pairing\":%u,\"setup\":%s,\"ip\":\"%s\",\"wifiSaved\":%s,"
        "\"layouts\":[%u,%u,%u,%u],\"intervals\":[%u,%u,%u,%u],\"visible\":[%u,%u,%u,%u],"
        "\"lockFollow\":%s,\"locked\":%s,\"saveFailed\":%s,\"resumeIntervals\":[%u,%u,%u,%u],"
        "\"mode\":%u,\"workspaceSeconds\":%u,\"viewToken\":%u,"
        "\"viewIndex\":%u,\"viewCount\":%u,\"viewKind\":%u,\"duo\":%s,\"preview\":%s}"),
        active.device, unsigned(state.brightness), unsigned(state.font), boolean(state.localMs >= 0),
        boolean(v.power), unsigned(v.workspace), unsigned(v.rotation), unsigned(v.available()),
        unsigned(v.agentPage()), unsigned(v.agentPages()), unsigned(state.signal), boolean(state.hour12), boolean(v.pairDesktop),
        rgb(c.background), rgb(c.foreground), rgb(c.bright), rgb(c.accent), rgb(c.urgent),
        boolean(state.follow), unsigned(state.clock), int(state.fontOverride),
        boolean(remote.paired(true)), boolean(remote.paired(false)), unsigned(remote.remaining()),
        boolean(setupAP), ip, boolean(savedProfile),
        p[0].layout, p[1].layout, p[2].layout, p[3].layout,
        p[0].interval, p[1].interval, p[2].interval, p[3].interval,
        p[0].visible, p[1].visible, p[2].visible, p[3].visible,
        boolean(v.lockFollow), boolean(v.locked()), boolean(state.edits.failed),
        resume[0], resume[1], resume[2], resume[3],
        v.mode(), v.navigation.workspaceSeconds, unsigned(v.viewToken(v.workspace)),
        v.viewIndex(), v.viewCount(), page.kind, boolean(page.duo),
        boolean(http.session() ? remote.sessionPreview : remote.preview));
    const auto tail = strlen(data) - 1;
    if (http.session())
        snprintf(data + tail, sizeof(data) - tail, ",\"session\":true}");
    else if (!http.browser())
        snprintf(data + tail, sizeof(data) - tail,
                 ",\"webRequest\":%u,\"webSession\":%s,\"sessionPreview\":%s}",
                 unsigned(remote.webRequest()), boolean(remote.webSession()), boolean(remote.sessionPreview));
    if (!http.browser() && identify()) {
        size_t end = strlen(data) - 1;
        snprintf(data + end, sizeof(data) - end, ",\"appSha256\":\"%s\"}", runningHash);
    }
    // Encode arbitrary SSID bytes, never the password. Discovery, setup
    // and temporary browser sessions must not reveal the network name.
    if (savedProfile && !http.session() && active.ssid[0] && state.link == Link::Online) {
        const size_t end = strlen(data) - 1, n = strlen(active.ssid);
        if (end + 2 * n + 16 <= sizeof(data)) {
            constexpr char digits[] = "0123456789abcdef";
            char *p = data + end;
            p += sprintf(p, ",\"ssidHex\":\"");
            for (size_t i = 0; i < n; ++i) {
                const auto c = uint8_t(active.ssid[i]);
                *p++ = digits[c >> 4];
                *p++ = digits[c & 15];
            }
            strcpy(p, "\"}");
        }
    }
    if (http.issuedBrowserCode()) {
        size_t end = strlen(data) - 1;
        snprintf(data + end, sizeof(data) - end, ",\"browserCode\":%u}", unsigned(v.pairCode));
    }
}

// A phone-issued network change must connect before it replaces the saved
// network. Never reuse the setup cookie on a different origin.
void switchNetwork(State& state) {
    static Join next;
    next = active;
    const auto& config = http.network;
    strcpy(next.ssid, config.ssid);
    strcpy(next.key, config.key);
    const bool setup = setupAP;
    if (setup) {
        int offset = abs(config.offset);
        snprintf(next.zone, sizeof(next.zone), "UTC%s%d:%02d", config.offset > 0 ? "-" : "",
                 offset / 60, offset % 60);
    }
    const auto phone = setup ? Digest{} : remote.verifier(true);
    disconnectNetwork(state);
    mobile = phone;
    joinNetwork(next, state);
    changing = true;
    initial = setup;
}

// Response is delimited by closing the connection. Stop on a slow reader;
// the browser discards any frame that does not decode to exactly 240 rows.
void streamPreview(const State& state) {
    const auto& v = state.views;
    client.printf_P(PSTR("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: application/octet-stream\r\n"
        "X-Content-Type-Options: nosniff\r\nCache-Control: no-store\r\n"
        "X-Workspace: %u\r\nX-Page: %u\r\nX-View-Token: %u\r\n\r\n"),
        v.workspace, v.viewIndex(), unsigned(v.viewToken(v.workspace)));
    Preview sink(data, sizeof(data), [](const uint8_t* bytes, size_t size) {
        return millis() - started < 2000 && client.write(bytes, size) == size;
    });
    Display{}.update(sink, state);
    if (!sink.finish()) client.abort();
    memset(data, 0, sizeof(data));
}

void serve(State &state, uint32_t now, void (*refresh)()) {
    if (!client || !client.connected()) {
        client = server.accept();
        if (!client) return;
        http.reset(uint32_t(client.remoteIP()));
        client.setNoDelay(true);
        client.setTimeout(500);
        started = now;
    }
    if (uint32_t(now - started) >= 3000) {
        client.abort();
        http.reset();
        return;
    }
    for (unsigned i = 0; i < 256 && client.available(); ++i) {
        int status = http.feed(char(client.read()), active.verifier, state, &remote);
        if (!status) continue;
        // A confirmed restart or network switch must not outrun the debounce.
        if ((status == 215 || status == 216) && (!savedProfile || setupAP || changing)) status = 403;
        if (savedProfile && (status == 203 || status == 202 || status == 215 || status == 216) &&
            !flushDisplayEdits(state, true))
            status = 500;
        if (status == 216 && !forgetNetwork()) status = 500;
        const bool pause = status == 215, forget = status == 216;
        const bool change = status == 202;
        bool restart = status == 203;
        if (restart) status = savedProfile ? 200 : 400;
        if (status == 207) {
            streamPreview(state);
        } else if (status == 205) {
            client.printf_P(PSTR("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: text/html; charset=utf-8\r\n"
                "X-Content-Type-Options: nosniff\r\nContent-Security-Policy: default-src 'none'; script-src 'unsafe-inline'; "
                "style-src 'unsafe-inline'; connect-src 'self'; frame-ancestors 'none'; form-action 'none'\r\n"
                "Content-Encoding: gzip\r\nCache-Control: no-store\r\nContent-Length: %u\r\n\r\n"), unsigned(sizeof(page)));
            // write_P uses the source stream's default 1 s idle timeout, not
            // the client's. Allow a longer Wi-Fi stall only for the HTML page.
            StreamConstPtr source(page, sizeof(page));
            if (source.sendAll(client, 2000) != sizeof(page)) client.abort();
        } else {
            if (status == 208) {
                const auto i = http.target - 1;
                const bool keep = state.views.prefs[i].interval && !http.prefs.interval;
                const auto held = state.views.bookmark(http.target);
                status = savedProfile && saveWorkspace(http.target, http.prefs, keep ? &held : nullptr) ? 200 : 500;
                if (status == 200) {
                    state.views.configure(http.target, http.prefs);
                    if (state.edits.fields & DisplayEdits::Rotation) {
                        state.edits.navigation = state.views.navigation;
                        state.edits.resume = state.views.resumeIntervals;
                    }
                }
            }
            if (status == 201) { // Legacy explicit save from a previous remote.
                status = savedProfile && saveProfile(active, state, mobile) ? 200 : 500;
                if (status == 200) state.edits = {};
            }
            if (change) status = 200;
            if (pause || forget) {
                status = 200;
                snprintf(data, sizeof(data), "{\"device\":\"%s\",\"wifiAction\":\"%s\"}",
                         active.device, pause ? "wifiOff" : "forgetNetwork");
            } else if (status == 213 || status == 214) {
                ota::Approval approval(state);
                if (status == 213 && canUpdate(state) && identify()) {
                    approval.issue(millis(), ESP.random);
                    status = 200;
                    snprintf(data, sizeof(data), "{\"device\":\"%s\",\"otaCode\":true}", active.device);
                } else if (status == 214 && upload(state, refresh)) {
                    restart = true;
                    status = 200;
                    snprintf(data, sizeof(data), "{\"device\":\"%s\",\"staged\":true}", active.device);
                } else {
                    state.ota = {};
                    approval.clear();
                    status = 403;
                    strcpy(data, "{}");
                }
            } else if (status == 209 || status == 210) {
                status = status == 209 ? 200 : 202;
                snprintf(data, sizeof(data), "{\"request\":%u}", unsigned(remote.webRequest()));
            } else if (status == 212) {
                status = 200;
                state.views.titles(http.target, http.start, data);
            } else if (status == 211) {
                status = 200;
                strcpy(data, "{}");
            } else if (status == 206) {
                status = 200;
                snprintf(data, sizeof(data), "{\"device\":\"%s\",\"pairing\":%u}",
                         active.device, unsigned(remote.remaining()));
            } else if (status == 204) {
                status = 200;
                snprintf(data, sizeof(data), "{\"product\":\"omavibetv\",\"device\":\"%s\",\"api\":1,\"preview\":true,\"urgent\":true,\"weekday\":true,\"night\":true,\"challenge\":%s,\"continue\":%s}",
                         active.device, savedProfile && remote.canRequestDesktop(state) ? "true" : "false",
                         savedProfile && remote.sameComputer(uint32_t(client.remoteIP())) ? "true" : "false");
            } else if (status == 200) {
                if (!http.browser() && remote.paired(false)) {
                    remote.desktopSeen(uint32_t(client.remoteIP()));
                    state.contact(Host::Desktop);
                }
                describe(state);
            } else strcpy(data, "{}");
            client.printf_P(PSTR("HTTP/1.1 %d %s\r\nConnection: close\r\nContent-Type: application/json\r\n"
                "Cache-Control: no-store\r\n%sContent-Length: %u\r\n\r\n"),
                status, status == 200 ? "OK" : status == 202 ? "Accepted" : "Error", http.cookie(), unsigned(strlen(data)));
            client.print(data);
            memset(data, 0, sizeof(data));
        }
        client.stop(200);
        if (pause || forget) disconnectNetwork(state);
        if (forget || (restart && savedProfile)) {
            // Give the TV's final message time to be read after sending the response.
            if (state.ota.phase == OtaPhase::Rebooting) delay(750);
            ESP.restart();
        }
        if (change) switchNetwork(state);
        http.reset();
        break;
    }
}

// Keep the clock running on millis() between SNTP updates. Localtime uses the
// host's POSIX TZ rule, including DST, not the offset at pairing time.
void updateClock(State &state) {
    timeval tv{};
    gettimeofday(&tv, nullptr);
    if (tv.tv_sec < 946684800 || tv.tv_sec >= 4102444800LL)
        return;
    tm local{}, utc{};
    if (!localtime_r(&tv.tv_sec, &local) || !gmtime_r(&tv.tv_sec, &utc))
        return;
    int days = local.tm_yday - utc.tm_yday;
    if (days > 1)
        days = -1;
    if (days < -1)
        days = 1;
    state.offsetMinutes =
        days * 1440 + (local.tm_hour - utc.tm_hour) * 60 + local.tm_min - utc.tm_min;
    state.localMs = (int64_t(tv.tv_sec) + state.offsetMinutes * 60) * 1000 + tv.tv_usec / 1000;
}
} // namespace

const char *address() { return ip; }

void disconnectNetwork(State &state) {
    ota::Approval(state).clear();
    closeServer();
    sntp_stop();
    WiFi.persistent(false);
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(true, true);
    active.clear();
    mobile = {};
    remote.clear(state);
    if (setupAP) {
        WiFi.softAPdisconnect(true);
        memset(state.setupKey, 0, sizeof(state.setupKey));
    }
    setupAP = changing = false;
    savedProfile = false;
    state.edits = {};
    state.link = Link::Offline;
}

bool remembered() { return savedProfile; }

bool invitePhone(State &state) {
    return savedProfile && state.link == Link::Online && remote.allow(state, true);
}

bool rememberNetwork(const State &state) {
    if (WiFi.status() != WL_CONNECTED || state.link != Link::Online || WiFi.localIP() != bound)
        return false;
    if (!savedProfile) savedProfile = saveProfile(active, state, mobile);
    return savedProfile;
}

void joinNetwork(Join &join, State &state, bool saved) {
    if (state.link != Link::Offline || setupAP) {
        const auto retained = savedProfile && !strcmp(active.device, join.device) ? mobile : Digest{};
        disconnectNetwork(state);
        mobile = retained;
    }
    remote.configure(join.verifier, mobile, access);
    savedProfile = saved;
    active = join;
    state.clockChanged = state.localMs >= 0;
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.hostname("omavibetv");
    WiFi.setAutoReconnect(true);
    WiFi.begin(join.ssid, join.key);
    state.zone[0] = 0;
    configTime(join.zone, "pool.ntp.org", "time.cloudflare.com");
    join.clear();
    state.link = Link::Joining;
    lastAttempt = millis();
}

void startNetwork(Join &join, State &state) {
    state.views.seedTokens(ESP.random());
    if (loadProfile(join, state, &mobile)) {
        if (join.ssid[0]) {
            joinNetwork(join, state, true);
            return;
        }
    } else if (!blankProfile()) return;
    // A blank device or an explicitly forgotten network requires physical
    // sight of a short-lived WPA2 key AND a separate single-use code.
    WiFi.persistent(false);
    WiFi.mode(WIFI_AP_STA);
    uint8_t mac[6];
    WiFi.macAddress(mac);
    const auto id = digest(mac, sizeof(mac));
    for (unsigned i = 0; i < 16; ++i) sprintf(active.device + 2*i, "%02x", unsigned(id[i]));
    snprintf(state.setupName, sizeof(state.setupName), "OmaVibeTV-%02X%02X", unsigned(id[0]), unsigned(id[1]));
    for (int i = 0; i < 12; ++i)
        state.setupKey[i] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"[ESP.random() % 32];
    setupAP = true;
    WiFi.mode(WIFI_AP);
    if (!WiFi.softAP(state.setupName, state.setupKey, 1, false, 1)) {
        disconnectNetwork(state);
        return;
    }
    strcpy(ip, "192.168.4.1");
    setupSince = millis();
    remote.tick(state, setupSince);
    remote.allow(state, true);
    server.begin(80, 1);
}

static void rollback(State& state) {
    disconnectNetwork(state);
    static Join previous;
    startNetwork(previous, state);
}

void pollNetwork(State &state, void (*refresh)()) {
    if (savedProfile) flushDisplayEdits(state);
    else state.edits = {};
    ota::Approval approval(state);
    if (*approval.key && (!approval.active(millis()) || !canUpdate(state))) approval.clear();
    remote.tick(state, millis());
    if (setupAP) {
        const auto elapsed = uint32_t(millis() - setupSince);
        if (elapsed >= 300000 || (!remote.remaining() && !remote.paired(true)))
            disconnectNetwork(state);
        else serve(state, millis(), refresh);
        return;
    }
    if (state.link == Link::Offline)
        return;
    const uint32_t now = millis();
    if (state.zone[0]) {
        if (strcmp(state.zone, active.zone)) {
            strcpy(active.zone, state.zone);
            configTime(active.zone, "pool.ntp.org", "time.cloudflare.com");
        }
        state.zone[0] = 0;
    }
    if (state.clockChanged) {
        timeval clock{};
        clock.tv_sec = state.localMs / 1000 - state.offsetMinutes * 60;
        clock.tv_usec = (state.localMs % 1000) * 1000;
        settimeofday(&clock, nullptr);
        state.clockChanged = false;
        lastClock = now;
    } else if (uint32_t(now - lastClock) >= 1000) {
        lastClock = now;
        updateClock(state);
    }
    IPAddress current = WiFi.localIP();
    if (WiFi.status() != WL_CONNECTED || !current.isSet()) {
        if (state.link == Link::Online) {
            approval.clear();
            state.host = Host::None;
            remote.cancel(state);
            closeServer();
            state.link = Link::Retrying;
            lastAttempt = now;
        }
        if (changing && uint32_t(now - lastAttempt) >= 25000)
            return rollback(state);
        if (!changing && uint32_t(now - lastAttempt) >= 20000) {
            state.link = Link::Retrying;
            lastAttempt = now;
            WiFi.reconnect();
        }
        return;
    }
    if (state.link != Link::Online || current != bound) {
        if (state.link == Link::Online) {
            approval.clear();
            remote.cancel(state); // The displayed pairing URL is no longer valid.
            closeServer();
        }
        bound = current;
        snprintf(ip, sizeof(ip), "%u.%u.%u.%u", current[0], current[1], current[2], current[3]);
        strcpy(state.address, ip);
        state.link = Link::Online;
        if (changing) {
            if (!rememberNetwork(state)) return rollback(state);
            changing = false;
            if (initial) remote.allow(state, true);
        }
        server.begin(80, 1);
        mdns = MDNS.begin("omavibetv");
        if (mdns)
            MDNS.addService("omavibetv", "tcp", 80);
    }
    // Same five thresholds as Omarchy's Network panel, using an RSSI estimate.
    static uint32_t sampled;
    if (uint32_t(now - sampled) >= 5000) {
        sampled = now;
        const int percent = 2 * (WiFi.RSSI() + 100);
        state.signal = percent >= 60 ? 4 : percent >= 50 ? 3 : percent >= 40 ? 2 : percent >= 15 ? 1 : 0;
    }
    if (mdns)
        MDNS.update();
    serve(state, now, refresh);
    if (*approval.key && !canUpdate(state)) approval.clear();
}
} // namespace tv
