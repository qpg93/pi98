#ifndef PI98_LOCAL_HPP
#define PI98_LOCAL_HPP

#include <cstddef>
#include <string>
#include <fcntl.h>

namespace pi98 {

const std::size_t text_limit = 64UL * 1024UL;

class Fd {
public:
    explicit Fd(int fd = -1) : fd_(fd) {}
    ~Fd();
    int get() const { return fd_; }
    void reset(int fd);
    int release();
private:
    Fd(const Fd&);
    Fd& operator=(const Fd&);
    int fd_;
};

// Open a path one component at a time. Never follow symlinks or '..'.
int open_local(const std::string& path, int flags);
std::string read_text(int fd, std::size_t limit, bool single_link);
void validate_text(const std::string& text, std::size_t limit);
std::string preview_text(const std::string& text);
std::string preview_line(const std::string& text);
bool approve(const std::string& preview);

}

#endif
