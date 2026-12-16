#ifndef PI98_SESSIONS_HPP
#define PI98_SESSIONS_HPP

#include "context.hpp"

namespace pi98 {

// The scope is a lookup key, not a substitute for filesystem permissions.
std::string session_scope(const Model& model);

class Sessions {
public:
    Sessions(const std::string& agent, bool enabled) : agent_(agent), enabled_(enabled) {}
    void detach() { id_.clear(); }
    void save(const Model& model, const Conversation& chat);
    void list(const Model& model) const;
    void resume(const Model& model, const std::string& id, Conversation& chat);
private:
    int directory(const std::string& scope, bool create) const;
    std::string agent_, id_;
    bool enabled_;
};

} // namespace pi98

#endif
