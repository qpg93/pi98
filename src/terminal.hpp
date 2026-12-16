#ifndef PI98_TERMINAL_HPP
#define PI98_TERMINAL_HPP

#include "tools.hpp"

namespace pi98 {

void print_help();

class Terminal {
public:
    explicit Terminal(bool plain);
    bool enabled() const { return enabled_; }
    bool color() const { return color_; }
    bool prompt(const Model& model, bool stream, const ToolAccess* access,
                const UsageStats& stats, std::string& line);
    void clear_history() { history_.clear(); }
    void set_guide(const std::vector<std::string>& lines) { guide_ = lines; }
    void help() const;
    void assistant() const;
    void error(const std::string& message) const;
private:
    bool enabled_;
    bool color_;
    std::string workspace_;
    std::vector<std::string> history_, guide_;
};

} // namespace pi98

#endif
