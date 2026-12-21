#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <string_view>
#include <vector>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
struct File {
    int fd;
    ~File() { if (fd >= 0) close(fd); }
};
}

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    const std::string_view mode = argv[1];
    if (mode != "cold" && mode != "warm") return 2;
    const File file{open(argv[2], O_RDONLY | O_CLOEXEC | O_NOFOLLOW)};
    struct stat info {};
    const auto page = sysconf(_SC_PAGESIZE);
    if (file.fd < 0 || fstat(file.fd, &info) != 0 || !S_ISREG(info.st_mode) ||
        info.st_size <= 0 || info.st_size > (1LL << 30) || page <= 0)
        return 1;
    if (mode == "cold") {
        if (fsync(file.fd) != 0 || posix_fadvise(file.fd, 0, 0, POSIX_FADV_DONTNEED) != 0) return 1;
    } else {
        std::array<char, 256 * 1024> buffer;
        for (;;) {
            const auto count = read(file.fd, buffer.data(), buffer.size());
            if (count == 0) break;
            if (count < 0 && errno != EINTR) return 1;
        }
    }
    const auto size = static_cast<std::size_t>(info.st_size);
    const auto page_size = static_cast<std::size_t>(page);
    std::vector<unsigned char> pages((size + page_size - 1) / page_size);
    void *mapping = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, file.fd, 0);
    if (mapping == MAP_FAILED) return 1;
    const int result = mincore(mapping, size, pages.data());
    munmap(mapping, size);
    if (result != 0) return 1;
    const auto resident = std::ranges::count_if(pages, [](auto value) { return (value & 1) != 0; });
    std::printf("%zu %zu\n", static_cast<std::size_t>(resident), pages.size());
}
