#pragma once
#include "maintenance.hpp"
#include <linux/magic.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>

namespace tv {
// S_ISFIFO alone also accepts a filesystem path opened by another process.
inline void privatePipe(int fd) {
    struct stat s{};
    struct statfs filesystem{};
    require(!fstat(fd, &s) && S_ISFIFO(s.st_mode) && s.st_uid == getuid() && !(s.st_mode & 0077) &&
                !fstatfs(fd, &filesystem) && filesystem.f_type == PIPEFS_MAGIC,
            "private_pipe_required");
}
} // namespace tv
