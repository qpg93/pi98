#include "local.hpp"

#include <cerrno>
#include <iostream>
#include <stdexcept>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

namespace pi98 {

Fd::~Fd() { reset(-1); }

void Fd::reset(int fd)
{
    if (fd_ >= 0)
        close(fd_);
    fd_ = fd;
}

int Fd::release()
{
    const int fd = fd_;
    fd_ = -1;
    return fd;
}

int open_local(const std::string& path, int flags)
{
    if (path.empty() || path.find('\0') != std::string::npos) {
        errno = EINVAL;
        return -1;
    }
    Fd dir(open(path[0] == '/' ? "/" : ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (dir.get() < 0)
        return -1;
    std::string::size_type start = 0;
    for (;;) {
        start = path.find_first_not_of('/', start);
        if (start == std::string::npos)
            return openat(dir.get(), ".", flags | O_NOFOLLOW | O_CLOEXEC);
        const std::string::size_type slash = path.find('/', start);
        const std::string part = path.substr(start, slash - start);
        if (part == "..") {
            errno = EINVAL;
            return -1;
        }
        if (slash == std::string::npos)
            return openat(dir.get(), part.c_str(), flags | O_NOFOLLOW | O_CLOEXEC);
        const int child = openat(dir.get(), part.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (child < 0)
            return -1;
        dir.reset(child);
        start = slash + 1;
    }
}

bool same_file(const struct stat& a, const struct stat& b)
{
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino && a.st_mode == b.st_mode &&
           a.st_uid == b.st_uid && a.st_gid == b.st_gid && a.st_size == b.st_size &&
           a.st_mtim.tv_sec == b.st_mtim.tv_sec && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec;
}

bool same_read_version(const struct stat& a, const struct stat& b)
{
    return a.st_nlink == 1 && b.st_nlink == 1 && same_file(a, b) &&
           a.st_ctim.tv_sec == b.st_ctim.tv_sec && a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
}

void validate_text(const std::string& text, std::size_t limit)
{
    if (text.size() > limit)
        throw std::runtime_error("Text exceeds the size limit");
    for (std::size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = text[i];
        if (c > 0 && c < 128)
            continue;
        const unsigned int rest = c >= 0xc2 && c <= 0xdf ? 1 :
                                  c >= 0xe0 && c <= 0xef ? 2 :
                                  c >= 0xf0 && c <= 0xf4 ? 3 : 0;
        if (!rest || rest > text.size() - i - 1)
            throw std::runtime_error("Expected UTF-8 text without NUL bytes");
        const unsigned char next = text[i + 1];
        if ((c == 0xe0 && next < 0xa0) || (c == 0xed && next >= 0xa0) ||
            (c == 0xf0 && next < 0x90) || (c == 0xf4 && next >= 0x90))
            throw std::runtime_error("Invalid UTF-8 text");
        for (unsigned int n = 0; n < rest; ++n) {
            const unsigned char byte = text[++i];
            if (byte < 0x80 || byte > 0xbf)
                throw std::runtime_error("Invalid UTF-8 text");
        }
    }
}

std::string read_text(int fd, std::size_t limit, bool single_link)
{
    struct stat info;
    if (fd < 0 || fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || (single_link && info.st_nlink != 1))
        throw std::runtime_error("Expected a readable regular file");
    if (info.st_size > static_cast<off_t>(limit))
        throw std::runtime_error("File exceeds the size limit");
    std::string text;
    if (info.st_size > 0)
        text.reserve(static_cast<std::size_t>(info.st_size));
    char buffer[4096];
    for (;;) {
        const ssize_t count = read(fd, buffer, sizeof(buffer));
        if (count < 0 && errno == EINTR)
            continue;
        if (count < 0)
            throw std::runtime_error("Could not read file");
        if (!count)
            break;
        text.append(buffer, static_cast<std::size_t>(count));
        if (text.size() > limit)
            throw std::runtime_error("File exceeds the size limit");
    }
    validate_text(text, limit);
    return text;
}

static std::string escaped(const std::string& text, bool multiline)
{
    static const char hex[] = "0123456789abcdef";
    std::string output;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = text[i];
        if (c == '\\') {
            output += "\\\\";
        } else if ((c >= 32 && c < 127) || (multiline && c == '\n')) {
            output += text[i];
        } else {
            output += "\\x";
            output += hex[c >> 4];
            output += hex[c & 15];
        }
    }
    return output;
}

std::string preview_text(const std::string& text) { return escaped(text, true); }
std::string preview_line(const std::string& text) { return escaped(text, false); }

double clock_seconds()
{
    struct timespec stamp;
    if (clock_gettime(CLOCK_MONOTONIC, &stamp) != 0)
        throw std::runtime_error("Cannot read the monotonic clock");
    return stamp.tv_sec + stamp.tv_nsec / 1000000000.0;
}

std::string approval_answer(const std::string& preview)
{
    if (!isatty(STDIN_FILENO) || !isatty(STDERR_FILENO))
        return "";
    // Discard queued terminal input (for example, a multiline prompt paste).
    if (tcflush(STDIN_FILENO, TCIFLUSH) != 0)
        throw std::runtime_error("Cannot prepare the terminal for approval");
    std::cerr << '\n' << preview << '\n';
    std::cerr << "Approve this action? [y/N]: " << std::flush;
    std::string answer;
    return std::getline(std::cin, answer) ? answer : "";
}

bool approve(const std::string& preview)
{
    const std::string answer = approval_answer(preview);
    return answer == "y" || answer == "yes";
}

} // namespace pi98
