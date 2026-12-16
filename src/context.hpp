#ifndef PI98_CONTEXT_HPP
#define PI98_CONTEXT_HPP

#include "pi98.hpp"

namespace pi98 {

picojson::value message(const char* role, const std::string& text);

class UsageStats {
public:
    UsageStats();
    void add(const TokenUsage& usage, bool summary = false);
    std::string report(unsigned int window) const;
    std::string status(unsigned int window) const;
    bool near_limit(unsigned int window) const;
    void invalidate_context() { context_ = -1; }
private:
    TokenUsage last_, totals_;
    unsigned int requests_, incomplete_;
    double context_;
};

struct Conversation {
    Conversation() : summarized(false) {}
    picojson::array history;
    std::vector<std::string> prompts;
    UsageStats stats;
    void set_summary(const std::string& text);
    bool summarized;
    std::size_t turns() const;
    bool needs_compaction(unsigned int window) const;
    void compact(const Model& model, bool stream, bool automatic);
};

} // namespace pi98

#endif
