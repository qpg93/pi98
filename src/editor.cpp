#include "editor.hpp"
#include "project.hpp"

#include <algorithm>
#include <sstream>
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

bool blank(char c)
{
    return c == ' ' || c == '\t' || c == '\n';
}

// Move along one logical line, counting terminal cells, not UTF-8 bytes.
std::size_t advance(const std::string& text, std::size_t start, std::size_t end,
                    std::size_t limit, std::size_t& cells)
{
    mbstate_t state = mbstate_t();
    cells = 0;
    while (start < end && text[start] != '\n') {
        wchar_t wc;
        const std::size_t n = mbrtowc(&wc, text.data() + start, end - start, &state);
        if (!n || n > end - start) break;
        const std::size_t width = wc == '\t' ? 1 : std::max(0, wcwidth(wc));
        if (cells + width > limit) break;
        start += n;
        cells += width;
    }
    return start;
}

} // namespace

Editor::Editor(const std::vector<std::string>& history, const Project* project) :
    history_(history), project_(project)
{
    clear();
}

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
    column_ = std::string::npos;
    choices_.clear();
    searching_ = folded_ = false;
    query_.clear();
    saved_.clear();
    compact_.clear();
}

void Editor::restore(const std::string& draft)
{
    if (!draft.empty() && draft.size() <= draft_limit && printable(draft)) {
        insert(draft);
        hint_ = "Unsent draft - Enter to send";
    }
}

void Editor::insert(const std::string& text)
{
    if (searching_) {
        if (query_.size() + text.size() <= 256) query_ += text;
        search(false);
        return;
    }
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

void Editor::vertical(int direction)
{
    const std::size_t start = cursor_ ? text_.rfind('\n', cursor_ - 1) + 1 : 0;
    const std::size_t next = text_.find('\n', cursor_);
    if ((direction < 0 && !start) || (direction > 0 && next == std::string::npos)) {
        column_ = std::string::npos;
        recall(direction);
        return;
    }
    if (column_ == std::string::npos)
        advance(text_, start, cursor_, draft_limit * 2, column_);
    const std::size_t target = direction > 0 ? next + 1 : start < 2 ? 0 : text_.rfind('\n', start - 2) + 1;
    std::size_t cells;
    cursor_ = advance(text_, target, text_.size(), column_, cells);
}

void Editor::word(int direction)
{
    if (direction < 0) {
        while (cursor_ && blank(text_[cursor_ - 1])) move(-1, false);
        while (cursor_ && !blank(text_[cursor_ - 1])) move(-1, false);
    } else {
        while (cursor_ < text_.size() && !blank(text_[cursor_])) move(1, false);
        while (cursor_ < text_.size() && blank(text_[cursor_])) move(1, false);
    }
}

void Editor::search(bool older)
{
    if (!searching_) {
        saved_ = text_;
        saved_cursor_ = cursor_;
        query_.clear();
        searching_ = true;
        older = false;
    }
    std::size_t i = older && match_ < history_.size() ? match_ : history_.size();
    while (i && history_[i - 1].find(query_) == std::string::npos) --i;
    match_ = i ? i - 1 : history_.size();
    text_ = i ? history_[match_] : saved_;
    cursor_ = i ? text_.size() : saved_cursor_;
    hint_ = (i ? "Ctrl-R: " : "No match: ") + query_ + " | Enter select | Ctrl-G cancel";
}

void Editor::stop_search(bool restore)
{
    if (restore || match_ == history_.size()) {
        text_ = saved_;
        cursor_ = saved_cursor_;
    } else {
        if (position_ == history_.size()) draft_ = saved_;
        position_ = match_;
    }
    searching_ = false;
    hint_.clear();
}

void Editor::select(bool previous)
{
    const std::size_t count = choices_.size();
    if (previous)
        choice_ = choice_ ? choice_ - 1 : count - 1;
    else
        choice_ = choice_ == count ? 0 : (choice_ + 1) % count;
    const std::string& token = choices_[choice_];
    if (start_ + token.size() > draft_limit || !printable(token)) {
        hint_ = "Cannot insert path";
        return;
    }
    text_.replace(start_, std::string::npos, token);
    cursor_ = text_.size();
    std::ostringstream out;
    out << choice_ + 1 << '/' << count << " | Tab next | Shift-Tab previous";
    hint_ = out.str();
}

void Editor::complete(bool previous)
{
    if (!choices_.empty()) {
        select(previous);
        return;
    }
    static const char* const commands[] = {"/help", "/startup", "/model", "/tools", "/skills", "/skill:", "/clear", "/quit",
                                           "/thinking", "/usage", "/context", "/compact", "/new", "/resume", "/sessions", "/rename",
                                           "/fork", "/export", "/undo", "/diff", "/checkpoint", "/restore", "/git", "/tasks", "/continue", "/discard",
                                           "/render", "/render compact", "/render full", "/render last", "/details", "/changes", "/changes send", "/log", "/log list", "/log find", "/log tail", "/log around", "/log send", "/log send around", "/log clear",
                                           "/errors", "/errors send", "/build", "/build start", "/build cancel", "/permissions", "/permissions normal",
                                           "/permissions reset", "/permissions read-only", "/permissions allow-read ", "/permissions allow-reads",
                                           "/permissions trust pwd", "/permissions trust date -u", "/permissions trust uname -s"};
    if (project_ && project_->mentions && cursor_ == text_.size()) {
        std::string draft = text_;
        if (project_->complete_reference(draft, hint_, start_, choices_)) {
            if (printable(draft)) {
                text_ = draft;
                cursor_ = text_.size();
            } else {
                hint_ = "Cannot insert non-printable path";
            }
            if (!choices_.empty()) {
                choice_ = choices_.size();
                if (previous) select(true);
            }
            return;
        }
    }
    if (text_.empty() || text_[0] != '/' || cursor_ != text_.size()) {
        if (!previous) insert("    ");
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
        choices_.push_back(name);
    }
    if (!prefix.empty()) {
        text_ = prefix;
        cursor_ = prefix.size();
        start_ = 0;
        choice_ = choices_.size();
        if (choices_.size() == 1) choices_.clear();
        else if (previous) select(true);
    }
}

void Editor::escape_key()
{
    const std::string key = pending_.substr(2);
    if (key != "Z") choices_.clear();
    if (key != "A" && key != "B") column_ = std::string::npos;
    if (key == "A") vertical(-1);
    else if (key == "B") vertical(1);
    else if (key == "1;5D" || key == "5D") word(-1);
    else if (key == "1;5C" || key == "5C") word(1);
    else if (key == "Z") complete(true);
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
        if (normalized.size() <= draft_limit - text_.size()) {
            const std::size_t lines = 1 + std::count(normalized.begin(), normalized.end(), '\n');
            if (lines > 6 || normalized.size() > 1024) {
                std::ostringstream badge;
                badge << "[Pasted " << lines << " lines, " << normalized.size() << " bytes]";
                compact_ = text_;
                compact_.insert(cursor_, badge.str());
                compact_cursor_ = cursor_ + badge.str().size();
                folded_ = true;
                hint_ = "Ctrl-P expand | Enter sends full text";
            }
        }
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
    if (pending_.empty() && !invalid_) {
        if (byte != 27 && byte != '\t') choices_.clear();
        if (byte != 27) column_ = std::string::npos;
        if (byte == 16 && !compact_.empty()) {
            folded_ = !folded_;
            if (folded_) hint_ = "Ctrl-P expand | Enter sends full text";
            return editing;
        }
        if (byte != 15 && byte != '\r') {
            folded_ = false;
            compact_.clear();
        }
        if (byte == 18 && !history_.empty()) {
            search(true);
            return editing;
        }
        if (searching_) {
            if (byte == 8 || byte == 127) {
                if (!query_.empty()) {
                    std::size_t i = query_.size() - 1;
                    while (i && continuation(query_[i])) --i;
                    query_.erase(i);
                }
                search(false);
                return editing;
            }
            if (byte < 32) {
                stop_search(byte != '\r');
                if (byte != 27) return editing;
            }
        }
    }
    if (!pending_.empty() && pending_[0] == '\033') {
        if (pending_.size() == 1 && byte != '[' && byte != 'O') {
            choices_.clear();
            column_ = std::string::npos;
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
    case '\t': complete(false); break;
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
