#include "settings.h"
#include <cassert>
#include <cstring>
#include <string>

namespace tv {
unsigned profileWritesForTest();
void dropProfileWriteForTest();
uint8_t *profileBytesForTest();
} // namespace tv

using namespace tv;

// The first five formats share the current prefix, but end with a checksum
// at byte 260, 300, 312, 316 or 324. Build those images independently of the reader.
static void seal(uint32_t format, size_t size) {
    auto *bytes = profileBytesForTest();
    memcpy(bytes, &format, sizeof(format));
    const auto checksum = digest(bytes, size);
    memcpy(bytes + size, checksum.data(), checksum.size());
    memset(bytes + size + checksum.size(), 0xff, 392 - size - checksum.size());
}

static void check(const Join &join, const State &saved, const Digest &phone) {
    Join restored{};
    State cold;
    cold.views.prefs[0] = {2, 30, 2}; // A legacy load must also replace existing values.
    Digest mobile{};
    assert(loadProfile(restored, cold, &mobile));
    assert(!memcmp(&restored, &join, sizeof(join)) && mobile == phone);
    assert(!memcmp(&cold.colors, &saved.colors, sizeof(Palette)));
    assert(!memcmp(&cold.date, &saved.date, sizeof(DateStyle)));
    assert(cold.brightness == saved.brightness && cold.hour12 == saved.hour12 && cold.font == saved.font);
    assert(cold.follow == saved.follow && cold.clock == saved.clock && cold.fontOverride == saved.fontOverride);
    assert(cold.views.rotation == saved.views.rotation && cold.views.lockFollow == saved.views.lockFollow);
    assert(!memcmp(cold.views.prefs.data(), saved.views.prefs.data(), sizeof(saved.views.prefs)));
}

static void autosave(const Join& network, const Digest& phone) {
    State s;
    s.link = Link::Online;
    assert(saveProfile(network, s, phone));
    auto before = profileWritesForTest();
    auto edit = [&](const char* frame) { assert(request(frame, s, nullptr) == Reply::Applied); };
    const uint32_t start = UINT32_MAX - 100;
    s.tick(start);
    edit(R"({"kind":"request","op":"brightness","percent":31})");
    s.tick(start + 500);
    edit(R"({"kind":"request","op":"brightness","percent":72})");
    edit(R"({"kind":"request","op":"view","rotation":30})");
    edit(R"({"kind":"request","op":"preferences","clock":12,"fontOverride":2,"follow":false,"colors":"112233aabbccddeeff123456fc9756","lockFollow":false})");
    assert(s.brightness == 72 && !s.views.lockFollow && s.views.rotation == 30);
    assert(request(R"({"kind":"request","op":"preferences","clock":24,"lockFollow":1})",s,nullptr) == Reply::Invalid);
    s.tick(start + 1249);
    assert(flushDisplayEdits(s) && profileWritesForTest() == before);
    assert(saveWorkspace(2, {1, 15, 3}) && saveWorkspace(2, {1, 0, 3}));
    assert(saveAccess({5}, {6}));
    s.tick(start + 1250);
    assert(flushDisplayEdits(s) && profileWritesForTest() == before + 4);
    Join restored{};
    State cold;
    Digest mobile{};
    assert(loadProfile(restored, cold, &mobile) && restored.verifier == Digest{5} && mobile == Digest{6});
    assert(cold.brightness == 72 && cold.views.rotation == 30 && cold.clock == 12 && cold.hour12);
    assert(!cold.follow && cold.fontOverride == 2 && cold.colors.urgent == rgb565(0xfc9756));
    assert(!cold.views.lockFollow && cold.views.prefs[1].interval == 0 && cold.views.resumeIntervals[1] == 15);
    before = profileWritesForTest();
    edit(R"({"kind":"request","op":"brightness","percent":23})");
    edit(R"({"kind":"request","op":"brightness","percent":72})");
    edit(R"({"kind":"request","op":"view","power":false})");
    edit(R"({"kind":"request","op":"sync","epoch":1800000000,"offsetMinutes":0,"hour12":false})");
    edit(R"({"kind":"request","op":"palette","background":"#FFFFFF","foreground":"#333333","bright_foreground":"#111111","accent":"#abcdef","font":0})");
    assert(flushDisplayEdits(s,true) && profileWritesForTest() == before && !s.edits.fields);
    edit(R"({"kind":"request","op":"brightness","percent":65})");
    dropProfileWriteForTest();
    assert(!flushDisplayEdits(s,true) && s.edits.failed && profileWritesForTest() == ++before);
    assert(!flushDisplayEdits(s,true) && profileWritesForTest() == before);
    assert(loadProfile(restored, cold) && cold.brightness == 72 && cold.views.power);
    edit(R"({"kind":"request","op":"brightness","percent":65})");
    assert(flushDisplayEdits(s,true) && !s.edits.failed);
    assert(loadProfile(restored, cold) && cold.brightness == 65 && cold.views.prefs[1].layout == 1);
    edit(R"({"kind":"request","op":"view","workspace":1})");
    assert(flushDisplayEdits(s,true) && loadProfile(restored, cold) && cold.views.rotation == 30);

    // The USB dashboard sends brightness explicitly, unlike automatic clock
    // and palette sync. Never promote a diagnostic blackout to a boot value.
    before = profileWritesForTest();
    Join usb{};
    assert(request(R"({"kind":"request","op":"brightness","percent":0})", s, &usb) == Reply::Applied);
    assert(flushDisplayEdits(s, true) && profileWritesForTest() == before);
    assert(request(R"({"kind":"request","op":"brightness","percent":45})", s, &usb) == Reply::Applied);
    assert(request(R"({"kind":"request","op":"sync","epoch":1800000001,"offsetMinutes":0,"hour12":false})", s, &usb) == Reply::Applied);
    assert(s.edits.fields == DisplayEdits::Brightness && flushDisplayEdits(s, true));
    assert(profileWritesForTest() == before + 1 && loadProfile(restored, cold));
    assert(cold.brightness == 45 && cold.clock == 12 && cold.hour12 && cold.fontOverride == 2);
}

static void displayModes(const Join& network, const Digest& phone) {
    State s;
    s.link = Link::Online;
    s.views.configure(2, {1, 10, 3});
    assert(saveProfile(network, s, phone));
    auto before = profileWritesForTest();
    auto edit = [&](const std::string& fields, Reply expected = Reply::Applied) {
        const auto frame = R"({"kind":"request","op":)" + fields + "}";
        assert(request(frame.c_str(),s,nullptr) == expected);
    };
    constexpr auto initial = R"("agents","batch":1,"at":0,"of":2,"a":"codex|Codex #1*|Pro|5h,60,-1|Weekly,90,600","b":"cursor|Cursor||Monthly,30,-1|")";
    constexpr auto updated = R"("agents","batch":2,"at":0,"of":2,"a":"cursor|Cursor||Monthly,45,-1|","b":"codex|Codex #1|Plus|5h,25,-1|Weekly,16,100")";
    constexpr auto missing = R"("agents","batch":3,"at":0,"of":1,"a":"codex|Codex #1||5h,60,-1|")";
    auto& v = s.views;
    edit(initial);
    const auto select = [](unsigned page, uint32_t token) {
        return R"("view","target":2,"page":)" + std::to_string(page) +
               ",\"viewToken\":" + std::to_string(token);
    };
    const auto choice = select(2, v.viewToken(2));
    edit(choice + R"(,"mode":1,"seconds":15)");
    assert(v.mode() == 1 && v.viewIndex() == 2);
    s.tick(15000);
    assert(v.viewIndex() == 3 && v.workspace == 2);
    edit(choice + R"(,"mode":2,"seconds":5)");
    s.tick(20000);
    assert(v.workspace == 1);
    // Delayed Static targets the displayed frame, not the current workspace.
    edit(choice + R"(,"mode":0)");
    assert(v.mode() == 0 && v.workspace == 2 && v.viewIndex() == 2);
    for (auto bad : {R"(,"mode":3)", R"(,"mode":true)", R"(,"mode":0,"seconds":5)",
                     R"(,"mode":2,"seconds":15)", R"(,"mode":1,"seconds":60)", R"(,"seconds":10)"})
        edit(choice + bad, Reply::Invalid);
    s.tick(20749);
    assert(flushDisplayEdits(s) && profileWritesForTest() == before);
    s.tick(20750);
    assert(flushDisplayEdits(s) && profileWritesForTest() == ++before);
    edit(updated);
    edit(choice, Reply::Invalid);
    assert(v.viewIndex() == 3 && v.mode() == 0 && v.current().agent->rows[1].left == 16);
    edit(missing);
    assert(v.viewIndex() == 1);
    edit(updated);
    assert(v.viewIndex() == 3);
    s.tick(80000);
    assert(v.workspace == 2 && v.viewIndex() == 3 && flushDisplayEdits(s));
    s.tick(120000);
    assert(v.workspace == 1 && v.available() == 1 && flushDisplayEdits(s));
    Join restored{};
    Digest mobile{};
    s = {};
    assert(loadProfile(restored,s,&mobile) && mobile == phone);
    assert(v.workspace == 1 && v.navigation.target == 2 && v.mode() == 0);
    edit(updated);
    assert(v.workspace == 2 && v.viewIndex() == 3 && v.resumeIntervals[1] == 15);
    assert(profileWritesForTest() == before && !s.edits.fields);
    v.configure(2, {0, 15, 3});
    assert(v.viewIndex() == 2 && v.current().duo);
    v.configure(2, {1, 15, 3});
    assert(v.viewIndex() == 3 && v.current().row == 1);
    const auto page = select(3,v.viewToken(2));
    edit(page + R"(,"mode":2)");
    assert(v.rotation == 5);
    edit(R"("view","step":1)");
    assert(v.mode() == 2 && v.workspace == 1);
    edit(page + R"(,"mode":1)");
    assert(flushDisplayEdits(s,true) && profileWritesForTest() == ++before);
    s.tick(14999);
    assert(v.viewIndex() == 3);
    s.tick(15000);
    assert(v.viewIndex() == 1 && flushDisplayEdits(s) && profileWritesForTest() == before);
    s = {};
    assert(loadProfile(restored,s));
    edit(updated);
    assert(v.mode() == 1 && v.viewIndex() == 3 && v.navigation.workspaceSeconds == 5);
}

int main() {
    const Join join{"sample", "test-only", "0123456789abcdef0123456789abcdef", "UTC0", {1}};
    const Digest phone{2}, replacement{3};
    autosave(join, phone);
    displayModes(join, phone);
    Join paired = join;
    paired.verifier = {4};
    State saved;
    assert(saved.follow && saved.fontOverride == -1 && saved.clock == 0);
    assert(saved.views.prefs[0].layout == 0 && saved.views.prefs[0].interval == 0);
    for (int i = 1; i < 4; ++i) assert(saved.views.prefs[i].layout == 0);
    saved.link = Link::Online;
    saved.colors = {1, 2, 3, 4, 5};
    saved.brightness = 71;
    saved.hour12 = true;
    saved.font = Font::Liberation;
    saved.date = {"de", 2};
    saved.follow = false;
    saved.clock = 12;
    saved.fontOverride = 2;
    saved.views.rotation = 60;
    constexpr WorkspacePrefs change{2, 5, 2};
    auto *bytes = profileBytesForTest();
    Join unused{};
    State cold;
    assert(forgetProfile() && blankProfile() && !saveWorkspace(1, change));
    // Browser changes overwrite only through the new terminating NUL.
    Join changed = join;
    strcpy(changed.ssid, "a-longer-network-name");
    strcpy(changed.key, "test-only-longer-passphrase");
    assert(saveProfile(changed, saved, phone));
    strcpy(changed.ssid, join.ssid);
    strcpy(changed.key, join.key);
    assert(saveProfile(changed, saved, phone));
    assert(!memcmp(bytes + sizeof(uint32_t), &join, sizeof(join)));
    check(join, saved, phone);
    dropProfileWriteForTest();
    assert(!forgetNetwork());
    check(join, saved, phone);
    assert(forgetNetwork() && !blankProfile());
    check(Join{}, saved, Digest{});
    assert(!saveAccess(join.verifier, phone));
    assert(saveProfile(join, saved, phone));
    check(join, saved, phone);
    assert(forgetProfile() && blankProfile());
    bytes[355] = 0;
    assert(!blankProfile());

    for (size_t size : {260, 300, 312, 316, 324}) {
        const Digest original = size == 260 ? Digest{} : phone;
        for (bool access : {false, true}) {
            State legacy = saved;
            if (size < 316) legacy.colors.urgent = legacy.colors.bright; // Unknown legacy custom palette.
            if (size == 260) {
                legacy.date = {};
                legacy.follow = true;
                legacy.clock = legacy.views.rotation = 0;
                legacy.fontOverride = -1;
            }
            assert(saveProfile(join, saved, phone));
            seal(size == 260 ? 0x4f565401 : size == 300 ? 0x4f565402 : size == 312 ? 0x4f565403 : size == 316 ? 0x4f565404 : 0x4f565405, size);
            unsigned before = profileWritesForTest();
            bytes[size + 31] ^= 1;
            assert(!loadProfile(unused, cold) && !saveWorkspace(4, change) && !saveAccess({}, {}));
            bytes[size + 31] ^= 1;
            check(join, legacy, original);
            assert(saveWorkspace(1, legacy.views.prefs[0]) && profileWritesForTest() == before);
            if (access) {
                assert(saveAccess(paired.verifier, replacement));
                check(paired, legacy, replacement);
            } else {
                assert(saveWorkspace(4, change));
                legacy.views.prefs[3] = change;
                check(join, legacy, original);
            }
            assert(profileWritesForTest() == before + 1 && bytes[0] == 6);
        }
    }

    // A layout 3 manual theme recovers its native warning color without a write.
    State old = saved;
    old.colors = {};
    old.views.prefs[0] = {0, 30, 2};
    assert(saveProfile(join, old, phone));
    seal(0x4f565403, 312);
    const auto count = profileWritesForTest();
    check(join, old, phone);
    assert(profileWritesForTest() == count);
    // The new default must not replace an existing Duo choice on reload.
    saved.views.prefs[0] = {2, 0, 7};
    assert(saveProfile(join, saved, phone));
    check(join, saved, phone);
    saved.views.prefs[0] = {1, 30, 4};
    saved.views.prefs[1] = {2, 0, 1};
    saved.views.prefs[2] = {2, 15, 5};
    saved.views.prefs[3] = {1, 10, 2};
    assert(saveProfile(join, saved, phone));
    check(join, saved, phone);
    unsigned before = profileWritesForTest();
    assert(!saveWorkspace(0, change) && !saveWorkspace(5, change));
    assert(!saveWorkspace(1, {3, 0, 1}) && !saveWorkspace(2, {0, 60, 1}));
    assert(!saveWorkspace(3, {0, 5, 0}) && !saveWorkspace(4, {0, 5, 4}));
    cold.link = Link::Online;
    cold.views.prefs[1] = {0, 5, 7};
    assert(!saveProfile(join, cold, phone) && profileWritesForTest() == before);
    check(join, saved, phone);

    dropProfileWriteForTest();
    assert(!saveWorkspace(3, change) && profileWritesForTest() == before + 1);
    check(join, saved, phone);
    assert(saveWorkspace(3, change) && saveWorkspace(3, change));
    assert(profileWritesForTest() == before + 2);
    saved.views.prefs[2] = change;
    check(join, saved, phone);
    assert(saveAccess(paired.verifier, replacement));
    check(paired, saved, replacement);

    before = profileWritesForTest();
    for (size_t i = 300; i < 392; ++i) {
        bytes[i] ^= 1;
        assert(!loadProfile(unused, cold) && !blankProfile());
        bytes[i] ^= 1;
    }
    // Even checksum-correct images must reject malformed workspace fields.
    for (size_t i : {300, 304, 308, 311, 316, 320, 356, 357, 358, 359}) {
        const auto old = bytes[i];
        bytes[i] = i == 311 ? 4 : 0xff;
        seal(0x4f565406, 360);
        assert(!loadProfile(unused, cold) && !saveWorkspace(1, change) && !saveAccess({}, {}));
        bytes[i] = old;
    }
    assert(profileWritesForTest() == before);
    assert(forgetProfile() && blankProfile());
}
