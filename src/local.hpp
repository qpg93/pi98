#ifndef PI98_LOCAL_HPP
#define PI98_LOCAL_HPP

#include <cstddef>
#include <string>
#include <map>
#include <fcntl.h>
#include <sys/stat.h>

namespace pi98 {

const std::size_t text_limit = 64UL * 1024UL;
const std::size_t read_page_lines = 2000;
const std::size_t read_page_bytes = 50UL * 1024UL;
const std::size_t read_range_max = 2147483647UL;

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
std::string read_line_range(int fd, std::size_t first, std::size_t last);
bool same_file(const struct stat& a, const struct stat& b);
bool same_read_version(const struct stat& a, const struct stat& b);
struct LineIndex {
    LineIndex() : version() {}
    struct stat version;
    typedef std::map<std::size_t, off_t> Offsets;
    Offsets offsets;
    void remember(std::size_t line, off_t byte);
};
std::string read_text_page(int fd, std::size_t offset, std::size_t limit, std::size_t byte_limit, LineIndex* index);
void validate_text(const std::string& text, std::size_t limit);
std::string preview_text(const std::string& text);
std::string preview_line(const std::string& text);
double clock_seconds();
std::string approval_answer(const std::string& preview);
bool approve(const std::string& preview);

}

#endif
