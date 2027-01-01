#ifndef PI98_CONTEXT_HPP
#define PI98_CONTEXT_HPP

#include "pi98.hpp"

namespace pi98 {

picojson::value message(const char* role, const std::string& text);
double estimate_tokens(const std::string& text);
void append_json(std::string& out, const picojson::array& items);
unsigned int budget(unsigned int window);
std::string meter(double count, unsigned int window, bool estimated);

struct TaskBudget {
    enum Stop { none, request_limit, token_limit };
    TaskBudget(unsigned int requests = 0, unsigned int tokens = 0);
    void begin(double input, bool summary);
    void finish(const Reply& reply);
    std::string report() const;
    double max_requests, max_tokens, used;
    std::size_t attempts, summaries, calls, reported;
    Stop stopped;
};

class UsageStats {
public:
    UsageStats();
    TaskBudget task;
    void add(const TokenUsage& usage, bool summary = false);
    std::string report(const Model& model) const;
    std::string status(unsigned int window) const;
    std::string price(const Model& model) const;
    bool near_limit(unsigned int window) const;
    void estimate(double n) { estimate_ = n; }
    double current() const { return context_ >= 0 ? context_ : estimate_; }
    void invalidate_context() { context_ = estimate_ = -1; }
private:
    TokenUsage last_, totals_;
    unsigned int requests_, incomplete_;
    double context_, estimate_;
};

struct Conversation {
    Conversation() : summarized(false), history_bytes(0) {}
    void swap(Conversation& other);
    picojson::array history;
    std::vector<std::string> prompts;
    std::string checklist; // Local display only, never appended to model history.
    void note_answer(const std::string& text);
    std::string tasks() const;
    UsageStats stats;
    void set_summary(const std::string& text);
    bool summarized;
    std::size_t history_bytes; // Exact when known, zero after restore or compaction.
    std::size_t turns() const;
    std::string report(unsigned int window, const std::string& pending) const;
    bool needs_compaction(unsigned int window) const;
    void compact(const Model& model, bool stream, bool automatic, bool active = false);
};

} // namespace pi98

#endif
