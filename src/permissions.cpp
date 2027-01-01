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
              << "\nNon-hidden workspace reads and searches: " << (access.allow_reads ? "auto" : "ask")
              << "\nChanges, /undo, /restore, /export, Bash and /build start: " << (access.read_only ? "blocked" : "ask every time")
              << "\nHidden reads and skill resources: ask or blocked\nTrusted native lookups: ";
    if (access.trusted.empty())
        std::cout << "none";
    for (std::set<std::string>::const_iterator i = access.trusted.begin(); i != access.trusted.end(); ++i)
        std::cout << (i == access.trusted.begin() ? "" : ", ") << *i;
    std::cout << "\nGrants last only for this conversation. /permissions reset revokes them.\n";
}

} // namespace

void ToolAccess::revoke()
{
    allow_reads = false;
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
        if (!access->allow_reads && approve("Allow non-hidden workspace reads, listings and searches to be sent to the model\n"
            "for this conversation without further review? Files may contain secrets.", 0))
            access->allow_reads = true;
    } else if (option.compare(0, 6, "trust ") == 0) {
        const std::string name = option.substr(6);
        if (access->read_only)
            throw std::runtime_error("Command lookups are blocked in read-only mode");
        if (!supported(name))
            throw std::runtime_error("Only exact native lookups are supported: pwd, date -u, uname -s");
        if (!access->trusted.count(name) && approve("Send the result of '" + name + "' to the model on request\n"
            "for this conversation? Only this exact native lookup is allowed. No shell will run.", 0))
            access->trusted.insert(name);
    } else if (!option.empty()) {
        throw std::runtime_error("Usage: /permissions [normal|read-only|reset|allow-reads|trust <lookup>]");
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
