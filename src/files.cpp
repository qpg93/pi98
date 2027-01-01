#include "tools.hpp"
#include "local.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <iostream>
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

const std::size_t file_limit = 1024UL * 1024UL;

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
        return read_text(fd.get(), file_limit, true);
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
    void save(const std::string& text, mode_t mode, struct stat& saved)
    {
        for (std::size_t offset = 0; offset < text.size();) {
            const ssize_t n = write(fd_.get(), text.data() + offset, text.size() - offset);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                throw std::runtime_error("Could not stage the new file contents");
            offset += static_cast<std::size_t>(n);
        }
        if (fchmod(fd_.get(), mode) != 0 || fsync(fd_.get()) != 0 || fstat(fd_.get(), &saved) != 0 ||
            close(fd_.release()) != 0)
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

struct Replacement {
    std::size_t start, length, index;
    std::string text;
    bool operator<(const Replacement& other) const
    {
        return start < other.start || (start == other.start && index < other.index);
    }
};

std::string apply_edits(const std::string& source, const picojson::object& args)
{
    const picojson::object::const_iterator field = args.find("edits");
    const picojson::array* edits = 0;
    if (field != args.end()) {
        if (args.size() != 2 || !field->second.is<picojson::array>())
            throw std::runtime_error("Supply path and edits or path, oldText and newText, not both");
        edits = &field->second.get<picojson::array>();
        if (edits->empty() || edits->size() > 64)
            throw std::runtime_error("Expected 1 to 64 edits");
    } else if (args.size() != 3) {
        throw std::runtime_error("Expected path, oldText and newText");
    }
    std::vector<Replacement> patches;
    const std::size_t count = edits ? edits->size() : 1;
    for (std::size_t i = 0; i < count; ++i) {
        try {
            if (edits && (!(*edits)[i].is<picojson::object>() || (*edits)[i].get<picojson::object>().size() != 2))
                throw std::runtime_error("Each edit needs only oldText and newText");
            const picojson::object& pair = edits ? (*edits)[i].get<picojson::object>() : args;
            const std::string match = argument(pair, "oldText");
            if (match.empty())
                throw std::runtime_error("oldText must be nonempty");
            Replacement patch;
            patch.index = i + 1;
            patch.start = source.find(match);
            if (patch.start == std::string::npos)
                throw std::runtime_error("oldText not found; it must match exactly once. Read the current range and check whitespace.");
            if (source.find(match, patch.start + 1) != std::string::npos)
                throw std::runtime_error("oldText has multiple matches; it must match exactly once. Include more surrounding text.");
            patch.length = match.size();
            patch.text = argument(pair, "newText");
            patches.push_back(patch);
        } catch (const std::runtime_error& error) {
            // Do not disclose source lines or excerpts without read approval.
            std::ostringstream out;
            out << "Edit " << i + 1 << '/' << count << " failed: " << error.what();
            throw std::runtime_error(out.str());
        }
    }
    std::sort(patches.begin(), patches.end());
    std::string result;
    std::size_t at = 0;
    for (std::size_t i = 0; i < patches.size(); ++i) {
        const Replacement& p = patches[i];
        if (p.start < at) {
            std::ostringstream out;
            out << "Edits " << patches[i - 1].index << " and " << p.index
                << " overlap in the original file. Combine them into one replacement.";
            throw std::runtime_error(out.str());
        }
        result.append(source, at, p.start - at);
        result += p.text;
        at = p.start + p.length;
    }
    result.append(source, at, std::string::npos);
    return result;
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

void recheck(const Target& target, const struct stat& original, bool existed, const std::string& old_text)
{
    const Target live(target.path());
    struct stat current, parent, now;
    if (fstat(target.dir(), &parent) != 0 || fstat(live.dir(), &now) != 0 ||
        parent.st_dev != now.st_dev || parent.st_ino != now.st_ino ||
        target.metadata(current) != existed || (existed && (!same_file(current, original) || target.read_file() != old_text)))
        throw std::runtime_error("File changed after preview; request a new edit");
}

void record(ToolAccess& access, const std::string& action, const std::string& path)
{
    access.project.status.clear();
    access.changes.push_back(action + " " + preview_line(path));
    if (access.changes.size() > 64)
        access.changes.pop_front();
}

struct stat save_change(const Target& target, const struct stat& original, bool existed,
                 const std::string& old_text, const std::string& new_text, ToolAccess* access)
{
    recheck(target, original, existed, old_text);
    StagedFile staged(target.dir());
    struct stat saved;
    staged.save(new_text, existed ? original.st_mode & 0777 : 0600, saved);
    recheck(target, original, existed, old_text);
    const int result = existed ? renameat(target.dir(), staged.path(), target.dir(), target.name().c_str()) :
                                linkat(target.dir(), staged.path(), target.dir(), target.name().c_str(), 0);
    if (result != 0)
        throw std::runtime_error("Could not publish the approved file");
    if (access) {
        access->journal.push_back(Undo());
        Undo& change = access->journal.back();
        change.path = target.path();
        change.group = access->group;
        change.existed = existed;
        if (existed)
            change.original = original;
        change.before = old_text;
        change.after = new_text;
        change.saved = saved;
        access->journal_bytes += change.bytes();
        while (access->journal.size() > 64 || access->journal_bytes > 8UL * 1024 * 1024) {
            access->journal_bytes -= access->journal.front().bytes();
            access->journal.pop_front();
            if (access->checkpoint && !--access->checkpoint)
                std::cerr << "Checkpoint expired: undo history limit reached.\n";
        }
        record(*access, existed ? "updated" : "created", target.path());
    }
    return saved;
}

// Exports can be longer than a model edit. Show every byte of the addition
// (or inverse deletion) in bounded pages before staging anything.
bool review_whole(const std::string& path, const std::string& text, bool removing)
{
    std::size_t start = 0;
    do {
        std::size_t count = std::min<std::size_t>(text.size() - start, 16384);
        std::string page;
        for (;;) {
            page = preview_text(text.substr(start, count));
            if (page.size() <= 16384)
                break;
            count /= 2;
        }
        std::ostringstream notice;
        notice << (removing ? "Undo creation: delete " : "Export private chat to new file ") << preview_line(path)
               << " (" << text.size() << " bytes). Nothing is sent to the model.\n"
               << (removing ? "--- removed bytes" : "+++ added bytes") << " at offset " << start << " ---\n"
               << page << "\n--- end preview ---\n";
        start += count;
        if (start < text.size())
            notice << "More pages follow. All must be approved before any change.";
        else
            notice << (removing ? "Delete this file?" : "Save plaintext Markdown? Future workspace reads could disclose this sensitive file.");
        if (!approve(notice.str()))
            return false;
    } while (start < text.size());
    return true;
}

} // namespace

void export_file(ToolAccess& access, const std::string& path, const std::string& markdown)
{
    if (access.read_only)
        throw std::runtime_error("Export blocked by read-only mode");
    if (path.size() < 4 || path.substr(path.size() - 3) != ".md")
        throw std::runtime_error("Usage: /export <new-file.md>");
    validate_text(markdown, file_limit);
    const Target target(path);
    struct stat original;
    if (target.metadata(original))
        throw std::runtime_error("Export requires a new file; refusing to overwrite");
    if (!review_whole(target.path(), markdown, false)) {
        std::cout << "Export declined.\n";
        return;
    }
    ++access.group;
    save_change(target, original, false, "", markdown, &access);
    std::cout << "Exported " << preview_line(target.path()) << '\n';
}

namespace {

void show_diff(const ToolAccess& access, const std::string& arg)
{
    const std::string filter = arg.empty() ? "" : relative_path(arg);
    bool found = false;
    for (std::size_t i = 0; i < access.journal.size(); ++i) {
        const Undo& entry = access.journal[i];
        if (!filter.empty() && entry.path != filter)
            continue;
        found = true;
        std::cout << "Task " << entry.group << (entry.existed ? " | update " : " | create ") << preview_line(entry.path) << '\n';
        try {
            std::cout << change_preview(entry.before, entry.after, access.color) << '\n';
        } catch (const std::runtime_error&) {
            std::cout << "[Large addition: " << entry.after.size() << " bytes; preview omitted.]\n";
        }
    }
    if (!found)
        std::cout << "No retained changes for this selection.\n";
}

// Check each current path once and verify intervening versions really form
// a continuous chain. An external edit between two Pi98 writes is a barrier.
void preflight(const std::deque<Undo>& journal, std::size_t keep, bool reviewed)
{
    std::map<std::string, const Undo*> later;
    for (std::size_t i = journal.size(); i > keep; --i) {
        const Undo& u = journal[i - 1];
        const Undo*& next = later[u.path];
        if (!next) {
            const Target target(u.path);
            struct stat now;
            if (!target.metadata(now) || !same_file(now, u.saved) || target.read_file() != u.after)
                throw std::runtime_error(std::string(reviewed ? "File changed after preview: " :
                    "Cannot undo: file changed since the last save: ") + preview_line(u.path));
        } else if (!next->existed || !same_file(next->original, u.saved) || next->before != u.after) {
            throw std::runtime_error("Cannot undo across external changes to " + preview_line(u.path));
        }
        next = &u;
    }
}

void reverse_last(ToolAccess& access)
{
    const Undo& u = access.journal.back();
    const Target target(u.path);
    if (u.existed) {
        const struct stat saved = save_change(target, u.saved, true, u.after, u.before, 0);
        // Atomic replacement assigned a new inode. Only rebase a predecessor
        // whose original successor was the exact version we just restored.
        for (std::size_t i = access.journal.size() - 1; i; --i) {
            Undo& prior = access.journal[i - 1];
            if (prior.path == u.path) {
                if (same_file(prior.saved, u.original) && prior.after == u.before)
                    prior.saved = saved;
                break;
            }
        }
    } else {
        recheck(target, u.saved, true, u.after);
        if (unlinkat(target.dir(), target.name().c_str(), 0) != 0)
            throw std::runtime_error("Could not remove the approved file");
    }
    record(access, "undid", u.path);
    access.changes.back() += u.existed ? " (restored previous version)" : " (removed created file)";
    std::cout << "Undid " << preview_line(u.path) << ". Model history was not changed. Review /changes send to notify it.\n";
    access.journal_bytes -= u.bytes();
    access.journal.pop_back();
    if (access.checkpoint > access.journal.size() + 1)
        access.checkpoint = 0;
}

} // namespace

void journal_command(ToolAccess& access, const std::string& command, const std::string& arg)
{
    if (command == "/diff") {
        show_diff(access, arg);
        return;
    }
    if (access.read_only)
        throw std::runtime_error("Workspace changes blocked by read-only mode");
    if (command != "/undo" && !arg.empty())
        throw std::runtime_error("Usage: /checkpoint or /restore");
    if (command == "/checkpoint") {
        access.checkpoint = access.journal.size() + 1;
        std::cout << "Checkpoint set. Only subsequent Pi98 file saves can be restored.\n";
        return;
    }
    std::size_t count = 1;
    if (command == "/restore") {
        if (!access.checkpoint)
            throw std::runtime_error("No active checkpoint");
        count = access.journal.size() + 1 - access.checkpoint;
    } else if (!arg.empty()) {
        std::istringstream number(arg);
        if (arg.find_first_not_of("0123456789") != std::string::npos || !(number >> count) || !count || count > 64)
            throw std::runtime_error("Usage: /undo [1-64]");
    }
    if (!count || count > access.journal.size())
        throw std::runtime_error("No file change to undo at that depth");
    const std::size_t keep = access.journal.size() - count;
    preflight(access.journal, keep, false);
    if (count > 1)
        std::cout << "Review " << count << " changes, newest first. All approvals required. Publication is per file.\n";
    for (std::size_t i = access.journal.size(); i > keep; --i) {
        const Undo& u = access.journal[i - 1];
        const bool ok = u.existed ? approve("Undo update to " + preview_line(u.path) + "\n" +
            change_preview(u.after, u.before, access.color)) : review_whole(u.path, u.after, true);
        if (!ok) {
            std::cout << "Undo declined. No files changed.\n";
            return;
        }
    }
    preflight(access.journal, keep, true);
    while (access.journal.size() > keep)
        reverse_last(access);
}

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
               << " (" << activity.page_bytes / 1024 << " KiB maximum) to the model.";
        const bool hidden = target.path()[0] == '.' || target.path().find("/.") != std::string::npos;
        if (!activity.confirm(notice.str(), hidden ? "" : target.path()))
            return "Denied by user; no file contents were sent.";
        struct stat checked;
        if (fstat(file.get(), &checked) != 0 || !same_read_version(current, checked))
            throw std::runtime_error("File changed before reading; request it again");
        std::ostringstream key;
        key << offset << ':' << limit << ':' << target.path();
        // Consult only after the normal disclosure approval. No file body or
        // permission is cached and the caller clears stamps on compaction.
        LineIndex* index = 0;
        if (activity.cache) {
            std::map<std::string, LineIndex>& indexes = activity.cache->indexes;
            if (indexes.size() < 8 || indexes.count(target.path()))
                index = &indexes[target.path()];
            const std::map<std::string, struct stat>& reads = activity.cache->pages;
            const std::map<std::string, struct stat>::const_iterator i = reads.find(key.str());
            if (i != reads.end() && same_read_version(i->second, checked)) {
                activity.summary = "unchanged page";
                return "[Unchanged page: use the earlier result for this path and range in this task.]";
            }
        }
        const std::string page = read_text_page(file.get(), offset, limit, activity.page_bytes, index);
        struct stat after;
        if (fstat(file.get(), &after) || !same_read_version(checked, after)) {
            if (index)
                index->offsets.clear();
            throw std::runtime_error("File changed during read; request it again");
        }
        if (activity.cache && activity.cache->pages.size() < 64 && activity.page_bytes == read_page_bytes)
            activity.cache->pages[key.str()] = checked;
        return page;
    }
    if (name == "edit" && !exists)
        throw std::runtime_error("Cannot edit a missing file");
    const std::string old_text = exists ? target.read_file() : "";
    const std::string new_text = name == "write" ? argument(args, "content") : apply_edits(old_text, args);
    validate_text(new_text, file_limit);
    if (exists && old_text == new_text) {
        activity.summary = "No change needed.";
        return activity.summary;
    }
    if (!activity.confirm((exists ? "Update " : "Create ") + shown_path + "\n" + change_preview(old_text, new_text, activity.access.color)))
        return "Denied by user; no file was written.";
    save_change(target, original, exists, old_text, new_text, &activity.access);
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
