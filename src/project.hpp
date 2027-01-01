#ifndef PI98_PROJECT_HPP
#define PI98_PROJECT_HPP

#include <string>
#include <vector>

namespace pi98 {

struct Project {
    Project() : instructions(false), mentions(false), git(false), decided(false) {}
    void configure(unsigned int& limit);
    std::string expand(const std::string& prompt, bool& grant);
    void reset() { decided = false; status.clear(); }
    bool instructions, mentions, git, decided;
    std::string status;
    std::vector<std::string> ignore_rules;
    bool ignores(const std::string& name, bool directory) const;
    bool ignores_directory(const std::string& path) const;
    bool complete_reference(std::string& draft, std::string& hint) const;
};

std::string branch_label();
std::string git_status();
std::vector<std::string> fuzzy_files(const Project& project, const std::string& path, const std::string& query);

} // namespace pi98

#endif
