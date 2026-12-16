#include "render.hpp"
#include "encoding.hpp"
#include <unistd.h>

#include <iostream>

namespace pi98 {
namespace {

const char* const styles[] = {"\033[0m", "\033[1;36m", "\033[33m", "\033[1;35m", "\033[32m",
                              "\033[31m", "\033[2;36m", "\033[1m", "\033[36m"};
enum Ink { normal, heading, literal, keyword, added, removed, muted, strong, marker };

bool identifier(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

bool reserved(const std::string& word)
{
    static const std::string words =
        " auto bool break case char class const continue default do double else enum extern false float for if int "
        "long namespace private public return short signed sizeof static struct switch template true typedef "
        "unsigned using virtual void while always always_comb always_ff assign begin end endcase endmodule "
        "function generate initial input logic module negedge output parameter posedge reg wire def elif except "
        "from import in is lambda not pass raise try with yield echo export fi then done esac local ";
    return words.find(" " + word + " ") != std::string::npos;
}

std::string clean_text(const std::string& text)
{
    std::string clean;
    clean.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = text[i];
        if (c == 0xc2 && i + 1 < text.size()) {
            const unsigned char next = text[i + 1];
            if (next >= 0x80 && next <= 0x9f) {
                ++i;
                continue;
            }
        }
        if (c == '\n' || c == '\t' || (c >= 32 && c != 127))
            clean += text[i];
    }
    return clean;
}

} // namespace

Renderer::Renderer(bool enabled) : enabled_(enabled) { reset(); }

void Renderer::reset()
{
    fenced_ = fence_line_ = inline_code_ = bold_ = escaped_ = false;
    quote_ = previous_ = 0;
    line_ = normal;
    column_ = ticks_ = word_ = 0;
}

void Renderer::plain(const std::string& text, std::ostream& out)
{
    out << terminal_text(clean_text(text), &out == &std::cerr ? STDERR_FILENO : STDOUT_FILENO);
}

int Renderer::style(const std::string& text, std::size_t pos)
{
    const char c = text[pos];
    if (c == '\n') {
        const bool code = fenced_;
        reset();
        fenced_ = code;
        return normal;
    }
    const char previous = previous_;
    previous_ = c;
    const bool first = column_++ == 0;
    if (c == '`' && ticks_ + 1 == column_) {
        if (++ticks_ == 3) {
            fenced_ = !fenced_;
            fence_line_ = true;
        }
    }
    if (fence_line_)
        return muted;
    if (first) {
        if (c == '+') line_ = added;
        else if (c == '-') line_ = removed;
        else if (!fenced_ && c == '#') line_ = heading;
        else if (!fenced_ && c == '>') line_ = muted;
    }
    if (!fenced_ && column_ == 2 && previous == '-' && c == ' ')
        line_ = normal;
    if (line_ != normal)
        return line_;
    if (!fenced_) {
        if (c == '`') inline_code_ = !inline_code_;
        if (inline_code_ || c == '`') return literal;
        if (previous == '*' && c == '*') bold_ = !bold_;
        if (c == '|' || (first && c == '*')) return marker;
        return bold_ ? strong : normal;
    }
    if (quote_) {
        if (!escaped_ && c == quote_) quote_ = 0;
        escaped_ = !escaped_ && c == '\\';
        return literal;
    }
    if (c == '#' || (previous == '/' && c == '/')) {
        line_ = muted;
        return line_;
    }
    if (c == '"' || (c == '\'' && !identifier(previous))) {
        quote_ = c;
        return literal;
    }
    if (c >= '0' && c <= '9') return literal;
    if (!identifier(previous) && identifier(c)) {
        std::size_t end = pos;
        while (end < text.size() && end - pos < 16 && identifier(text[end])) ++end;
        if (reserved(text.substr(pos, end - pos)))
            word_ = static_cast<unsigned int>(end - pos);
    }
    if (word_) {
        --word_;
        return keyword;
    }
    return normal;
}

void Renderer::write(const std::string& text)
{
    const std::string clean = clean_text(text);
    if (!enabled_) {
        std::cout << terminal_text(clean, STDOUT_FILENO);
        return;
    }
    // Reset after every fragment so a cancellation never colors the prompt.
    std::string output;
    int current = normal;
    for (std::size_t i = 0; i < clean.size(); ++i) {
        const int next = style(clean, i);
        if (next != current) {
            output += styles[next];
            current = next;
        }
        output += clean[i];
    }
    if (current != normal)
        output += styles[normal];
    std::cout << output;
}

} // namespace pi98
