#ifndef PI98_TOOLS_HPP
#define PI98_TOOLS_HPP

#include "pi98.hpp"
#include "skills.hpp"

namespace pi98 {

std::string run_turn(const Model& model, picojson::array& history, bool tools,
                     const Skills* automatic, Skill* active);
std::string workspace_tool(const std::string& name, const picojson::object& arguments);
std::string skill_file(const Skill& active, const std::string& path);
std::string shell_tool(const std::string& command, unsigned int timeout);
std::string argument(const picojson::object& args, const char* key);

}

#endif
