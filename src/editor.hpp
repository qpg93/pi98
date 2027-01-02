#ifndef PI98_EDITOR_HPP
#define PI98_EDITOR_HPP

#include <string>
#include <vector>

namespace pi98 {

struct Project;

// The draft and cursor are byte-based. Only complete UTF-8 characters enter the draft.
class Editor {
public:
    enum Action { editing, submit, quit, suspend };
    Editor(const std::vector<std::string>& history, const Project* project);
    Action input(unsigned char byte);
    void clear();
    void restore(const std::string& draft);
    bool pasting() const { return pasting_; }
    const std::string& text() const { return text_; }
    const std::string& display() const { return folded_ ? compact_ : text_; }
    std::size_t cursor() const { return folded_ ? compact_cursor_ : cursor_; }
    const std::string& hint() const { return hint_; }
    bool more() const { return more_; }
private:
    void insert(const std::string& text);
    void move(int direction, bool erase);
    void recall(int direction);
    void vertical(int direction);
    void word(int direction);
    void search(bool older);
    void stop_search(bool restore);
    void complete(bool previous);
    void select(bool previous);
    void escape_key();
    void paste(unsigned char byte);
    const std::vector<std::string>& history_;
    std::size_t position_, cursor_;
    std::string text_, draft_, pending_, hint_, pasted_;
    const Project* project_;
    bool pasting_, overflow_, invalid_, more_;
    std::size_t column_, start_, choice_;
    std::vector<std::string> choices_;
    bool searching_, folded_;
    std::size_t match_, saved_cursor_, compact_cursor_;
    std::string query_, saved_, compact_;
};

} // namespace pi98

#endif
