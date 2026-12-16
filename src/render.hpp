#ifndef PI98_RENDER_HPP
#define PI98_RENDER_HPP

#include <iosfwd>
#include <string>

namespace pi98 {

// Keep the original text copyable. Only the terminal receives these styles.
class Renderer {
public:
    explicit Renderer(bool enabled);
    void write(const std::string& text);
    void reset();
    static void plain(const std::string& text, std::ostream& out);
private:
    int style(const std::string& text, std::size_t pos);
    bool enabled_, fenced_, fence_line_, inline_code_, bold_, escaped_;
    char quote_, previous_;
    int line_;
    unsigned int column_, ticks_, word_;
};

} // namespace pi98
#endif
