#ifndef PI98_PROJECT_HPP
#define PI98_PROJECT_HPP

#include <set>
#include <string>
#include <vector>

namespace pi98 {

// Grants name workspace-relative paths, never descriptors or restored data.
// A trailing slash distinguishes a subtree from a single file.
struct ReadGrants {
    ReadGrants() : all(false), task(false) {}
    bool all, task;
    std::set<std::string> paths;
    const char* status() const;
    bool covers(const std::string& path, bool file) const;
    bool confirm(const std::string& preview, const std::vector<std::string>& targets, bool files);
};

bool read_target_file(const std::string& path);

struct Project {
    Project() : instructions(false), mentions(false), git(false), decided(false) {}
    void configure(unsigned int& limit);
    std::string expand(const std::string& prompt, ReadGrants& grants);
    void reset() { decided = false; status.clear(); }
    bool instructions, mentions, git, decided;
    std::string status;
    std::vector<std::string> ignore_rules;
    bool ignores(const std::string& name, bool directory) const;
    bool ignores_directory(const std::string& path) const;
    bool complete_reference(std::string& draft, std::string& hint, std::size_t& start,
                            std::vector<std::string>& choices) const;
};

std::string branch_label();
std::string git_status();
std::vector<std::string> fuzzy_files(const Project& project, const std::string& path, const std::string& query);

} // namespace pi98

#endif
