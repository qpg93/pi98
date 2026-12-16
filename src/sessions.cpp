#include "sessions.hpp"
#include "local.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <ctime>
#include <dirent.h>
#include <iostream>
#include <sys/stat.h>
#include <unistd.h>

namespace pi98 {
namespace {

using picojson::array;
using picojson::object;
using picojson::value;

const std::size_t snapshot_limit = 6UL * 1024UL * 1024UL;

int private_directory(int parent, const std::string& name, bool create)
{
    if (create && mkdirat(parent, name.c_str(), 0700) != 0 && errno != EEXIST)
        throw std::runtime_error("Cannot create session directory");
    Fd fd(openat(parent, name.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    if (fd.get() < 0 && !create && errno == ENOENT)
        return -1;
    struct stat info;
    if (fd.get() < 0 || fstat(fd.get(), &info) || info.st_uid != geteuid() || (info.st_mode & 0777) != 0700)
        throw std::runtime_error("Expected a private session directory owned by this user (0700)");
    return fd.release();
}

std::string new_id()
{
    char date[32];
    const time_t now = time(0);
    struct tm utc;
    if (!gmtime_r(&now, &utc) || !strftime(date, sizeof(date), "%Y%m%dT%H%M%SZ-", &utc))
        throw std::runtime_error("Cannot generate session timestamp");
    Fd random(open("/dev/urandom", O_RDONLY | O_CLOEXEC));
    unsigned char bytes[6];
    if (read(random.get(), bytes, sizeof(bytes)) != static_cast<ssize_t>(sizeof(bytes)))
        throw std::runtime_error("Cannot generate session ID");
    const char hex[] = "0123456789abcdef";
    std::string id(date);
    for (std::size_t i = 0; i < sizeof(bytes); ++i) {
        id += hex[bytes[i] >> 4];
        id += hex[bytes[i] & 15];
    }
    return id;
}

bool valid_id(const std::string& id)
{
    return id.size() == 29 && id[8] == 'T' && id[15] == 'Z' && id[16] == '-' &&
           id.substr(0, 8).find_first_not_of("0123456789") == std::string::npos &&
           id.substr(9, 6).find_first_not_of("0123456789") == std::string::npos &&
           id.find_first_not_of("0123456789abcdef", 17) == std::string::npos;
}

bool safe_file(const struct stat& info)
{
    return S_ISREG(info.st_mode) && info.st_uid == geteuid() && info.st_nlink == 1 &&
           (info.st_mode & 0777) == 0600 && info.st_size <= static_cast<off_t>(snapshot_limit);
}

struct Entry {
    std::string id;
    struct timespec modified;
    bool operator<(const Entry& other) const
    {
        if (modified.tv_sec != other.modified.tv_sec)
            return modified.tv_sec > other.modified.tv_sec;
        if (modified.tv_nsec != other.modified.tv_nsec)
            return modified.tv_nsec > other.modified.tv_nsec;
        return id > other.id;
    }
};

std::vector<Entry> recent(int dir)
{
    std::vector<Entry> entries;
    if (dir < 0)
        return entries;
    Fd copy(dup(dir));
    DIR* listing = fdopendir(copy.get());
    if (!listing)
        throw std::runtime_error("Cannot list sessions");
    copy.release();
    for (struct dirent* item = readdir(listing); item; item = readdir(listing)) {
        const std::string file(item->d_name);
        if (file.size() != 34 || file.substr(29) != ".json" || !valid_id(file.substr(0, 29)))
            continue;
        struct stat info;
        if (fstatat(dir, file.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0 || !safe_file(info))
            continue;
        Entry entry;
        entry.id = file.substr(0, 29);
        entry.modified = info.st_mtim;
        entries.push_back(entry);
        if (entries.size() > 40) {
            std::sort(entries.begin(), entries.end());
            entries.resize(20);
        }
    }
    closedir(listing);
    std::sort(entries.begin(), entries.end());
    if (entries.size() > 20)
        entries.resize(20);
    return entries;
}

// Project completed turns onto user input and final text only. Do not persist
// tool messages, expanded local instructions, request metadata or grants.
std::string snapshot(const Conversation& chat, const std::string& scope)
{
    array turns;
    for (std::size_t i = chat.summarized ? 2 : 0; i < chat.history.size(); ++i) {
        if (i + 1 != chat.history.size() && chat.history[i + 1].get("role").get<std::string>() != "user")
            continue;
        if (turns.size() >= chat.prompts.size() || chat.history[i].get("role").get<std::string>() != "assistant")
            throw std::runtime_error("Incomplete session turn");
        object turn;
        turn["user"] = value(chat.prompts[turns.size()]);
        turn["assistant"] = chat.history[i].get("content");
        turns.push_back(value(turn));
    }
    if (turns.size() != chat.prompts.size())
        throw std::runtime_error("Session turn count mismatch");
    object result;
    result["version"] = value(1.0);
    result["scope"] = value(scope);
    if (chat.summarized)
        result["summary"] = chat.history[1].get("content");
    result["turns"] = value(turns);
    const std::string data = value(result).serialize();
    validate_text(data, snapshot_limit);
    return data;
}

void publish(int dir, const std::string& id, const std::string& data, bool fresh)
{
    const std::string name = id + ".json";
    const std::string tmp = "." + new_id();
    Fd file(openat(dir, tmp.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (file.get() < 0)
        throw std::runtime_error("Cannot stage session data");
    try {
        for (std::size_t offset = 0; offset < data.size();) {
            const ssize_t n = write(file.get(), data.data() + offset, data.size() - offset);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                throw std::runtime_error("Cannot write session data");
            offset += static_cast<std::size_t>(n);
        }
        if (fsync(file.get()) != 0 || close(file.release()) != 0)
            throw std::runtime_error("Cannot sync session data");
        if (fresh) {
            if (linkat(dir, tmp.c_str(), dir, name.c_str(), 0) != 0)
                throw std::runtime_error("Cannot create session snapshot");
            unlinkat(dir, tmp.c_str(), 0);
        } else {
            struct stat info;
            if (fstatat(dir, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) || !safe_file(info) ||
                renameat(dir, tmp.c_str(), dir, name.c_str()))
                throw std::runtime_error("Cannot safely replace session snapshot");
        }
    } catch (...) {
        unlinkat(dir, tmp.c_str(), 0);
        throw;
    }
}

const std::string& text(const value& item)
{
    if (!item.is<std::string>() || item.get<std::string>().empty())
        throw std::runtime_error("Invalid session text");
    validate_text(item.get<std::string>(), snapshot_limit);
    return item.get<std::string>();
}

Conversation restore(const value& saved, const std::string& scope)
{
    if (!saved.is<object>() || !saved.get("version").is<double>() || saved.get("version").get<double>() != 1 ||
        text(saved.get("scope")) != scope || !saved.get("turns").is<array>())
        throw std::runtime_error("Invalid or incompatible session");
    Conversation chat;
    if (!saved.get("summary").is<picojson::null>())
        chat.set_summary(text(saved.get("summary")));
    const array& turns = saved.get("turns").get<array>();
    if (turns.size() > 32 || (!chat.summarized && turns.empty()))
        throw std::runtime_error("Invalid session length");
    for (array::const_iterator it = turns.begin(); it != turns.end(); ++it) {
        if (!it->is<object>())
            throw std::runtime_error("Invalid session turn");
        chat.prompts.push_back(text(it->get("user")));
        chat.history.push_back(message("user", chat.prompts.back()));
        chat.history.push_back(message("assistant", text(it->get("assistant"))));
    }
    return chat;
}

} // namespace

int Sessions::directory(const std::string& scope, bool create) const
{
    if (!enabled_)
        throw std::runtime_error("Session storage is disabled");
    Fd agent(open_local(agent_, O_RDONLY | O_DIRECTORY));
    if (agent.get() < 0)
        throw std::runtime_error("Cannot open agent directory without symlinks");
    Fd store(private_directory(agent.get(), ".pi98-sessions", create));
    return store.get() < 0 ? -1 : private_directory(store.get(), scope, create);
}

void Sessions::save(const Model& model, const Conversation& chat)
{
    if (!enabled_ || chat.history.empty())
        return;
    try {
        const std::string scope = session_scope(model);
        Fd dir(directory(scope, true));
        const std::string next = id_.empty() ? new_id() : id_;
        publish(dir.get(), next, snapshot(chat, scope), id_.empty());
        id_ = next;
    } catch (const std::runtime_error& error) {
        std::cerr << "pi98: session not saved: " << error.what() << '\n';
    }
}

void Sessions::list(const Model& model) const
{
    Fd dir(directory(session_scope(model), false));
    const std::vector<Entry> entries = recent(dir.get());
    if (entries.empty()) {
        std::cout << "No compatible sessions in this workspace.\n";
        return;
    }
    std::cout << "Recent sessions (newest first; use /resume <id>):\n";
    for (std::size_t i = 0; i < entries.size(); ++i)
        std::cout << (entries[i].id == id_ ? "* " : "  ") << entries[i].id << '\n';
}

void Sessions::resume(const Model& model, const std::string& requested, Conversation& chat)
{
    const std::string scope = session_scope(model);
    Fd dir(directory(scope, false));
    std::string id = requested;
    if (id.empty()) {
        const std::vector<Entry> entries = recent(dir.get());
        if (entries.empty())
            throw std::runtime_error("No compatible sessions in this workspace");
        id = entries.front().id;
    }
    if (!valid_id(id) || dir.get() < 0)
        throw std::runtime_error("Unknown session; use /resume to list sessions");
    Fd file(openat(dir.get(), (id + ".json").c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    struct stat info;
    if (file.get() < 0 || fstat(file.get(), &info) != 0 || !safe_file(info))
        throw std::runtime_error("Missing or unsafe session file");
    chat = restore(parse_json(read_text(file.get(), snapshot_limit, true), "session"), scope);
    detach();
    std::cout << "Resumed " << id << " (" << chat.turns() << " turns). Tool details and permissions were not restored.\n";
}

} // namespace pi98
