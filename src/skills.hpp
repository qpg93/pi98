#ifndef PI98_SKILLS_HPP
#define PI98_SKILLS_HPP

#include <map>
#include <string>

namespace pi98 {

struct Skill {
    Skill() : manual_only(false) {}
    std::string name;
    std::string description;
    std::string path;
    std::string instructions;
    bool manual_only;
};

typedef std::map<std::string, Skill> Skills;
Skills discover_skills(const std::string& agent_dir, bool project);
Skill load_skill(const std::string& path);
Skill load_named_skill(const Skills& skills, const std::string& name);
std::string skill_prompt(const Skill& skill, const std::string& request);
void list_skills(const Skills& skills);

}

#endif
