#ifndef PI98_STARTUP_HPP
#define PI98_STARTUP_HPP

#include "tools.hpp"

namespace pi98 {

class Startup {
public:
    Startup(const std::string& version, bool sessions, bool automatic);
    void discover(const Skills* catalog, const std::string& dir, bool project);
    void welcome(const Model& model, const ToolAccess* access, bool editor, bool color, bool banner) const;
    std::vector<std::string> guide(const Model& model, const ToolAccess* access,
                                   const Skill& active, bool editor, bool compact) const;
private:
    std::string version_;
    bool sessions_, automatic_, scanned_;
    std::vector<std::string> names_;
};

} // namespace pi98
#endif
