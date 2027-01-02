#ifndef PI98_TOOLS_HPP
#define PI98_TOOLS_HPP

#include "context.hpp"
#include "skills.hpp"
#include "project.hpp"
#include "live.hpp"
#include <sys/stat.h>

namespace pi98 {

struct Undo {
    Undo() : original(), saved(), group(0), existed(false) {}
    std::size_t bytes() const { return before.size() + after.size(); }
    std::string path, before, after;
    struct stat original, saved;
    std::size_t group;
    bool existed;
};

const char log_omission[] = "\n[Output truncated: middle omitted.]\n";
const std::size_t diagnostic_limit = 32UL * 1024UL;

class Diagnostics {
public:
    Diagnostics() : row_(1), omitted_(false) {}
    void append(const char* bytes, std::size_t size);
    std::size_t row() const { return row_; }
    std::string finish();
private:
    struct Entry {
        Entry(const std::string& line, std::size_t number) : text(line), row(number), count(1) {}
        std::string text;
        std::size_t row, count;
    };
    void capture_line();
    std::string pending_;
    std::vector<Entry> fatal_, errors_, locations_;
    std::size_t row_;
    bool omitted_;
};

struct CommandLog {
    std::size_t id, tail_line; // Original first tail row, zero for a complete log.
    std::string status, text, diagnostics;
};

struct ToolAccess;

class BackgroundBuild {
public:
    BackgroundBuild() : pid_(-1), channel_(-1) {}
    ~BackgroundBuild() { stop(); }
    void stop();
    void command(ToolAccess& access, const std::string& arg);
    void collect(ToolAccess& access, bool cancel = false);
private:
    BackgroundBuild(const BackgroundBuild&);
    BackgroundBuild& operator=(const BackgroundBuild&);
    pid_t pid_;
    int channel_;
};

struct ToolAccess {
    ToolAccess() : read_only(false), locked(false), color(false), live_output(true), cache_reads(true), limit(0),
                   bash_timeout(30), log_id(0), journal_bytes(0), group(0), checkpoint(0) {}
    void revoke();
    bool read_only, locked;
    std::set<std::string> trusted;
    ReadGrants grants;
    bool color, live_output, cache_reads;
    unsigned int limit, bash_timeout;
    Project project;
    std::deque<std::string> details, changes;
    BackgroundBuild build;
    std::deque<CommandLog> logs;
    std::size_t log_id;
    void add_log(const std::string& status, const std::string& text,
                 std::size_t tail_line, const std::string& diagnostics);
    std::deque<Undo> journal;
    std::size_t journal_bytes, group, checkpoint; // Checkpoint is one plus journal depth; zero means unset.
    void clear_local()
    {
        build.stop();
        details.clear(); changes.clear(); logs.clear();
        journal.clear(); journal_bytes = group = checkpoint = 0;
    }
};

struct ToolActivity {
    ToolActivity(ToolAccess& settings, const std::string& tool);
    bool confirm(const std::string& preview, const std::string& read_path = "", bool file = true);
    void report(std::size_t result_bytes) const;
    ToolAccess& access;
    ReadCache* cache;
    std::size_t page_bytes;
    std::string label;
    double started;
    bool denied, failed;
    std::string subject, summary;
};

std::string run_turn(const Model& model, Task& task, ToolAccess* access,
                     const Skills* automatic, Skill* active, bool stream, TextSink& output, UsageStats* stats);
void show_tools(const ToolAccess* access, const Skills* automatic, const Skill& active);
void permission_command(ToolAccess* access, const std::string& line);
std::string native_lookup(const std::string& name, ToolActivity& activity);
std::string relative_path(std::string path);
void journal_command(ToolAccess& access, const std::string& command, const std::string& arg);
void export_file(ToolAccess& access, const std::string& path, const std::string& markdown);
std::string change_preview(const std::string& old_text, const std::string& new_text, bool color);
std::string workspace_tool(const std::string& name, const picojson::object& arguments, ToolActivity& activity);
std::string search_tool(const std::string& name, const picojson::object& arguments, ToolActivity& activity);
std::string skill_file(const Skill& active, const std::string& path, ToolActivity& activity);
std::string log_command(ToolAccess& access, const std::string& command, const std::string& arg, bool paused);
std::string shell_tool(const std::string& command, unsigned int timeout, ToolActivity& activity);
std::string argument(const picojson::object& args, const char* key);

}

#endif
