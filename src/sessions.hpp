#ifndef PI98_SESSIONS_HPP
#define PI98_SESSIONS_HPP

#include "context.hpp"

namespace pi98 {

// The scope is a lookup key, not a substitute for filesystem permissions.
std::string session_scope(const Model& model);

class Sessions {
public:
    Sessions(const std::string& agent, bool enabled) : agent_(agent), enabled_(enabled) {}
    void detach() { id_.clear(); title_.clear(); }
    void save(const Model& model, const Conversation& chat);
    void list(const Model& model) const;
    void search(const Model& model, const std::string& query) const;
    void rename(const Model& model, const Conversation& chat, const std::string& name);
    void branch(const Model& model, Conversation& chat, const std::string& name);
    std::string markdown(const Conversation& chat) const;
    void resume(const Model& model, const std::string& id, Conversation& chat);
private:
    int directory(const std::string& scope, bool create) const;
    void persist(const Model& model, const Conversation& chat, const std::string& title, Conversation* branch);
    std::string agent_, id_, title_;
    bool enabled_;
};

} // namespace pi98

#endif
