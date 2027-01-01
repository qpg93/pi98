#include "sessions.hpp"
#include "local.hpp"
#include "render.hpp"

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

std::vector<Entry> recent(int dir, std::size_t limit = 20)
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
        if (entries.size() > 2 * limit) {
            std::sort(entries.begin(), entries.end());
            entries.resize(limit);
        }
    }
    closedir(listing);
    std::sort(entries.begin(), entries.end());
    if (entries.size() > limit)
        entries.resize(limit);
    return entries;
}

// Project completed turns onto user input and final text only. Do not persist
// tool messages, expanded local instructions, request metadata or grants.
array completed_turns(const Conversation& chat)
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
    return turns;
}

void validate_title(const std::string& title)
{
    validate_text(title, 120);
    if (title.find_first_not_of(' ') == std::string::npos)
        throw std::runtime_error("Expected a nonempty session name (up to 120 UTF-8 bytes)");
    for (std::size_t i = 0; i < title.size(); ++i)
        if (static_cast<unsigned char>(title[i]) < 32 || title[i] == 127)
            throw std::runtime_error("Control characters are not allowed in session names");
}

value snapshot(const Conversation& chat, const std::string& scope, const std::string& title)
{
    object result;
    if (!title.empty()) {
        validate_title(title);
        result["title"] = value(title);
    }
    result["version"] = value(1.0);
    result["scope"] = value(scope);
    if (chat.summarized) {
        result["summary"] = chat.history[1].get("content");
        // The original answer may no longer be in the retained turns.
        if (!chat.checklist.empty())
            result["checklist"] = value(chat.checklist);
    }
    result["turns"] = value(completed_turns(chat));
    return value(result);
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

std::string title_of(const value& saved)
{
    if (saved.get("title").is<picojson::null>())
        return "";
    const std::string& title = text(saved.get("title"));
    validate_title(title);
    return title;
}

value load_saved(int dir, const std::string& id)
{
    if (!valid_id(id) || dir < 0)
        throw std::runtime_error("Unknown session; use /resume to list sessions");
    Fd file(openat(dir, (id + ".json").c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    struct stat info;
    if (file.get() < 0 || fstat(file.get(), &info) != 0 || !safe_file(info))
        throw std::runtime_error("Missing or unsafe session file");
    return parse_json(read_text(file.get(), snapshot_limit, true), "session");
}

Conversation restore(const value& saved, const std::string& scope)
{
    if (!saved.is<object>() || !saved.get("version").is<double>() || saved.get("version").get<double>() != 1 ||
        text(saved.get("scope")) != scope || !saved.get("turns").is<array>())
        throw std::runtime_error("Invalid or incompatible session");
    Conversation chat;
    if (!saved.get("summary").is<picojson::null>()) {
        chat.set_summary(text(saved.get("summary")));
        const value& items = saved.get("checklist");
        if (!items.is<picojson::null>()) {
            validate_text(text(items), 8192);
            chat.note_answer(text(items));
        }
    }
    const array& turns = saved.get("turns").get<array>();
    if (turns.size() > 32 || (!chat.summarized && turns.empty()))
        throw std::runtime_error("Invalid session length");
    for (array::const_iterator it = turns.begin(); it != turns.end(); ++it) {
        if (!it->is<object>())
            throw std::runtime_error("Invalid session turn");
        chat.prompts.push_back(text(it->get("user")));
        chat.history.push_back(message("user", chat.prompts.back()));
        const std::string& answer = text(it->get("assistant"));
        chat.history.push_back(message("assistant", answer));
        chat.note_answer(answer);
    }
    return chat;
}

// Indented Markdown code blocks keep conversation text literal, including
// HTML, links, fences and apparent slash commands supplied by a provider.
void section(std::string& output, const char* heading, const std::string& body)
{
    output += std::string("## ") + heading + "\n\n    ";
    for (std::size_t i = 0; i < body.size(); ++i) {
        if (body[i] == '\n')
            output += "\n    ";
        else if ((static_cast<unsigned char>(body[i]) < 32 && body[i] != '\t') || body[i] == 127)
            output += preview_line(body.substr(i, 1));
        else
            output += body[i];
        if (output.size() > 1024UL * 1024UL)
            throw std::runtime_error("Markdown export exceeds 1 MiB");
    }
    output += "\n\n";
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

void Sessions::persist(const Model& model, const Conversation& chat, const std::string& title, Conversation* branch)
{
    if (!enabled_)
        throw std::runtime_error("Session storage is disabled");
    if (chat.history.empty())
        throw std::runtime_error("No completed conversation to save");
    const std::string scope = session_scope(model);
    const value projected = snapshot(chat, scope, title);
    const std::string data = projected.serialize();
    validate_text(data, snapshot_limit);
    Conversation next_chat;
    if (branch)
        next_chat = restore(projected, scope);
    Fd dir(directory(scope, true));
    const bool fresh = branch || id_.empty();
    const std::string next = fresh ? new_id() : id_;
    publish(dir.get(), next, data, fresh);
    id_ = next;
    title_ = title;
    if (branch)
        branch->swap(next_chat);
}

void Sessions::rename(const Model& model, const Conversation& chat, const std::string& name)
{
    validate_title(name);
    persist(model, chat, name, 0);
    std::cout << "Named " << id_ << ": ";
    Renderer::plain(title_, std::cout);
    std::cout << '\n';
}

void Sessions::branch(const Model& model, Conversation& chat, const std::string& name)
{
    persist(model, chat, name.empty() ? title_ : name, &chat);
    std::cout << "Forked " << id_ << ". Only completed session text was copied. Permissions reset.\n";
}

void Sessions::save(const Model& model, const Conversation& chat)
{
    if (!enabled_ || chat.history.empty())
        return;
    try {
        persist(model, chat, title_, 0);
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

void Sessions::search(const Model& model, const std::string& query) const
{
    validate_text(query, 256);
    const std::string scope = session_scope(model);
    Fd dir(directory(scope, false));
    const std::vector<Entry> entries = recent(dir.get(), 100);
    std::size_t shown = 0, skipped = 0;
    for (std::size_t i = 0; i < entries.size() && shown < 20; ++i) {
        try {
            const std::string& id = entries[i].id;
            const value saved = load_saved(dir.get(), id);
            const Conversation chat = restore(saved, scope);
            const std::string title = title_of(saved);
            bool found = id.find(query) != std::string::npos || title.find(query) != std::string::npos;
            for (std::size_t j = 0; !found && j < chat.prompts.size(); ++j)
                found = chat.prompts[j].find(query) != std::string::npos;
            if (!found)
                continue;
            std::cout << (id == id_ ? "* " : "  ") << id << " | " << chat.turns() << " turns | ";
            Renderer::plain(title.empty() ? "(untitled)" : title, std::cout);
            std::cout << '\n';
            ++shown;
        } catch (const std::runtime_error&) {
            ++skipped;
        }
    }
    if (!shown)
        std::cout << "No matching sessions.\n";
    else
        std::cout << "Use /resume <id> to load a session.\n";
    if (skipped)
        std::cout << "Skipped " << skipped << " unreadable or incompatible snapshots.\n";
}

std::string Sessions::markdown(const Conversation& chat) const
{
    if (!enabled_)
        throw std::runtime_error("Session storage is disabled");
    if (chat.history.empty())
        throw std::runtime_error("No completed conversation to export");
    std::string result = "# Pi98 conversation\n\n";
    if (!title_.empty())
        section(result, "Title", title_);
    if (chat.summarized)
        section(result, "Summary", text(chat.history[1].get("content")));
    const array turns = completed_turns(chat);
    for (std::size_t i = 0; i < turns.size(); ++i) {
        section(result, "User", text(turns[i].get("user")));
        section(result, "Assistant", text(turns[i].get("assistant")));
    }
    return result;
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
    const value saved = load_saved(dir.get(), id);
    Conversation restored = restore(saved, scope);
    const std::string title = title_of(saved);
    chat.swap(restored);
    id_.clear(); // First save after resume must not replace the source snapshot.
    title_ = title;
    std::cout << "Resumed " << id << " (" << chat.turns() << " turns). Tool details and permissions were not restored.\n";
}

} // namespace pi98
