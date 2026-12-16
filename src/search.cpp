#include "tools.hpp"
#include "local.hpp"

#include <algorithm>
#include <cerrno>
#include <dirent.h>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

namespace pi98 {
namespace {

const std::size_t max_entries = 10000;
const std::size_t max_file = 1024UL * 1024UL;
const std::size_t max_scan = 16 * max_file;
const std::size_t max_output = 32UL * 1024UL;

std::size_t next_char(const std::string& text, std::size_t at)
{
    ++at;
    while (at < text.size() && (static_cast<unsigned char>(text[at]) & 0xc0) == 0x80)
        ++at;
    return at;
}

// Only '*' and '?' have special meaning. Avoid shell expansion and recursive
// glob backtracking. Both names and patterns have already passed UTF-8 checks.
bool matches(const std::string& pattern, const std::string& name)
{
    std::size_t p = 0, n = 0, star = std::string::npos, retry = 0;
    while (n < name.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            star = ++p;
            retry = n;
        } else if (p < pattern.size() && pattern[p] == '?') {
            ++p;
            n = next_char(name, n);
        } else if (p < pattern.size() && pattern[p] == name[n]) {
            ++p;
            ++n;
        } else if (star != std::string::npos) {
            p = star;
            retry = next_char(name, retry);
            n = retry;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*')
        ++p;
    return p == pattern.size();
}

class Directory {
public:
    explicit Directory(Fd& fd) : dir_(fdopendir(fd.get()))
    {
        if (!dir_)
            throw std::runtime_error("Cannot list directory");
        fd.release();
    }
    ~Directory() { closedir(dir_); }
    DIR* get() const { return dir_; }
private:
    Directory(const Directory&);
    Directory& operator=(const Directory&);
    DIR* dir_;
};

class Search {
public:
    Search(const std::string& tool, const std::string& pattern, std::size_t limit) :
        tool_(tool), pattern_(pattern), limit_(limit), entries_(0), scanned_(0),
        count_(0), skipped_(0), stopped_(false) {}

    void run(const std::string& path)
    {
        Fd root(open_local(path, O_RDONLY | O_DIRECTORY));
        if (root.get() >= 0) {
            walk(root, path, 0);
            return;
        }
        if (tool_ == "grep" && path != ".") {
            const std::size_t slash = path.rfind('/');
            const std::string name = path.substr(slash + 1);
            Fd parent(open_local(slash == std::string::npos ? "." : path.substr(0, slash), O_RDONLY | O_DIRECTORY));
            struct stat info;
            if (parent.get() >= 0 && fstatat(parent.get(), name.c_str(), &info, AT_SYMLINK_NOFOLLOW) == 0 &&
                S_ISREG(info.st_mode) && info.st_nlink == 1) {
                grep_file(parent.get(), name, path, info);
                return;
            }
        }
        throw std::runtime_error("Search path unavailable, linked or not a directory");
    }

    std::string result(ToolActivity& activity) const
    {
        std::ostringstream summary;
        summary << count_ << (tool_ == "ls" ? " entries" : " matches");
        if (skipped_)
            summary << ", " << skipped_ << " skipped (unreadable, non-text or over scan limits)";
        if (stopped_)
            summary << ", truncated: narrow the search";
        activity.summary = summary.str();
        return output_ + "[" + activity.summary + "]";
    }

private:
    void add(const std::string& row)
    {
        if (count_ == limit_ || row.size() + 1 > max_output - output_.size()) {
            stopped_ = true;
            return;
        }
        output_ += row + '\n';
        ++count_;
    }

    void grep_file(int dir, const std::string& name, const std::string& path, const struct stat& info)
    {
        if (info.st_size < 0 || info.st_size > static_cast<off_t>(max_file)) {
            ++skipped_;
            return;
        }
        const std::size_t bytes = static_cast<std::size_t>(info.st_size);
        if (bytes > max_scan - scanned_) {
            stopped_ = true;
            return;
        }
        scanned_ += bytes;
        Fd fd(openat(dir, name.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
        struct stat current;
        if (fd.get() < 0 || fstat(fd.get(), &current) != 0 || current.st_dev != info.st_dev ||
            current.st_ino != info.st_ino || current.st_size != info.st_size) {
            ++skipped_;
            return;
        }
        std::string text;
        try {
            text = read_text(fd.get(), bytes, true);
        } catch (const std::runtime_error&) {
            ++skipped_;
            return;
        }
        std::size_t line = 1;
        for (std::size_t at = 0; !stopped_ && at < text.size();) {
            const std::size_t hit = text.find(pattern_, at);
            if (hit == std::string::npos)
                break;
            line += std::count(text.begin() + at, text.begin() + hit, '\n');
            const std::size_t start = text.rfind('\n', hit) + 1;
            const std::size_t end = text.find('\n', hit);
            const std::size_t length = (end == std::string::npos ? text.size() : end) - start;
            if (length >= max_output - output_.size()) {
                stopped_ = true;
                break;
            }
            std::ostringstream prefix;
            prefix << path << ':' << line << ':';
            add(prefix.str() + text.substr(start, length));
            if (end == std::string::npos)
                break;
            at = end + 1;
            ++line;
        }
    }

    void walk(Fd& fd, const std::string& path, unsigned int depth)
    {
        Directory directory(fd);
        const int dir = dirfd(directory.get());
        std::vector<std::string> names;
        for (;;) {
            errno = 0;
            const struct dirent* entry = readdir(directory.get());
            if (!entry) {
                if (errno)
                    ++skipped_;
                break;
            }
            const std::string name(entry->d_name);
            if (name == "." || name == "..")
                continue;
            if (entries_ == max_entries) {
                ++skipped_;
                break;
            }
            ++entries_;
            if (name[0] != '.')
                names.push_back(name);
        }
        std::sort(names.begin(), names.end());
        for (std::size_t i = 0; i < names.size() && !stopped_; ++i) {
            const std::string& name = names[i];
            const std::string child = path == "." ? name : path + '/' + name;
            try {
                relative_path(child);
            } catch (const std::runtime_error&) {
                ++skipped_;
                continue;
            }
            struct stat info;
            if (fstatat(dir, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0) {
                ++skipped_;
                continue;
            }
            if (S_ISDIR(info.st_mode)) {
                if (tool_ == "ls") {
                    add(child + '/');
                } else if (depth >= 16 || entries_ == max_entries) {
                    ++skipped_;
                } else {
                    Fd sub(openat(dir, name.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
                    if (sub.get() < 0)
                        ++skipped_;
                    else
                        walk(sub, child, depth + 1);
                }
            } else if (S_ISREG(info.st_mode) && info.st_nlink == 1) {
                if (tool_ == "grep")
                    grep_file(dir, name, child, info);
                else if (tool_ == "ls" || matches(pattern_, name))
                    add(child);
            }
        }
    }

    std::string tool_, pattern_, output_;
    std::size_t limit_, entries_, scanned_, count_, skipped_;
    bool stopped_;
};

} // namespace

std::string search_tool(const std::string& name, const picojson::object& args, ToolActivity& activity)
{
    for (picojson::object::const_iterator i = args.begin(); i != args.end(); ++i) {
        if (i->first != "path" && i->first != "limit" && !(name != "ls" && i->first == "pattern"))
            throw std::runtime_error("Unexpected search argument; check the tool schema");
    }
    std::string path = args.count("path") ? argument(args, "path") : ".";
    if (path.size() > 1 && path[path.size() - 1] == '/')
        path.erase(path.size() - 1);
    if (path != ".") {
        path = relative_path(path);
        if (path[0] == '.' || path.find("/.") != std::string::npos)
            throw std::runtime_error("Search excludes hidden paths");
    }
    const std::string pattern = name == "ls" ? "" : argument(args, "pattern");
    validate_text(pattern, 256);
    if ((name != "ls" && pattern.empty()) || pattern.find_first_of("\r\n") != std::string::npos ||
        (name == "find" && pattern.find('/') != std::string::npos))
        throw std::runtime_error("Expected a nonempty single-line pattern; find matches basenames only");
    std::size_t limit = 200;
    const picojson::object::const_iterator field = args.find("limit");
    if (field != args.end()) {
        const double n = field->second.is<double>() ? field->second.get<double>() : 0;
        if (!(n >= 1 && n <= 500 && n == static_cast<unsigned int>(n)))
            throw std::runtime_error("Search limit must be an integer from 1 to 500");
        limit = static_cast<std::size_t>(n);
    }
    activity.subject = path;
    std::ostringstream notice;
    notice << name << " " << preview_line(path);
    if (name != "ls")
        notice << " recursively for " << preview_line(pattern);
    notice << ": send up to " << limit << (name == "grep" ? " matching lines" : " paths")
           << " to the model (non-hidden only).";
    if (!activity.confirm(notice.str(), true))
        return "Denied by user; no search results were sent.";
    Search search(name, pattern, limit);
    search.run(path);
    return search.result(activity);
}

} // namespace pi98
