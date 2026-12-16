#ifndef PI98_PROJECT_HPP
#define PI98_PROJECT_HPP

#include <string>

namespace pi98 {

struct Project {
    Project() : instructions(false), mentions(false), git(false), decided(false) {}
    void configure(unsigned int& limit);
    std::string expand(const std::string& prompt, bool& grant);
    void reset() { decided = false; status.clear(); }
    bool instructions, mentions, git, decided;
    std::string status;
};

std::string branch_label();
std::string git_status();
bool complete_reference(std::string& draft, std::string& hint);

} // namespace pi98

#endif
