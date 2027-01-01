#include "tools.hpp"
#include "local.hpp"

#include <iostream>
#include <limits.h>
#include <stdexcept>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

namespace pi98 {
namespace {

bool supported(const std::string& name)
{
    return name == "pwd" || name == "date -u" || name == "uname -s";
}

void report(const ToolAccess& access)
{
    std::cout << "Permission mode: " << (access.read_only ? "read-only" : "normal")
              << (access.locked ? " (locked by --read-only)" : "")
              << "\nNon-hidden workspace reads and searches: " << access.grants.status();
    if (access.grants.task)
        std::cout << "\n  All eligible reads until this task ends";
    for (std::set<std::string>::const_iterator it = access.grants.paths.begin(); it != access.grants.paths.end(); ++it)
        std::cout << "\n  " << ((*it)[it->size() - 1] == '/' ? "Subtree: " : "File: ") << preview_line(*it);
    std::cout << "\nChanges, /undo, /restore, /export, Bash and /build start: " << (access.read_only ? "blocked" : "ask every time")
              << "\nHidden reads and skill resources: ask or blocked\nTrusted native lookups: ";
    if (access.trusted.empty())
        std::cout << "none";
    for (std::set<std::string>::const_iterator i = access.trusted.begin(); i != access.trusted.end(); ++i)
        std::cout << (i == access.trusted.begin() ? "" : ", ") << *i;
    std::cout << "\nGrants last only for this conversation. /permissions reset revokes them.\n";
}

} // namespace

bool read_target_file(const std::string& path)
{
    const std::size_t slash = path.rfind('/');
    Fd parent(open_local(slash == std::string::npos ? "." : path.substr(0, slash), O_RDONLY | O_DIRECTORY));
    struct stat info;
    if (parent.get() < 0 || fstatat(parent.get(), path.substr(slash + 1).c_str(), &info, AT_SYMLINK_NOFOLLOW) ||
        !(S_ISDIR(info.st_mode) || (S_ISREG(info.st_mode) && info.st_nlink == 1)))
        throw std::runtime_error("Expected an existing workspace file or directory without links");
    return S_ISREG(info.st_mode);
}

const char* ReadGrants::status() const
{
    return all ? "auto" : task ? "task" : paths.empty() ? "ask" : "scoped";
}

bool ReadGrants::covers(const std::string& path, bool file) const
{
    if (all || task)
        return true;
    if (paths.empty())
        return false;
    if (paths.count(file ? path : path + '/'))
        return true;
    // Match whole components: src/ never covers src-old/ or a parent search.
    for (std::size_t at = path.find('/'); at != std::string::npos; at = path.find('/', at + 1))
        if (paths.count(path.substr(0, at + 1)))
            return true;
    return false;
}

bool ReadGrants::confirm(const std::string& preview, const std::vector<std::string>& targets, bool files)
{
    if (targets.empty() || !isatty(STDIN_FILENO) || !isatty(STDERR_FILENO))
        return false;
    bool automatic = true;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const std::string& path = targets[i];
        if (path != "." && (path.empty() || path[0] == '.' || path.find("/.") != std::string::npos))
            return false;
        if (!covers(path, files))
            automatic = false;
    }
    if (automatic) {
        std::cerr << "[auto-read] " << preview << '\n';
        return true;
    }
    std::string options;
    const std::string& first = targets.front();
    const bool single = targets.size() == 1 && first != "." && paths.size() < 64;
    std::string directory;
    if (single && files) {
        options += "\n[f] All reads of file " + preview_line(first) + " for this conversation.";
        if (first.find('/') != std::string::npos)
            directory = first.substr(0, first.rfind('/') + 1);
    } else if (single) {
        directory = first + '/';
    }
    if (!directory.empty())
        options += "\n[d] Non-hidden reads and searches under " + preview_line(directory) + " for this conversation.";
    const std::string choice = approval_answer(preview + options +
        "\n[t] All eligible non-hidden workspace reads and searches for this task only."
        "\n[a] All eligible non-hidden workspace reads and searches for this conversation.");
    if (choice == "f" && single && files)
        paths.insert(first);
    else if (choice == "d" && !directory.empty())
        paths.insert(directory);
    else if (choice == "t")
        task = true;
    else if (choice == "a")
        all = true;
    else
        return choice == "y" || choice == "yes";
    return true;
}

void ToolAccess::revoke()
{
    grants = ReadGrants();
    trusted.clear();
    build.stop();
}

void permission_command(ToolAccess* access, const std::string& line)
{
    if (!access) {
        std::cout << "Workspace tools: off. Restart with --tools or --read-only to enable them.\n";
        return;
    }
    const std::string option = line.size() > 13 ? line.substr(13) : "";
    if (option == "normal" || option == "read-only") {
        if (access->locked && option == "normal")
            throw std::runtime_error("Cannot relax --read-only during this run");
        access->revoke();
        access->read_only = option == "read-only";
    } else if (option == "reset") {
        access->revoke();
    } else if (option == "allow-reads") {
        if (!access->grants.all && approve("Allow non-hidden workspace reads, listings and searches to be sent to the model\n"
            "for this conversation without further review? Files may contain secrets."))
            access->grants.all = true;
    } else if (option.compare(0, 11, "allow-read ") == 0) {
        std::string path = option.substr(11);
        const bool directory = !path.empty() && path[path.size() - 1] == '/';
        if (directory)
            path.erase(path.size() - 1);
        path = relative_path(path);
        if (path[0] == '.' || path.find("/.") != std::string::npos)
            throw std::runtime_error("Hidden paths cannot receive read grants");
        const bool file = read_target_file(path);
        if (directory && file)
            throw std::runtime_error("Expected a directory after a trailing slash");
        if (!access->grants.covers(path, file)) {
            if (access->grants.paths.size() >= 64)
                throw std::runtime_error("Read grant limit reached; use /permissions reset");
            const std::string scope = file ? path : path + '/';
            if (approve(std::string(file ? "Allow all reads of file " : "Allow non-hidden reads and searches under ") +
                preview_line(scope) + " for this conversation?\nThe model may receive sensitive data without further review."))
                access->grants.paths.insert(scope);
        }
    } else if (option.compare(0, 6, "trust ") == 0) {
        const std::string name = option.substr(6);
        if (access->read_only)
            throw std::runtime_error("Command lookups are blocked in read-only mode");
        if (!supported(name))
            throw std::runtime_error("Only exact native lookups are supported: pwd, date -u, uname -s");
        if (!access->trusted.count(name) && approve("Send the result of '" + name + "' to the model on request\n"
            "for this conversation? Only this exact native lookup is allowed. No shell will run."))
            access->trusted.insert(name);
    } else if (!option.empty()) {
        throw std::runtime_error("Usage: /permissions [normal|read-only|reset|allow-read PATH|allow-reads|trust <lookup>]");
    }
    report(*access);
}

// Never parse, normalize or execute a command string in this path. The caller
// must still ask for approval before launching any shell, even for a near match.
std::string native_lookup(const std::string& name, ToolActivity& activity)
{
    if (activity.access.read_only || !supported(name) || !activity.access.trusted.count(name))
        throw std::runtime_error("Native lookup is not authorized");
    std::cerr << "[trusted lookup] " << name << " (native, no shell; sending result to model)\n";
    activity.subject = name;
    activity.summary = "native lookup";
    char buffer[PATH_MAX];
    if (name == "pwd" && getcwd(buffer, sizeof(buffer)))
        return preview_line(buffer);
    if (name == "uname -s") {
        struct utsname info;
        if (uname(&info) == 0)
            return preview_line(info.sysname);
    }
    if (name == "date -u") {
        const time_t now = time(0);
        struct tm utc;
        if (now != static_cast<time_t>(-1) && gmtime_r(&now, &utc) &&
            strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc))
            return buffer;
    }
    throw std::runtime_error("Native lookup failed");
}

} // namespace pi98
