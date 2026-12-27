// Run in an empty scratch directory: c++ -std=c++20 /path/to/usb-access.cpp -o test && ./test
// Stand in for the kernel's tty metadata, CH340 discovery and pkexec. The real
// O_PATH, dup2, fork and exec operate only on two ordinary files and this test.
#include "maintenance.hpp"
#include <cassert>
#include <fcntl.h>
#include <fstream>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

namespace tv {
constexpr std::string_view port = "/dev/ttyUSB7";
static bool ch340 = true;
static uid_t uid = 1234;
static mode_t mode = S_IFCHR | 0660;
static dev_t device = makedev(188, 7);
Json detect() { return ch340 ? Json::array({port}) : Json::array(); }
uid_t getuid() { return uid; }
uid_t geteuid() { return uid; }
int tty(struct stat* st) {
    st->st_mode = mode;
    st->st_rdev = device;
    st->st_uid = 0;
    return 0;
}
constexpr auto lstat = [](const char* path, struct stat* st) {
    assert(path == port);
    return ::lstat("node", st) < 0 ? -1 : tty(st);
};
int open(const char* path, int flags) {
    assert(path == port && flags == (O_PATH | O_NOFOLLOW | O_CLOEXEC));
    return ::open("node", flags);
}
constexpr auto fstat = [](int fd, struct stat* st) {
    return ::fstat(fd, st) < 0 ? -1 : tty(st);
};
int access(const char* path, int flags) {
    assert(path == port && flags == (R_OK | W_OK));
    if (fs::exists("granted")) return 0;
    errno = EACCES;
    return -1;
}
int faccessat(int fd, const char* path, int flags, int options) {
    assert(fd > 2 && !*path && options == AT_EMPTY_PATH);
    return access(port.data(), flags);
}
int execl(const char* program, const char* name, const char* option, const char* acl,
          const char* mask, const char* modify, const char* rule, const char* separator,
          const char* path, std::nullptr_t) {
    using namespace std::literals;
    assert(program == "/usr/bin/pkexec"sv && name == "pkexec"sv && option == "--disable-internal-agent"sv);
    assert(acl == "/usr/bin/setfacl"sv && mask == "-n"sv && modify == "-m"sv && rule == "u:1234:rw"sv);
    assert(separator == "--"sv && path == "/proc/self/fd/0"sv);
    return ::execl("/proc/self/exe", "mock", path, nullptr);
}
} // namespace tv
#include "usb_access.hpp"

int main(int argc, char** argv) {
    using namespace tv;
    if (argc == 2) {
        assert((fcntl(0, F_GETFL) & O_PATH) && fs::equivalent(argv[1], "node"));
        std::ofstream("prompted");
        if (fs::exists("cancel")) return 126;
        if (fs::exists("deny")) return 127;
        if (fs::exists("ineffective")) return 0;
        if (fs::exists("another")) {
            fs::rename("node", "unplugged");
            fs::rename("another", "node");
            assert(fs::equivalent(argv[1], "unplugged") && !fs::equivalent(argv[1], "node"));
        }
        std::ofstream("granted");
        return 0;
    }
    char dir[] = "access.XXXXXX";
    assert(mkdtemp(dir));
    fs::current_path(dir);
    std::ofstream("node");
    const std::string path(port);
    const std::string inode = missingUsbAccess(detect()).at(path);
    auto reject = [&](std::string_view code, bool prompted = false) {
        try { authorizeUsb(path, inode); assert(false); }
        catch (const Error& e) { assert(e.what() == code); }
        assert(fs::remove("prompted") == prompted);
    };
    assert(!fs::exists("prompted"));
    tv::uid = 0;
    reject("usb_access_failed");
    tv::uid = 1234;
    ch340 = false;
    reject("usb_changed");
    ch340 = true;
    device = makedev(188, 8);
    reject("usb_changed");
    device = makedev(188, 7);
    mode = S_IFLNK | 0777;
    reject("usb_changed");
    mode = S_IFCHR | 0640;
    reject("usb_access_failed");
    mode = S_IFCHR | 0660;
    for (auto flag : {"cancel", "deny", "ineffective"}) {
        std::ofstream{flag};
        reject(std::string_view(flag) == "cancel" ? "usb_access_cancelled" : "usb_access_failed", true);
        fs::remove(flag);
    }
    assert(authorizeUsb(path, inode).at("inode") == inode && fs::remove("prompted"));
    assert(missingUsbAccess(detect()).empty());
    assert(authorizeUsb(path, inode).at("port") == path && !fs::exists("prompted"));
    fs::remove("granted");
    std::ofstream("another");
    reject("usb_changed", true); // Replacement while the system prompt is open.
    reject("usb_changed");       // Stale consent before a second prompt.
    fs::current_path("..");
    fs::remove_all(dir);
    puts("PASS: USB eligibility, consent, fixed ACL, pinned descriptor, cancellation and substitution");
}
