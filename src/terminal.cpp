#include "terminal.hpp"
#include "editor.hpp"
#include "live.hpp"
#include "encoding.hpp"
#include "render.hpp"
#include "local.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#include <wchar.h>

namespace pi98 {
namespace {

const char* cyan = "\033[1;36m";
const char* green = "\033[1;32m";
const char* muted = "\033[2m";
const char* reset = "\033[0m";

std::string style(bool color, const char* code, const std::string& text)
{
    return color ? code + text + reset : text;
}

bool window(struct winsize& size)
{
    return ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_col && size.ws_row;
}

volatile sig_atomic_t interrupted = 0;
volatile sig_atomic_t stopping = 0;
const int signals[] = { SIGINT, SIGTSTP, SIGTERM, SIGHUP, SIGQUIT };

void handle_signal(int number)
{
    if (number == SIGINT)
        interrupted = 1;
    else
        stopping = number;
}

} // namespace

// Keep signal handlers async-safe; unwind the editor before stopping or exiting.
class EditingMode {
public:
    EditingMode() : count_(0), active_(false)
    {
        if (tcgetattr(STDIN_FILENO, &saved_) != 0)
            return;
        interrupted = stopping = 0;
        struct sigaction action;
        action.sa_handler = handle_signal;
        action.sa_flags = 0;
        sigemptyset(&action.sa_mask);
        for (; count_ < sizeof(signals) / sizeof(signals[0]); ++count_) {
            if (sigaction(signals[count_], &action, &previous_[count_]) != 0)
                return;
        }
        struct termios raw = saved_;
        raw.c_lflag &= ~(ICANON | ECHO | ECHONL | ISIG | IEXTEN);
        raw.c_iflag &= ~(ICRNL | INLCR | IGNCR | IXON | ISTRIP);
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0) {
            active_ = true;
            std::cout << "\033[?2004h" << std::flush;
        }
    }
    ~EditingMode()
    {
        if (active_) {
            while (tcsetattr(STDIN_FILENO, TCSANOW, &saved_) != 0 && errno == EINTR) {}
            std::cout << "\033[?2004l" << std::flush;
        }
        while (count_) {
            --count_;
            sigaction(signals[count_], &previous_[count_], 0);
        }
    }
    bool active() const { return active_; }
private:
    EditingMode(const EditingMode&);
    EditingMode& operator=(const EditingMode&);
    struct termios saved_;
    struct sigaction previous_[sizeof(signals) / sizeof(signals[0])];
    std::size_t count_;
    bool active_;
};

Live::Live(Task* task, unsigned int window) : task_(task), window_(window), column_(0), tokens_(0),
    last_(0), visible_(false), exact_(false), escape_(false), draft_(empty_, 0), mode_(0) {}

Live::~Live() { finish(); }

void Live::begin(double tokens)
{
    if (!task_)
        return;
    tokens_ = tokens;
    exact_ = false;
    last_ = 0;
    column_ = 0;
    escape_ = false;
    mode_ = new EditingMode();
}

void Live::clear()
{
    if (visible_)
        std::cout << "\033[K" << std::flush;
    visible_ = false;
}

void Live::finish()
{
    clear();
    delete mode_;
    mode_ = 0;
    if (stopping && task_) {
        const int signal = stopping;
        stopping = 0;
        raise(signal == SIGTSTP ? SIGSTOP : signal);
    }
}

void Live::track(const std::string& text, bool displayed)
{
    if (!mode_)
        return;
    tokens_ += estimate_tokens(text);
    exact_ = false;
    if (!displayed)
        return;
    const std::size_t newline = text.rfind('\n');
    if (newline != std::string::npos)
        column_ = 0;
    for (std::size_t i = newline + 1; i < text.size(); ++i)
        column_ += text[i] == '\t' ? 8 : 1;
}

void Live::update(double tokens)
{
    exact_ = true;
    tokens_ = tokens;
    last_ = 0;
}

void Live::submit(bool queued)
{
    std::string text = draft_.text();
    draft_.clear();
    if (text == "/pause") {
        task_->paused = true;
        throw RequestCancelled();
    }
    if (text.compare(0, 7, "/queue ") == 0) {
        text.erase(0, 7);
        queued = true;
    }
    if (text.empty())
        return;
    if (text[0] == '/' || task_->queue.size() >= 8 || text.size() + task_->steering.size() > text_limit)
        throw std::runtime_error("Invalid in-flight message: use plain text, up to eight queued prompts");
    if (queued)
        task_->queue.push_back(text);
    else
        task_->steering += (task_->steering.empty() ? "" : "\n") + text;
}

void Live::tick()
{
    if (!mode_ || !mode_->active())
        return;
    if (interrupted || stopping)
        throw RequestCancelled();
    struct pollfd input = {STDIN_FILENO, POLLIN, 0};
    if (poll(&input, 1, 0) > 0 && (input.revents & POLLIN)) {
        char data[4096];
        const ssize_t n = read(STDIN_FILENO, data, sizeof(data));
        for (ssize_t i = 0; i < n; ++i) {
            const unsigned char key = data[i];
            if (draft_.pasting()) {
                draft_.input(key);
                continue;
            }
            if (key == 3)
                throw RequestCancelled();
            if (key == 27) {
                escape_ = true;
                continue;
            }
            if (escape_ && key != '\r' && key != '\n')
                draft_.input(27);
            if (key == '\r' || (escape_ && key == '\n')) {
                if (draft_.input('\r') != Editor::submit)
                    throw std::runtime_error("Invalid in-flight input; correction not sent");
                submit(escape_);
            } else {
                draft_.input(key);
            }
            escape_ = false;
        }
        last_ = 0;
    } else if (escape_) {
        task_->paused = true;
        throw RequestCancelled();
    }
    const double now = clock_seconds();
    if (now - last_ < 0.1)
        return;
    last_ = now;
    clear();
    struct winsize size;
    if (!window(size) || size.ws_col < 16)
        return;
    const std::string& draft = draft_.text();
    const std::size_t keep = size.ws_col - 5;
    const std::string label = !draft.empty() ? " > " + preview_line(draft.substr(draft.size() > keep ? draft.size() - keep : 0)) :
        std::string("  ") + meter(tokens_, window_, !exact_) + (!task_->steering.empty() ? " | steering" : "") +
        (!task_->queue.empty() ? " | queued" : "");
    if (column_ + 12 < size.ws_col) {
        std::cout << "\0337" << label.substr(0, size.ws_col - column_ - 1) << "\0338" << std::flush;
        visible_ = true;
    }
}

namespace {

// Search hints can include typed UTF-8. Do not split a scalar at the edge.
std::string clipped_hint(const std::string& hint, std::size_t width)
{
    mbstate_t state = mbstate_t();
    std::size_t i = 0;
    while (i < hint.size()) {
        wchar_t wc;
        const std::size_t n = mbrtowc(&wc, hint.data() + i, hint.size() - i, &state);
        if (!n || n > hint.size() - i) break;
        const int cells = wcwidth(wc);
        if (cells < 0 || static_cast<std::size_t>(cells) > width) break;
        width -= cells;
        i += n;
    }
    return hint.substr(0, i);
}

// Only the frame below the committed transcript belongs to us. Never enter
// the alternate screen, hide the hardware cursor or erase the scrollback.
class Frame {
public:
    Frame() : above_(0), visible_(false) {}
    ~Frame() { erase(); }
    void erase()
    {
        if (!visible_)
            return;
        std::cout << '\r';
        if (above_)
            std::cout << "\033[" << above_ << 'A';
        std::cout << "\033[J";
        visible_ = false;
    }
    void draw(const Editor& editor, const struct winsize& size, bool color,
              const std::string& title, const std::string& status, const std::vector<std::string>& guide)
    {
        erase();
        const std::size_t width = size.ws_col > 1 ? size.ws_col - 1 : 0;
        if (width < 4 || size.ws_row < 3) {
            std::cout << std::string("...").substr(0, width) << std::flush;
            above_ = 0;
            visible_ = true;
            return;
        }
        const std::size_t capacity = width - 2;
        std::vector<std::string> rows(1);
        const std::string& text = editor.display();
        std::size_t column = 0, cursor_row = 0, cursor_col = 0;
        mbstate_t state = mbstate_t();
        for (std::size_t i = 0; ; ) {
            std::size_t bytes = 0, cells = 0;
            if (i < text.size()) {
                wchar_t wc;
                bytes = mbrtowc(&wc, text.data() + i, text.size() - i, &state);
                if (!bytes || bytes > text.size() - i)
                    throw std::runtime_error("Invalid input character");
                cells = wc == '\t' ? 1 : std::max(0, wcwidth(wc));
                if (column + cells > capacity) {
                    rows.push_back("");
                    column = 0;
                }
            }
            if (i == editor.cursor()) {
                cursor_row = rows.size() - 1;
                cursor_col = column + 2;
            }
            if (i == text.size())
                break;
            if (text[i] == '\n') {
                rows.push_back("");
                column = 0;
            } else {
                if (text[i] == '\t') rows.back() += ' ';
                else rows.back().append(text, i, bytes);
                column += cells;
            }
            i += bytes;
        }
        const std::size_t count = std::min<std::size_t>(rows.size(), std::min<int>(6, size.ws_row - 2));
        const std::size_t first = cursor_row < count ? 0 : cursor_row - count + 1;
        std::string rule = title.substr(0, width);
        rule.append(width - rule.size(), '-');
        std::ostringstream output;
        const std::size_t extra = editor.more() ? std::min<std::size_t>(guide.size(), size.ws_row - count - 2) : 0;
        for (std::size_t i = 0; i < extra; ++i)
            output << style(color, guide[i][0] == '[' ? cyan : muted, guide[i].substr(0, width)) << "\r\n";
        output << style(color, muted, rule) << "\r\n";
        for (std::size_t i = first; i < first + count; ++i) {
            const char* prefix = !i ? "> " : i == first ? "^ " : "| ";
            output << style(color, cyan, prefix) << rows[i] << "\r\n";
        }
        std::string footer = editor.hint().empty() ? status : editor.hint();
        if (editor.more() && extra < guide.size())
            footer = "/startup full list | Ctrl-O close";
        else if (first + count < rows.size())
            footer = "More below | " + footer;
        output << style(color, muted, clipped_hint(footer, width));
        above_ = extra + 1 + cursor_row - first;
        output << '\r' << "\033[" << count + 1 + extra - above_ << 'A' << "\033[" << cursor_col << 'C';
        std::cout << output.str() << std::flush;
        visible_ = true;
    }
private:
    std::size_t above_;
    bool visible_;
};

Editor::Action edit(Editor& editor, bool color, const std::string& title, const std::string& status,
                    const std::vector<std::string>& guide)
{
    Frame frame;
    struct winsize size = winsize();
    bool dirty = true;
    while (!stopping) {
        if (interrupted) {
            interrupted = 0;
            editor.clear();
            dirty = true;
        }
        struct winsize next;
        if (window(next) && (next.ws_row != size.ws_row || next.ws_col != size.ws_col)) {
            size = next;
            dirty = true;
        }
        if (dirty) {
            frame.draw(editor, size, color, title, status, guide);
            dirty = false;
        }
        struct pollfd channel = { STDIN_FILENO, POLLIN, 0 };
        const int ready = poll(&channel, 1, 150);
        if (!ready || (ready < 0 && errno == EINTR))
            continue;
        if (ready < 0)
            throw std::runtime_error("Cannot poll terminal input");
        char chunk[4096];
        const ssize_t n = read(STDIN_FILENO, chunk, sizeof(chunk));
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return Editor::quit;
        for (ssize_t i = 0; i < n; ++i) {
            const Editor::Action action = editor.input(static_cast<unsigned char>(chunk[i]));
            if (action != Editor::editing)
                return action;
        }
        dirty = true;
    }
    return Editor::suspend;
}

} // namespace

Terminal::Terminal(bool plain) : enabled_(false), color_(false)
{
    const char* term = std::getenv("TERM");
    struct winsize size;
    if (plain || !term || !*term || std::string(term) == "dumb" || !isatty(STDIN_FILENO) ||
        !isatty(STDOUT_FILENO) || !isatty(STDERR_FILENO) || !window(size) || size.ws_col < 12 || size.ws_row < 3 ||
        !inline_encoding())
        return;
    char cwd[PATH_MAX];
    workspace_ = getcwd(cwd, sizeof(cwd)) ? preview_line(cwd) : ".";
    enabled_ = true;
    color_ = !std::getenv("NO_COLOR");
}

void Terminal::assistant() const
{
    if (enabled_)
        std::cout << style(color_, green, "Assistant") << '\n';
}

void Terminal::error(const std::string& message) const
{
    std::cerr << style(color_, "\033[1;31m", "pi98: ") << message << '\n';
}

void Terminal::reply_preview(const std::string& answer, bool render)
{
    folded_reply_.clear();
    std::size_t end = 0, lines = 0;
    while (end < answer.size() && end < 2048 && lines < 12)
        if (answer[end++] == '\n') ++lines;
    while (end && end < answer.size() && (static_cast<unsigned char>(answer[end]) & 0xc0) == 0x80) --end;
    assistant();
    Renderer renderer(render && color_);
    renderer.write(answer.substr(0, end));
    std::cout << '\n';
    if (end != answer.size()) {
        folded_reply_ = answer;
        std::cout << "[Reply folded; /render last to show in full.]\n";
    }
}

void Terminal::expand_reply() const
{
    if (folded_reply_.empty()) {
        std::cout << "No folded reply.\n";
        return;
    }
    Renderer::plain(folded_reply_, std::cout);
    std::cout << '\n';
}

void Terminal::retain(const std::string& draft)
{
    if (draft.empty()) return;
    if (draft_.size() + draft.size() + (draft_.empty() ? 0 : 1) > text_limit) {
        error("Pending draft exceeds 64 KiB; new draft not retained or sent");
        return;
    }
    if (!draft_.empty()) draft_ += '\n';
    draft_ += draft;
}

bool Terminal::prompt(const Model& model, bool stream, const ToolAccess* access,
                      const UsageStats& stats, std::string& line)
{
    if (enabled_) {
        std::string title = "-- " + preview_line(model.provider) + " / " + preview_line(model.id) + " ";
        if (access && access->project.git) {
            const std::string branch = branch_label();
            if (!branch.empty())
                title += "| " + branch + " " + access->project.status;
        }
        if (access && access->read_only)
            title = "-- READ ONLY " + title.substr(3);
        const std::string context = stats.status(model.context_window);
        const std::string price = stats.price(model);
        const std::string status = (context.empty() ? "" : context + " | ") +
            (price.empty() ? "" : price + " | ") + (stream ? "stream" : "buffered") +
            (access ? std::string(" | tools: on | reads: ") + access->grants.status() : " | tools: off") +
            " | " + workspace_;
        Editor editor(history_, access ? &access->project : 0);
        editor.restore(draft_);
        draft_.clear();
        while (enabled_) {
            Editor::Action result;
            {
                EditingMode mode;
                if (!mode.active()) {
                    enabled_ = color_ = false;
                    break;
                }
                result = edit(editor, color_, title, status, guide_);
            }
            if (stopping && stopping != SIGTSTP) {
                raise(stopping);
                return false;
            }
            if (result == Editor::suspend || stopping == SIGTSTP) {
                raise(SIGSTOP);
                continue;
            }
            if (result == Editor::quit)
                return false;
            line = editor.text();
            if (!line.empty()) {
                if (history_.empty() || history_.back() != line)
                    history_.push_back(line);
                if (history_.size() > 64)
                    history_.erase(history_.begin());
                std::cout << style(color_, cyan, "You  ") << editor.display() << "\n\n" << std::flush;
            }
            return true;
        }
    }
    for (;;) {
        std::cout << "> " << std::flush;
        if (!std::getline(std::cin, line))
            return false;
        // Linux canonical input can silently discard everything after byte
        // 4095. At that boundary even an exact fit cannot be distinguished.
        if (line.size() >= 4095) {
            error("Plain terminal line may be truncated; prompt not sent. Use fewer than 4095 bytes, the inline editor or a UTF-8 pipe.");
            continue;
        }
        try {
            line = prompt_utf8(line, true);
            return true;
        } catch (const std::runtime_error&) {
            error("Invalid or oversized terminal input; prompt not sent. Check --check-terminal.");
        }
    }
}

} // namespace pi98
