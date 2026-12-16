#include "tools.hpp"
#include "local.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <sstream>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>

namespace pi98 {

std::string relative_path(std::string path)
{
    std::size_t prefix = 0;
    while (path.compare(prefix, 2, "./") == 0)
        prefix += 2;
    path.erase(0, prefix);
    if (path.empty() || path.size() > 1024 || path[0] == '/')
        throw std::runtime_error("Expected a path relative to the selected directory");
    validate_text(path, 1024);
    for (std::size_t i = 0; i < path.size(); ++i) {
        const unsigned char c = path[i];
        if (c < 32 || c == 127)
            throw std::runtime_error("Invalid character in file path");
    }
    std::size_t start = 0;
    for (;;) {
        const std::size_t slash = path.find('/', start);
        const std::string part = path.substr(start, slash - start);
        if (part.empty() || part == "." || part == ".." || part == ".git" || part == ".pi" || part == ".pi98-sessions" ||
            part == ".env" || part.compare(0, 5, ".env.") == 0)
            throw std::runtime_error("File path contains a blocked component");
        if (slash == std::string::npos)
            return path;
        start = slash + 1;
    }
}

namespace {

class Target {
public:
    explicit Target(const std::string& input) : path_(relative_path(input))
    {
        const std::size_t slash = path_.rfind('/');
        name_ = path_.substr(slash + 1);
        const std::string parent = slash == std::string::npos ? "." : path_.substr(0, slash);
        dir_.reset(open_local(parent, O_RDONLY | O_DIRECTORY));
        if (dir_.get() < 0)
            throw std::runtime_error("Parent directory is unavailable or is a symlink");
    }
    int dir() const { return dir_.get(); }
    const std::string& name() const { return name_; }
    const std::string& path() const { return path_; }
    bool metadata(struct stat& info) const
    {
        if (fstatat(dir(), name_.c_str(), &info, AT_SYMLINK_NOFOLLOW) == 0) {
            if (!S_ISREG(info.st_mode) || info.st_nlink != 1)
                throw std::runtime_error("File must be regular, with no symlinks or hard links");
            return true;
        }
        if (errno != ENOENT)
            throw std::runtime_error("Cannot inspect the file");
        return false;
    }
    int open_file() const
    {
        return openat(dir(), name_.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    }
    std::string read_file() const
    {
        Fd fd(open_file());
        return read_text(fd.get(), text_limit, true);
    }
private:
    Fd dir_;
    std::string path_;
    std::string name_;
};

class StagedFile {
public:
    explicit StagedFile(int dir) : dir_(dir)
    {
        static unsigned int serial = 0;
        for (unsigned int i = 0; i < 128; ++i) {
            std::ostringstream name;
            name << ".pi98-write-" << getpid() << '-' << ++serial;
            path_ = name.str();
            fd_.reset(openat(dir_, path_.c_str(), O_WRONLY | O_NOFOLLOW | O_EXCL | O_CREAT | O_CLOEXEC, 0600));
            if (fd_.get() >= 0)
                return;
            if (errno != EEXIST)
                break;
        }
        throw std::runtime_error("Cannot create a private staging file");
    }
    ~StagedFile() { unlinkat(dir_, path_.c_str(), 0); }
    void save(const std::string& text, mode_t mode)
    {
        for (std::size_t offset = 0; offset < text.size();) {
            const ssize_t n = write(fd_.get(), text.data() + offset, text.size() - offset);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                throw std::runtime_error("Could not stage the new file contents");
            offset += static_cast<std::size_t>(n);
        }
        if (fchmod(fd_.get(), mode) != 0 || fsync(fd_.get()) != 0 || close(fd_.release()) != 0)
            throw std::runtime_error("Could not save the staged file");
    }
    const char* path() const { return path_.c_str(); }
private:
    StagedFile(const StagedFile&);
    StagedFile& operator=(const StagedFile&);
    int dir_;
    std::string path_;
    Fd fd_;
};

void diff_lines(std::string& output, const std::string& text, bool added, bool color)
{
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t end = text.find('\n', at);
        if (color)
            output += added ? "\033[32m" : "\033[31m";
        output += added ? "+ " : "- ";
        output += preview_line(text.substr(at, end - at));
        if (color)
            output += "\033[0m";
        output += '\n';
        if (end == std::string::npos) {
            output += "\\ No newline at end of file\n";
            break;
        }
        at = end + 1;
    }
}

std::string changes(const std::string& old_text, const std::string& new_text, bool color)
{
    std::size_t prefix = 0;
    while (prefix < old_text.size() && prefix < new_text.size() && old_text[prefix] == new_text[prefix])
        ++prefix;
    const std::size_t byte_start = prefix;
    std::size_t suffix = 0;
    while (suffix < old_text.size() - prefix && suffix < new_text.size() - prefix &&
           old_text[old_text.size() - suffix - 1] == new_text[new_text.size() - suffix - 1])
        ++suffix;
    const std::size_t byte_end = suffix;
    // Only suppress whole unchanged lines, including their terminators.
    while (prefix && old_text[prefix - 1] != '\n')
        --prefix;
    while (suffix && ((old_text.size() > suffix && old_text[old_text.size() - suffix - 1] != '\n') ||
                      (new_text.size() > suffix && new_text[new_text.size() - suffix - 1] != '\n')))
        --suffix;
    std::ostringstream header;
    header << "@@ line " << 1 + std::count(old_text.begin(), old_text.begin() + prefix, '\n')
           << " (byte offset " << prefix << ") @@\n";
    std::string diff;
    diff_lines(diff, old_text.substr(prefix, old_text.size() - prefix - suffix), false, color);
    diff_lines(diff, new_text.substr(prefix, new_text.size() - prefix - suffix), true, color);
    if (diff.size() > 16UL * 1024UL) {
        // Preserve small edits within very long lines without hiding changed bytes.
        const std::string before = preview_text(old_text.substr(byte_start, old_text.size() - byte_start - byte_end));
        const std::string after = preview_text(new_text.substr(byte_start, new_text.size() - byte_start - byte_end));
        if (before.size() + after.size() > 16UL * 1024UL)
            throw std::runtime_error("Change is too large to show in an approval preview");
        std::ostringstream exact;
        exact << "Change at byte offset " << byte_start << ":\n--- removed bytes ---\n" << before
              << "\n--- added bytes ---\n" << after << "\n--- end preview ---";
        return exact.str();
    }
    return header.str() + diff + "--- end preview ---";
}

std::size_t range_argument(const picojson::object& args, const char* key, std::size_t fallback)
{
    const picojson::object::const_iterator field = args.find(key);
    if (field == args.end())
        return fallback;
    if (field->second.is<double>()) {
        const double number = field->second.get<double>();
        if (number >= 1 && number <= static_cast<double>(read_range_max) && number == static_cast<std::size_t>(number))
            return static_cast<std::size_t>(number);
    }
    throw std::runtime_error(std::string(key) + " must be a positive integer no greater than 2147483647");
}

void save_change(const Target& target, const struct stat& original, bool existed,
                 const std::string& old_text, const std::string& new_text)
{
    StagedFile staged(target.dir());
    staged.save(new_text, existed ? original.st_mode & 0777 : 0600);
    struct stat current;
    if (target.metadata(current) != existed || (existed &&
        (current.st_dev != original.st_dev || current.st_ino != original.st_ino ||
         current.st_mode != original.st_mode || target.read_file() != old_text)))
        throw std::runtime_error("File changed after preview; request a new edit");
    const int result = existed ? renameat(target.dir(), staged.path(), target.dir(), target.name().c_str()) :
                                linkat(target.dir(), staged.path(), target.dir(), target.name().c_str(), 0);
    if (result != 0)
        throw std::runtime_error("Could not publish the approved file");
}

} // namespace

std::string argument(const picojson::object& args, const char* key)
{
    const picojson::object::const_iterator found = args.find(key);
    if (found == args.end() || !found->second.is<std::string>())
        throw std::runtime_error(std::string("Expected string argument: ") + key);
    return found->second.get<std::string>();
}

std::string workspace_tool(const std::string& name, const picojson::object& args, ToolActivity& activity)
{
    const Target target(argument(args, "path"));
    activity.subject = target.path();
    struct stat original;
    const bool exists = target.metadata(original);
    const std::string shown_path = preview_text(target.path());
    if (name == "read") {
        const std::size_t offset = range_argument(args, "offset", 1);
        const std::size_t requested = range_argument(args, "limit", read_page_lines);
        const std::size_t limit = requested < read_page_lines ? requested : read_page_lines;
        if (!exists)
            throw std::runtime_error("File does not exist");
        const Fd file(target.open_file());
        struct stat current;
        if (file.get() < 0 || fstat(file.get(), &current) != 0 || current.st_ino != original.st_ino ||
            current.st_dev != original.st_dev || !S_ISREG(current.st_mode) || current.st_nlink != 1)
            throw std::runtime_error("File changed before reading; request it again");
        std::ostringstream notice;
        notice << "Read and send up to " << limit << " lines from " << shown_path << " starting at line " << offset
               << " (50 KiB maximum) to the model.";
        const bool hidden = target.path()[0] == '.' || target.path().find("/.") != std::string::npos;
        if (!activity.confirm(notice.str(), !hidden))
            return "Denied by user; no file contents were sent.";
        return read_text_page(file.get(), offset, limit);
    }
    if (name == "edit" && !exists)
        throw std::runtime_error("Cannot edit a missing file");
    const std::string old_text = exists ? target.read_file() : "";
    std::string new_text;
    if (name == "write") {
        new_text = argument(args, "content");
    } else {
        const std::string old_match = argument(args, "oldText");
        const std::string new_match = argument(args, "newText");
        if (old_match.empty())
            throw std::runtime_error("oldText must be nonempty");
        const std::size_t at = old_text.find(old_match);
        if (at == std::string::npos || old_text.find(old_match, at + 1) != std::string::npos)
            throw std::runtime_error("oldText must match exactly once");
        new_text = old_text;
        new_text.replace(at, old_match.size(), new_match);
    }
    validate_text(new_text, text_limit);
    if (exists && old_text == new_text) {
        activity.summary = "No change needed.";
        return activity.summary;
    }
    if (!activity.confirm((exists ? "Update " : "Create ") + shown_path + "\n" + changes(old_text, new_text, activity.access.color)))
        return "Denied by user; no file was written.";
    save_change(target, original, exists, old_text, new_text);
    activity.summary = exists ? "updated" : "created";
    return "File saved: " + target.path();
}

std::string skill_file(const Skill& active, const std::string& input, ToolActivity& activity)
{
    const std::string relative = relative_path(input);
    activity.subject = relative;
    const std::string root = active.path.substr(0, active.path.find_last_of('/') + 1);
    Fd fd(open_local(root + relative, O_RDONLY | O_NONBLOCK));
    struct stat info;
    if (fd.get() < 0 || fstat(fd.get(), &info) != 0 || !S_ISREG(info.st_mode) || info.st_nlink != 1)
        throw std::runtime_error("Expected a regular skill resource without symlinks or hard links");
    if (!activity.confirm("Read and send skill " + active.name + " resource " + preview_text(relative) + " to the model."))
        return "Denied by user; no skill resource was sent.";
    return read_text(fd.get(), text_limit, true);
}

} // namespace pi98
