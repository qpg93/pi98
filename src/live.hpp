#ifndef PI98_LIVE_HPP
#define PI98_LIVE_HPP

#include "context.hpp"
#include "editor.hpp"
#include "local.hpp"
#include <deque>
#include <set>
#include <map>
#include <sys/stat.h>

namespace pi98 {

struct MatchCount {
    struct stat version;
    std::size_t hits;
};

struct ReadCache {
    std::map<std::string, struct stat> pages; // Only complete, still-visible pages of this task.
    std::map<std::string, LineIndex> indexes;
    std::string grep_query;
    std::map<std::string, MatchCount> grep_counts;
};

struct Task {
    Task() : calls(0), repeats(0), paused(false), automatic(false), text_only(false) {}
    Conversation chat;
    std::string original, steering, previous;
    std::deque<std::string> queue;
    std::set<std::string> used;
    ReadCache cache;
    std::size_t calls, repeats;
    bool paused, automatic, text_only;
};

class EditingMode;

// A transient right-hand suffix; no alternate screen or cursor position query.
class Live {
public:
    Live(Task* task, unsigned int window);
    ~Live();
    void begin(double tokens);
    void tick();
    void update(double tokens);
    void clear();
    void track(const std::string& text, bool displayed = true);
    void finish();
    const std::string& draft() const { return draft_.text(); }
private:
    Live(const Live&);
    Live& operator=(const Live&);
    void submit(bool queued);
    Task* task_;
    unsigned int window_, column_;
    double tokens_, last_;
    bool visible_, exact_, escape_;
    std::vector<std::string> empty_;
    Editor draft_;
    EditingMode* mode_;
};

} // namespace pi98
#endif
