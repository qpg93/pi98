#include "editor.hpp"
#include "project.hpp"

#include <stdexcept>
#include <wchar.h>

namespace pi98 {
namespace {

const std::size_t draft_limit = 64UL * 1024UL;
const std::string paste_end = "\033[201~";

bool continuation(char byte)
{
    return (static_cast<unsigned char>(byte) & 0xc0) == 0x80;
}

// Reject an unsafe paste as a whole, rather than submitting modified source code.
bool printable(const std::string& text)
{
    mbstate_t state = mbstate_t();
    for (std::size_t i = 0; i < text.size();) {
        wchar_t wc;
        const std::size_t n = mbrtowc(&wc, text.data() + i, text.size() - i, &state);
        if (!n || n > text.size() - i || (wc != '\n' && wc != '\t' && wcwidth(wc) < 0))
            return false;
        i += n;
    }
    return true;
}

} // namespace

Editor::Editor(const std::vector<std::string>& history, const Project* project) :
    history_(history), position_(history.size()), cursor_(0), project_(project), pasting_(false), overflow_(false), invalid_(false), more_(false) {}

void Editor::clear()
{
    position_ = history_.size();
    cursor_ = 0;
    text_.clear();
    draft_.clear();
    pending_.clear();
    pasted_.clear();
    hint_.clear();
    pasting_ = overflow_ = invalid_ = more_ = false;
}

void Editor::insert(const std::string& text)
{
    if (text.size() > draft_limit - text_.size()) {
        hint_ = "Input exceeds 64 KiB";
        return;
    }
    text_.insert(cursor_, text);
    cursor_ += text.size();
}

void Editor::move(int direction, bool erase)
{
    const std::size_t old = cursor_;
    if (direction < 0 && cursor_) {
        do { --cursor_; } while (cursor_ && continuation(text_[cursor_]));
        if (erase)
            text_.erase(cursor_, old - cursor_);
    } else if (direction > 0 && cursor_ < text_.size()) {
        do { ++cursor_; } while (cursor_ < text_.size() && continuation(text_[cursor_]));
        if (erase) {
            text_.erase(old, cursor_ - old);
            cursor_ = old;
        }
    }
}

void Editor::recall(int direction)
{
    if (direction < 0 && position_) {
        if (position_ == history_.size())
            draft_ = text_;
        --position_;
    } else if (direction > 0 && position_ < history_.size()) {
        ++position_;
    } else {
        return;
    }
    text_ = position_ == history_.size() ? draft_ : history_[position_];
    cursor_ = text_.size();
}

void Editor::complete()
{
    static const char* const commands[] = {"/help", "/startup", "/model", "/tools", "/skills", "/skill:", "/clear", "/quit",
                                           "/thinking", "/usage", "/context", "/compact", "/new", "/resume", "/sessions", "/rename",
                                           "/fork", "/export", "/undo", "/diff", "/checkpoint", "/restore", "/git", "/tasks", "/continue", "/discard",
                                           "/render", "/details", "/changes", "/changes send", "/log", "/log list", "/log find", "/log tail", "/log around", "/log send", "/log clear",
                                           "/errors", "/build", "/build start", "/build cancel", "/permissions", "/permissions normal",
                                           "/permissions reset", "/permissions read-only", "/permissions allow-read ", "/permissions allow-reads",
                                           "/permissions trust pwd", "/permissions trust date -u", "/permissions trust uname -s"};
    if (project_ && project_->mentions && cursor_ == text_.size()) {
        std::string draft = text_;
        if (project_->complete_reference(draft, hint_)) {
            if (printable(draft)) {
                text_ = draft;
                cursor_ = text_.size();
            } else {
                hint_ = "Cannot insert non-printable path";
            }
            return;
        }
    }
    if (text_.empty() || text_[0] != '/' || cursor_ != text_.size()) {
        insert("    ");
        return;
    }
    std::string prefix;
    for (std::size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); ++i) {
        const std::string name(commands[i]);
        if (name.compare(0, text_.size(), text_) != 0)
            continue;
        if (prefix.empty())
            prefix = name;
        while (name.compare(0, prefix.size(), prefix) != 0)
            prefix.erase(prefix.size() - 1);
        hint_ += name + "  ";
    }
    if (!prefix.empty()) {
        text_ = prefix;
        cursor_ = prefix.size();
    }
}

void Editor::escape_key()
{
    const std::string key = pending_.substr(2);
    if (key == "A") recall(-1);
    else if (key == "B") recall(1);
    else if (key == "C") move(1, false);
    else if (key == "D") move(-1, false);
    else if (key == "3~") move(1, true);
    else if (key == "H" || key == "1~" || key == "7~") cursor_ = 0;
    else if (key == "F" || key == "4~" || key == "8~") cursor_ = text_.size();
    else if (key == "200~") {
        pasting_ = true;
        hint_ = "Pasting...";
    }
    pending_.clear();
}

void Editor::paste(unsigned char byte)
{
    pending_ += static_cast<char>(byte);
    while (paste_end.compare(0, pending_.size(), pending_) != 0) {
        if (pasted_.size() < draft_limit)
            pasted_ += pending_[0];
        else
            overflow_ = true;
        pending_.erase(0, 1);
    }
    if (pending_ != paste_end)
        return;
    std::string normalized;
    for (std::size_t i = 0; i < pasted_.size(); ++i) {
        if (pasted_[i] == '\r') {
            if (i + 1 < pasted_.size() && pasted_[i + 1] == '\n')
                ++i;
            normalized += '\n';
        } else {
            normalized += pasted_[i];
        }
    }
    if (overflow_ || !printable(normalized)) {
        hint_ = "Paste rejected: limit 64 KiB, printable UTF-8 only";
    } else {
        hint_ = "Pasted - Enter to send";
        insert(normalized);
    }
    pasted_.clear();
    pending_.clear();
    pasting_ = overflow_ = false;
}

Editor::Action Editor::input(unsigned char byte)
{
    if (pasting_) {
        paste(byte);
        return editing;
    }
    hint_.clear();
    if (byte == 3) {
        clear();
        return editing;
    }
    if (!pending_.empty() && pending_[0] == '\033') {
        if (pending_.size() == 1 && byte != '[' && byte != 'O') {
            pending_.clear();
        } else {
            pending_ += static_cast<char>(byte);
            if (pending_.size() > 2 && byte >= 0x40 && byte <= 0x7e)
                escape_key();
            else if (pending_.size() > 32)
                pending_.clear();
            return editing;
        }
    }
    if (!pending_.empty() && (byte & 0xc0) != 0x80) {
        pending_.clear();
        invalid_ = true;
    }
    if (invalid_) {
        hint_ = "Invalid UTF-8: Ctrl-C to clear; check terminal encoding";
        return editing;
    }
    switch (byte) {
    case '\r': return submit;
    case '\n': insert("\n"); break;
    case '\t': complete(); break;
    case '\033': pending_ = "\033"; break;
    case 15: more_ = !more_; break;
    case 1: cursor_ = 0; break;
    case 5: cursor_ = text_.size(); break;
    case 4:
        if (text_.empty()) return quit;
        move(1, true);
        break;
    case 8: case 127: move(-1, true); break;
    case 11: text_.erase(cursor_); break;
    case 21: text_.erase(0, cursor_); cursor_ = 0; break;
    case 26: return suspend;
    default:
        if (byte >= 32) {
            pending_ += static_cast<char>(byte);
            mbstate_t state = mbstate_t();
            wchar_t wc;
            const std::size_t n = mbrtowc(&wc, pending_.data(), pending_.size(), &state);
            if (n != static_cast<std::size_t>(-2)) {
                if (n == pending_.size() && wcwidth(wc) >= 0) {
                    insert(pending_);
                } else {
                    invalid_ = true;
                    hint_ = "Invalid input: Ctrl-C to clear; try --plain";
                }
                pending_.clear();
            }
        }
    }
    return editing;
}

} // namespace pi98
