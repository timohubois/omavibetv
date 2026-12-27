// Synthetic requests through the same bounded byte parser as the ESP8266.
#include "http.h"
#include "remote.h"
#include <cassert>
#include <cstdio>
#include <string>

namespace {
using namespace tv;
using std::string;

uint32_t draw() {
    static uint32_t word = 12345;
    return word++;
}
Digest savedDesktop, savedPhone;
bool fail = false;
bool persist(const Digest &desktop, const Digest &phone) {
    if (fail)
        return false;
    savedDesktop = desktop;
    savedPhone = phone;
    return true;
}

Http http;
Remote remote(draw);
State state;
const string original(64, 'a'), replacement(64, 'b');
const Digest legacy = digest(original.data(), 64);
const string hello = R"({"kind":"request","op":"hello"})";
const string level = R"({"kind":"request","op":"brightness","percent":31})";
const string host = "Host: omavibetv.local\r\n";
const string origin = "Origin: http://omavibetv.local\r\n";
const string marker = "X-OmaVibeTV: 1\r\n";
const string web = host + origin + marker;
const string ap = "Host: 192.168.4.1:80\r\nOrigin: http://192.168.4.1\r\n" + marker;

uint32_t peer = 1;
int receive(const string &raw) {
    http.reset(peer);
    assert(!*http.cookie());
    for (char c : raw)
        if (int status = http.feed(c, legacy, state, &remote))
            return status;
    return 0;
}
string post(const string &route, const string &headers, const string &body) {
    return "POST /api/v1/" + route + " HTTP/1.1\r\nContent-Type: application/json\r\n" +
           headers + "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
}
int control(const string &body, const string &secret = original) {
    return receive(post("control", "Authorization: Bearer " + secret + "\r\n", body));
}
string manage(const string &op, const string &client) {
    return R"({"kind":"request","op":")" + op + R"(","client":")" + client + R"("})";
}
string pair(uint32_t code, const string &secret = "") {
    return R"({"kind":"request","op":"pair","code":")" + std::to_string(code) +
           (secret.empty() ? R"(","client":"phone"})" :
                            R"(","client":"desktop","token":")" + secret + R"("})");
}
string phoneToken() {
    const string line = http.cookie(), prefix = "Set-Cookie: omavibetv=";
    assert(http.browser() && line.find(prefix) == 0);
    assert(line.find("; HttpOnly; SameSite=Strict; Path=/") == prefix.size() + 64);
    assert(line.find("\r\n") == line.size() - 2);
    const string token = line.substr(prefix.size(), 64);
    assert(savedPhone == digest(token.data(), 64));
    return token;
}
string cookie(const string &secret) { return "Cookie: omavibetv=" + secret + "\r\n"; }
void webSessions() {
    const auto phone = digest(replacement.data(), 64);
    const auto begin = post("pair", web, R"({"kind":"request","op":"continue"})");
    const auto stop = manage("revoke", "session");
    const auto grant = R"({"kind":"request","op":"webPreview","client":"session","enabled":true})";
    auto decide = [](uint32_t id, bool allow) {
        return R"({"kind":"request","op":"webSession","request":)" + std::to_string(id) +
               R"(,"allow":)" + (allow ? "true}" : "false}");
    };
    remote.configure(legacy, phone, persist);
    state.link = Link::Online;
    auto tick = [](uint32_t elapsed) { remote.tick(state, UINT32_MAX - 1000 + elapsed); };
    tick(0);
    const string lock = R"({"kind":"request","op":"lock","locked":true})";
    const string unlock = R"({"kind":"request","op":"lock","locked":false})";
    assert(control(R"({"kind":"request","op":"lock","locked":1})") == 400);
    assert(receive(post("remote", web + cookie(replacement), lock)) == 403);
    assert(control(lock) == 200 && state.views.locked() && !remote.canRequestDesktop(state));
    remote.desktopSeen(peer);
    tick(74999);
    assert(!state.views.screenOn() && state.views.power);
    tick(75000);
    assert(state.views.screenOn());
    tick(0);
    assert(receive(begin) == 403); // no authenticated desktop present
    remote.desktopSeen(peer);
    assert(receive(post("pair", host, R"({"kind":"request","op":"continue"})")) == 403);
    assert(receive(post("pair", web + cookie(replacement), R"({"kind":"request","op":"continue"})")) == 403);
    peer = 2;
    assert(receive(begin) == 403 && !remote.webRequest());
    peer = 1;
    state.setupKey[0] = 'x';
    assert(receive(begin) == 403);
    state.setupKey[0] = 0;
    remote.preview = true;
    auto start = [&] {
        assert(receive(begin) == 209 && remote.webRequest() >= 100000 && !remote.webSession());
        const string header = http.cookie(), prefix = "Set-Cookie: omavibetv=";
        assert(header.find(prefix) == 0 && header.substr(prefix.size() + 64) == "; HttpOnly; SameSite=Strict; Path=/\r\n");
        return web + cookie(header.substr(prefix.size(), 64));
    };
    auto waiting = start();
    auto label = remote.webRequest();
    assert(receive(begin) == 429 && !*http.cookie() && remote.webRequest() == label);
    assert(!remote.canRequestDesktop(state) && control(manage("allow","phone")) == 429);
    assert(receive(post("remote", waiting, hello)) == 210);
    for (auto op : {level, decide(label,true), manage("revoke","phone"), string(grant)})
        assert(receive(post("remote", waiting, op)) == 403);
    assert(control(grant) == 403 && control(decide(label+1,true)) == 403);
    assert(receive(post("remote", web + cookie(replacement), decide(label,true))) == 403);
    assert(receive(post("remote", web + cookie(replacement), stop)) == 403);
    peer = 2;
    assert(control(decide(label,true)) == 403 && receive(post("remote", waiting, hello)) == 401);
    peer = 1;
    assert(control(decide(label,false)) == 200 && receive(post("remote", waiting, hello)) == 401);
    assert(receive(begin) == 429); // issuance cooldown
    tick(10000);
    waiting = start();
    assert(receive(post("remote", waiting, stop)) == 211 && !remote.webRequest());
    tick(20000);
    waiting = start();
    tick(70000);
    remote.desktopSeen(peer);
    tick(110000);
    assert(!remote.webRequest() && receive(post("remote", waiting, hello)) == 401);
    waiting = start();
    auto approve = decide(remote.webRequest(),true);
    assert(control(approve) == 200 && remote.webSession() && !remote.webRequest());
    assert(control(approve) == 403 && receive(begin) == 429);
    assert(receive(post("remote", waiting, hello)) == 200 && http.session());
    assert(receive(post("remote", waiting, level)) == 200);
    const string screen = R"({"kind":"request","op":"preview"})";
    assert(receive(post("remote", waiting, screen)) == 403);
    assert(control(grant) == 200 && receive(post("remote", waiting, screen)) == 207);
    assert(control(lock) == 200 && receive(post("remote", waiting, screen)) == 403);
    assert(receive(post("remote", waiting, unlock)) == 403 && !state.views.screenOn());
    assert(control(unlock) == 200 && state.views.screenOn());
    state.views.power = false;
    assert(control(lock) == 200 && control(unlock) == 200 && !state.views.screenOn());
    state.views.power = true;
    assert(control(R"({"kind":"request","op":"preferences","lockFollow":false})") == 200);
    assert(control(lock) == 200 && state.views.screenOn());
    assert(control(R"({"kind":"request","op":"preferences","lockFollow":true})") == 200);
    assert(control(R"({"kind":"request","op":"webPreview","enabled":false})") == 200);
    assert(receive(post("remote", web+cookie(replacement), screen)) == 403 && remote.sessionPreview);
    assert(receive(post("remote", waiting, R"({"kind":"request","op":"restart","confirmed":true})")) == 403);
    assert(receive(post("remote", waiting, R"({"kind":"request","op":"network"})")) == 403);
    for (const string client : {"desktop","phone"})
        assert(receive(post("remote", waiting, manage("revoke",client))) == 403);
    peer = 2;
    assert(receive(post("remote", waiting, level)) == 401);
    peer = 1;
    assert(receive(post("remote", waiting, stop)) == 211 && !remote.sessionPreview && !remote.webSession());
    assert(receive(post("remote", waiting, hello)) == 401);
    for (int reason = 0; reason < 6; reason++) {
        remote.configure(legacy, phone, persist);
        tick(0);
        remote.desktopSeen(peer);
        waiting = start();
        assert(control(decide(remote.webRequest(),true)) == 200);
        if (reason == 0) assert(control(stop) == 200);
        if (reason == 1) remote.desktopSeen(2);
        if (reason == 2) tick(75000);
        if (reason == 3) {
            for (unsigned i = 1; i < 480; i++) { tick(i * 60000); remote.desktopSeen(peer); }
            assert(remote.webSession());
            tick(8*3600000);
        }
        if (reason == 4) remote.configure(legacy,phone,persist);
        if (reason == 5) assert(control(manage("revoke","desktop")) == 200);
        assert(!remote.webSession() && receive(post("remote",waiting,level)) == 401);
        assert(remote.verifier(true) == phone && receive(post("remote",web+cookie(replacement),hello)) == 200);
    }
    puts("PASS: same-computer approval, pending restrictions, independent phone and preview, expiry and revocation");
}
} // namespace

int main() {
    remote.configure(legacy, {}, persist);
    const uint32_t start = UINT32_MAX - 1000;
    auto tick = [&](uint32_t elapsed) { remote.tick(state, start + elapsed); };
    tick(0);
    assert(receive("GET / HTTP/1.1\r\n" + host + "\r\n") == 205 && http.browser());
    assert(receive("GET /api/v1/info HTTP/1.1\r\n\r\n") == 204);
    assert(receive("OPTIONS /api/v1/remote HTTP/1.1\r\n\r\n") == 404);
    const string allowPhone = manage("allow", "phone"), allowDesktop = manage("allow", "desktop");
    assert(receive(post("remote", web, allowPhone)) == 401);
    assert(receive(post("pair", web, allowPhone)) == 400);
    assert(receive(post("pair", web, pair(111111))) == 403 && !state.views.pairCode);
    assert(control(allowPhone) == 200 && !http.browser() && http.issuedBrowserCode());
    uint32_t code = state.views.pairCode;
    assert(code >= 100000 && code <= 999999 && remote.remaining() == 120);
    assert(control(allowDesktop) == 429 && state.views.pairCode == code && !http.issuedBrowserCode());
    tick(11000);
    assert(control(allowPhone) == 429 && !http.issuedBrowserCode() && state.views.pairCode == code);
    tick(119999);
    assert(remote.remaining() == 1);
    tick(120000);
    assert(!state.views.pairCode && !remote.remaining());
    assert(receive(post("pair", web, pair(code))) == 403);
    assert(remote.allow(state, true) && state.views.pairCode != code);
    for (int i = 0; i < 5; ++i)
        assert(receive(post("pair", web, pair(code))) == (i == 4 ? 429 : 403));
    assert(!state.views.pairCode && !remote.paired(true) && !remote.allow(state, true));
    tick(130000);
    assert(control(allowPhone) == 200);
    code = state.views.pairCode;
    for (const auto &bad : {host + marker, origin + marker, host + origin, web + host,
                            web + origin, web + marker, host + marker + "Origin: http://10.1.2.3\r\n"})
        assert(receive(post("pair", bad, pair(code))) == 403);
    for (const string bad : {"omavibetv.local.evil", "omavibetv.local:8080", "example.org",
                             "192.168.1.256", "10.0.1", "10.01.0.3", "172.15.1.2", "172.32.0.1",
                             "8.8.8.8", "192.168.4.1@evil", "192.168.4.1/"})
        assert(receive(post("pair", "Host: " + bad + "\r\nOrigin: http://" + bad + "\r\n" + marker,
                            pair(code))) == 403);
    assert(receive(post("pair", "", pair(code))) == 403);
    assert(receive(post("pair", web, pair(code, replacement))) == 403);
    assert(receive(post("pair", "", pair(code, replacement))) == 403);
    assert(receive(post("pair", web, pair(code) + hello)) == 400);
    fail = true;
    assert(receive(post("pair", ap, pair(code))) == 500 && !*http.cookie());
    assert(!remote.paired(true) && state.views.pairCode == code);
    fail = false;
    assert(receive(post("pair", ap, pair(code))) == 200);
    const string phone = phoneToken(), session = web + cookie(phone);
    assert(!state.views.pairCode && savedDesktop == legacy);
    assert(receive(post("pair", web, pair(code))) == 403);
    assert(control(hello, phone) == 401);
    assert(receive(post("remote", web + cookie(original), level)) == 401);
    assert(receive(post("remote", session + cookie(phone), level)) == 400);
    const string extra = "Cookie: a=1; omavibetv=" + phone + "; b=2\r\n";
    assert(receive(post("remote", web + extra, hello)) == 200);
    assert(receive(post("remote", web + "Cookie: omavibetv=" + phone + "; omavibetv=" + phone + "\r\n",
                        level)) == 401);
    assert(receive(post("remote", host + marker + cookie(phone), level)) == 403);
    assert(receive(post("remote", session, manage("pair", "desktop"))) == 403);
    for (const string op : {"sync", "system", "weather", "agents", "palette", "join", "saveWifi",
                            "forgetWifi", "disconnect"})
        assert(receive(post("remote", session, manage(op, "phone"))) == 403);
    const string grant = R"({"kind":"request","op":"webPreview","enabled":true})";
    const string screen = R"({"kind":"request","op":"preview"})";
    assert(receive(post("remote", session, screen)) == 403);
    assert(receive(post("remote", session, grant)) == 403);
    auto titles = [&](int start) {
        const auto& v = state.views;
        return R"({"kind":"request","op":"titles","target":)" + std::to_string(v.workspace) +
            ",\"start\":" + std::to_string(start) + ",\"viewToken\":" + std::to_string(v.viewToken(v.workspace)) + "}";
    };
    assert(receive(post("remote", session, titles(1))) == 403);
    assert(control(grant) == 200 && remote.preview && control(screen) == 403);
    assert(control(titles(1)) == 403);
    assert(receive(post("remote", session, titles(1))) == 212);
    assert(receive(post("remote", session, titles(2))) == 400);
    assert(receive(post("remote", session, screen)) == 207);
    state.views.power = false;
    assert(receive(post("remote", session, titles(1))) == 403);
    assert(receive(post("remote", session, screen)) == 403);
    state.views.power = true;
    const string prefs = R"({"kind":"request","op":"viewPrefs","target":2,"layout":1,"interval":30,"visible":3})";
    assert(receive(post("remote", session, prefs)) == 208 && http.prefs.layout == 1 && http.target == 2);
    assert(control(prefs) == 208 && !state.views.prefs[1].layout); // stage, don't apply until written
    assert(control(R"({"kind":"request","op":"viewPrefs","target":2,"layout":1,"interval":30,"visible":4})") == 400);
    assert(control(R"({"kind":"request","op":"viewPrefs","target":257,"layout":1,"interval":30,"visible":1})") == 400);
    assert(state.brightness == 20);
    assert(receive(post("remote", session, level)) == 200 && state.brightness == 31 && http.browser());
    assert(receive(post("remote", session, R"({"kind":"request","op":"preferences","clock":12,"fontOverride":0})")) == 200);
    assert(receive(post("remote", session, R"({"kind":"request","op":"preferences","save":true})")) == 201);
    assert(receive(post("remote", session, R"({"kind":"request","op":"view","rotation":10})")) == 200);
    assert(receive(post("remote", session, R"({"kind":"request","op":"view","workspace":2})")) == 400);
    assert(receive(post("remote", session, R"({"kind":"request","op":"view","agentStep":1})")) == 400);
    // Exercise both buffers at capacity using the real authenticated parser.
    const string card = "synthetic|Long name #123*|Premium+|Allowance,100,2147483647|Weekly,0,1800";
    for (unsigned batch : {13, 14}) {
        for (int i = 0; i < 64; i += 2) {
            const string body = R"({"kind":"request","op":"agents","batch":)" + std::to_string(batch) +
                R"(,"of":64,"at":)" + std::to_string(i) + R"(,"a":")" + card + R"(","b":")" + card + R"("})";
            assert(body.size() <= 255 && control(body) == 200);
            assert(state.views.agentPages() == (batch == 13 && i < 62 ? 0 : 32));
        }
    }
    assert(receive(post("remote", session, R"({"kind":"request","op":"view","workspace":2})")) == 200);
    assert(receive(post("remote", session, R"({"kind":"request","op":"view","agentStep":-1})")) == 200);
    assert(state.views.agentPage() == 32 && state.views.current().agent->rows[0].reset == 2147483647);
    state.views.configure(2,{1,10,3});
    assert(state.views.viewCount() == 128);
    assert(receive(post("remote", session, titles(128))) == 212);
    char list[1024];
    state.views.titles(http.target, http.start, list);
    assert(string(list) == R"({"titles":["Long name #123 - Weekly"]})");
    const auto direct = R"({"kind":"request","op":"view","target":2,"page":1,"viewToken":)" +
                        std::to_string(state.views.viewToken(2)) + "}";
    assert(receive(post("remote", session, direct)) == 200 && state.views.viewIndex() == 1);
    assert(receive(post("remote", session, R"({"kind":"request","op":"view","target":2,"viewStep":-1})")) == 200);
    assert(state.views.viewIndex() == 128 && state.views.current().row == 1);
    assert(control(R"({"kind":"request","op":"agents","clear":true})") == 200);
    assert(!state.views.agentPages() && state.views.workspace == 1);
    string change = R"({"kind":"request","op":"network","tz":-720,"ssid":")" + string(64,'6') +
                    R"(","key":")" + string(126,'6') + R"("})";
    assert(change.size() <= 255 && receive(post("remote",session,change)) == 202);
    assert(http.network.offset == -720 && strlen(http.network.key) == 63);
    assert(control(change) == 400 && !*http.network.key);
    assert(receive(post("remote",session,R"({"kind":"request","op":"restart"})")) == 403);
    assert(receive(post("remote",session,R"({"kind":"request","op":"restart","confirmed":true})")) == 203);
    tick(140000);
    const auto challenge = manage("challenge","desktop");
    assert(receive(post("remote", session, allowDesktop)) == 403);
    assert(receive(post("remote", session, allowPhone)) == 403 && !http.issuedBrowserCode());
    assert(receive(post("pair", web, challenge)) == 403);
    assert(receive(post("pair", host, challenge)) == 429); // offline
    state.link = Link::Online;
    assert(control(allowPhone) == 200);
    assert(receive(post("pair", host, challenge)) == 429 && !state.views.pairDesktop);
    assert(control(manage("allow", "cancel")) == 200 && !state.views.pairCode);
    tick(150000);
    state.views.power = false;
    assert(!remote.canRequestDesktop(state) && receive(post("pair", host, challenge)) == 429);
    state.views.power = true;
    state.setupKey[0] = 'x';
    assert(!remote.canRequestDesktop(state) && receive(post("pair", host, challenge)) == 429);
    state.setupKey[0] = 0;
    assert(remote.canRequestDesktop(state));
    assert(receive(post("pair", host, challenge)) == 206 && state.views.pairDesktop);
    assert(receive(post("remote", session, screen)) == 403);
    const auto firstCode = state.views.pairCode;
    tick(151000);
    assert(receive(post("pair", host, challenge)) == 206 && remote.remaining() == 119);
    assert(state.views.pairCode == firstCode && !*http.cookie());
    for (int i=0; i<5; ++i)
        assert(receive(post("pair", host, pair(firstCode + (firstCode == 999999 ? -1 : 1), replacement))) == (i==4 ? 429 : 403));
    tick(162000);
    assert(receive(post("pair", host, challenge)) == 429 && !state.views.pairCode);
    tick(270000);
    assert(receive(post("pair", host, challenge)) == 206);
    code = state.views.pairCode;
    assert(receive(post("pair", cookie(phone), pair(code, replacement))) == 403);
    assert(receive(post("pair", "", pair(code, string(64, 'g')))) == 400);
    const string report = R"({"kind":"request","op":"weather","place":"Test","unit":"C","now":4,"code":2,"weekday":4,"forecast":"1,6,61,-2,3,3,0,4,0"})";
    assert(control(report) == 200 && state.views.hasWeather());
    fail = true;
    assert(receive(post("pair", host, pair(code, replacement))) == 500);
    assert(state.views.hasWeather());
    assert(control(hello) == 200 && state.views.pairCode == code);
    fail = false;
    assert(receive(post("pair", host, pair(code, replacement))) == 200);
    assert(!state.views.hasWeather());
    assert(!*http.cookie() && !http.browser() && savedDesktop == digest(replacement.data(), 64));
    assert(!remote.preview && control(hello) == 401 && control(hello, replacement) == 200);
    assert(control(grant, replacement) == 200);
    assert(receive(post("remote", session, hello)) == 200);
    tick(280000);
    assert(control(allowPhone, replacement) == 200);
    assert(receive(post("pair", session, pair(state.views.pairCode))) == 200);
    const string next = phoneToken();
    assert(!remote.preview && phone != next && receive(post("remote", session, hello)) == 401);
    const string renewed = web + cookie(next);
    remote.configure(savedDesktop, savedPhone, persist);
    fail = true;
    assert(receive(post("remote", renewed, manage("revoke", "desktop"))) == 403);
    assert(control(report, replacement) == 200);
    assert(control(manage("revoke", "desktop"), replacement) == 500 && state.views.hasWeather());
    assert(control(hello, replacement) == 200);
    fail = false;
    assert(control(manage("revoke", "desktop"), replacement) == 200);
    assert(!remote.paired(false) && savedDesktop == Digest{} && !state.views.hasWeather());
    assert(control(hello, replacement) == 401 && control(hello) == 401);
    assert(receive(post("remote", renewed, manage("revoke", "phone"))) == 200);
    assert(string(http.cookie()).find("Max-Age=0") != string::npos);
    assert(!remote.paired(true) && savedPhone == Digest{});
    assert(receive(post("remote", renewed, hello)) == 401);
    remote.configure(legacy, {}, persist);
    assert(control(manage("revoke", "desktop")) == 200 && control(hello) == 401);
    remote.configure(legacy, {}, persist);
    assert(remote.allow(state, true));
    const auto pending = post("control", "Authorization: Bearer " + original + "\r\n", hello);
    assert(receive(pending.substr(0, pending.size() - 1)) == 0);
    remote.clear(state);
    assert(http.feed(pending.back(), legacy, state, &remote) == 401);
    assert(!state.views.pairCode && !remote.remaining() && !remote.paired(false));
    webSessions();
    puts("PASS: browser boundaries, pairing, limits, rollover, persistence, replacement and revocation");
}
