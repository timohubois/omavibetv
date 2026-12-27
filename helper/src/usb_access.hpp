#pragma once

#include "maintenance.hpp"
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <unistd.h>

namespace tv {
// Linux usb-serial uses major 188 and the ttyUSB number as its minor.
inline bool usbNode(const std::string& path, const struct stat& st) {
    return S_ISCHR(st.st_mode) && st.st_uid == 0 && major(st.st_rdev) == 188 &&
           path == "/dev/ttyUSB" + std::to_string(minor(st.st_rdev));
}

// No opens on detection. Bind a consent request to this particular devtmpfs
// inode, not just a tty number which may be reused after a disconnect.
inline Json missingUsbAccess(const Json& candidates) {
    Json missing = Json::object();
    for (const auto& candidate : candidates) {
        const auto& path = candidate.get_ref<const std::string&>();
        struct stat st{};
        if (lstat(path.c_str(), &st) == 0 && usbNode(path, st) &&
            access(path.c_str(), R_OK | W_OK) < 0 && errno == EACCES)
            missing[path] = std::to_string(st.st_ino);
    }
    return missing;
}

inline Json authorizeUsb(const std::string& path, std::string_view inode) {
    const uid_t uid = getuid();
    require(uid != 0 && uid == geteuid(), "usb_access_failed");
    constexpr std::string_view prefix = "/dev/ttyUSB";
    require(path.starts_with(prefix) && path.size() > prefix.size() && path.size() <= prefix.size() + 5 &&
            path.find_first_not_of("0123456789", prefix.size()) == std::string::npos, "invalid_port");
    struct stat expected{};
    require(lstat(path.c_str(), &expected) == 0 && usbNode(path, expected) &&
            inode == std::to_string(expected.st_ino), "usb_changed");

    // Pin without opening the UART, changing DTR or reading any data. Reuse
    // detect's CH340 sysfs checks while holding the selected node, and make
    // sure the device name still refers to it before and after authentication.
    struct Pin {
        int fd;
        ~Pin() { if (fd >= 0) close(fd); }
    } pin{open(path.c_str(), O_PATH | O_NOFOLLOW | O_CLOEXEC)};
    struct stat node{};
    require(pin.fd > STDERR_FILENO && fstat(pin.fd, &node) == 0 && usbNode(path, node) &&
            node.st_dev == expected.st_dev && node.st_ino == expected.st_ino, "usb_changed");
    const auto candidates = detect();
    auto current = [&] {
        struct stat st{};
        return lstat(path.c_str(), &st) == 0 && st.st_dev == node.st_dev && st.st_ino == node.st_ino;
    };
    require(std::find(candidates.begin(), candidates.end(), path) != candidates.end() && current(), "usb_changed");
    if (faccessat(pin.fd, "", R_OK | W_OK, AT_EMPTY_PATH) < 0) {
        // Never widen an existing ACL mask or unmask other users' entries.
        require(errno == EACCES && (node.st_mode & 0060) == 0060, "usb_access_failed");
        const std::string acl = "u:" + std::to_string(uid) + ":rw";
        const pid_t child = fork();
        require(child >= 0, "usb_access_failed");
        if (!child) {
            // pkexec closes extra descriptors. Pass only the pinned O_PATH
            // handle on stdin; setfacl follows this command-line link even
            // if another adapter takes over /dev/ttyUSBn during the prompt.
            if (dup2(pin.fd, STDIN_FILENO) >= 0)
                execl("/usr/bin/pkexec", "pkexec", "--disable-internal-agent", "/usr/bin/setfacl",
                      "-n", "-m", acl.c_str(), "--", "/proc/self/fd/0", nullptr);
            _exit(127);
        }
        int status = 0;
        while (waitpid(child, &status, 0) < 0)
            require(errno == EINTR, "usb_access_failed");
        require(WIFEXITED(status), "usb_access_failed");
        require(WEXITSTATUS(status) != 126, "usb_access_cancelled");
        require(WEXITSTATUS(status) == 0 && faccessat(pin.fd, "", R_OK | W_OK, AT_EMPTY_PATH) == 0,
                "usb_access_failed");
    }
    require(current(), "usb_changed");
    return {{"operation", "authorize"}, {"port", path}, {"inode", inode}};
}
} // namespace tv
