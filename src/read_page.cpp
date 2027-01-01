#include "local.hpp"

#include <cerrno>
#include <cstring>
#include <sstream>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>

namespace pi98 {
namespace {

class LineReader {
public:
    LineReader(int fd, off_t size, std::size_t cap) : fd_(fd), remaining_(size), cap_(cap), begin_(0), end_(0) {}

    off_t unread() const { return remaining_ + static_cast<off_t>(end_ - begin_); }

    bool available()
    {
        if (begin_ != end_)
            return true;
        if (remaining_ <= 0)
            return false;
        const std::size_t count = remaining_ < static_cast<off_t>(sizeof(buffer_)) ?
                                  static_cast<std::size_t>(remaining_) : sizeof(buffer_);
        ssize_t received;
        do {
            received = read(fd_, buffer_, count);
        } while (received < 0 && errno == EINTR);
        if (received < 0)
            throw std::runtime_error("Could not read file");
        if (!received) {
            remaining_ = 0;
            return false;
        }
        remaining_ -= received;
        begin_ = 0;
        end_ = static_cast<std::size_t>(received);
        return true;
    }

    // A null page skips the line without allocating. A non-null page may be
    // partially appended on overflow; the caller discards the incomplete line.
    bool take_line(std::string* page)
    {
        while (available()) {
            const char* start = buffer_ + begin_;
            const char* newline = static_cast<const char*>(std::memchr(start, '\n', end_ - begin_));
            const std::size_t bytes = newline ? static_cast<std::size_t>(newline - start) + 1 : end_ - begin_;
            if (page) {
                if (bytes > cap_ - page->size())
                    return false;
                page->append(start, bytes);
            }
            begin_ += bytes;
            if (newline)
                break;
        }
        return true;
    }

private:
    int fd_;
    off_t remaining_;
    std::size_t cap_;
    std::size_t begin_;
    std::size_t end_;
    char buffer_[8192];
};

} // namespace

// Exact attachments, unlike tool pages, cannot silently stop at a byte cap.
std::string read_line_range(int fd, std::size_t first, std::size_t last)
{
    struct stat before, after;
    if (fd < 0 || fstat(fd, &before) || !S_ISREG(before.st_mode) || before.st_nlink != 1)
        throw std::runtime_error("Expected a readable regular file without hard links");
    if (!first || last < first || last > read_range_max)
        throw std::runtime_error("Invalid attachment line range");
    LineReader reader(fd, before.st_size, text_limit);
    std::string text;
    for (std::size_t line = 1; line <= last; ++line) {
        if (!reader.available())
            throw std::runtime_error("Attachment line range extends beyond the file");
        if (!reader.take_line(line < first ? 0 : &text))
            throw std::runtime_error("Selected lines exceed 64 KiB; choose a narrower range");
    }
    if (fstat(fd, &after) || !same_read_version(before, after))
        throw std::runtime_error("File changed during attachment read; request it again");
    validate_text(text, text_limit);
    return text;
}

void LineIndex::remember(std::size_t line, off_t byte)
{
    if (offsets.size() >= 256 && !offsets.count(line))
        offsets.erase(offsets.begin());
    offsets[line] = byte;
}

std::string read_text_page(int fd, std::size_t offset, std::size_t limit, std::size_t byte_limit, LineIndex* index)
{
    struct stat info;
    if (fd < 0 || fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_nlink != 1)
        throw std::runtime_error("Expected a readable regular file without hard links");
    if (offset == 0 || limit == 0 || limit > read_page_lines || !byte_limit || byte_limit > read_page_bytes)
        throw std::runtime_error("Invalid read range");
    // The descriptor is freshly opened for this approved call. Seek only to
    // complete line boundaries observed in the same version of the file.
    std::size_t line = 1;
    off_t start = 0;
    if (index) {
        if (!same_read_version(index->version, info)) {
            index->offsets.clear();
            index->version = info;
        }
        LineIndex::Offsets::const_iterator it = index->offsets.upper_bound(offset);
        if (it != index->offsets.begin()) {
            --it;
            if (lseek(fd, it->second, SEEK_SET) == it->second) {
                start = it->second;
                line = it->first;
            }
        }
    }
    LineReader reader(fd, info.st_size - start, byte_limit);
    for (; line < offset; ++line) {
        if (!reader.available())
            throw std::runtime_error("Read offset is beyond the end of the file");
        reader.take_line(0);
        if (index && line % 16384 == 0)
            index->remember(line + 1, info.st_size - reader.unread());
    }
    if (offset > 1 && !reader.available())
        throw std::runtime_error("Read offset is beyond the end of the file");

    const off_t page_start = info.st_size - reader.unread();
    std::string page;
    std::size_t lines = 0;
    bool clipped = false;
    while (lines < limit && reader.available()) {
        const std::size_t before = page.size();
        if (!reader.take_line(&page)) {
            page.resize(before);
            clipped = true;
            break;
        }
        ++lines;
    }
    if (clipped && !lines) {
        std::ostringstream notice;
        if (byte_limit < read_page_bytes) {
            notice << "[Line " << offset << " exceeds the context limit of " << byte_limit
                   << " bytes. Request this page separately or use offset=" << offset + 1 << " to skip.]";
            return notice.str();
        }
        notice << "[Line " << offset << " exceeds the 50 KiB page limit. Use offset=" << offset + 1
               << " to skip it if another line exists, or use an approved bash command for a bounded byte excerpt.]";
        return notice.str();
    }
    validate_text(page, read_page_bytes);
    if (index && lines) {
        index->remember(offset, page_start);
        index->remember(offset + lines, page_start + static_cast<off_t>(page.size()));
    }
    if (clipped || reader.available()) {
        std::ostringstream notice;
        notice << "\n\n[Showing lines " << offset << '-' << offset + lines - 1
               << ". Use offset=" << offset + lines << " to continue.]";
        page += notice.str();
    } else if (offset > 1) {
        std::ostringstream notice;
        notice << "\n\n[Showing lines " << offset << '-' << offset + lines - 1 << " at end of file.]";
        page += notice.str();
    }
    return page;
}

} // namespace pi98
