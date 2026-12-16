#include "encoding.hpp"
#include "local.hpp"
#include "terminal.hpp"

#include <cerrno>
#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <iconv.h>
#include <iostream>
#include <langinfo.h>
#include <stdexcept>
#include <sys/ioctl.h>
#include <unistd.h>

namespace pi98 {
namespace {

std::string codeset, encoding;
bool escape_output = false;

std::string canonical(const std::string& name)
{
    std::string key;
    for (std::size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (c != '-' && c != '_')
            key += static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
    }
    if (key == "UTF8") return "UTF-8";
    if (key == "CP936") return "GBK";
    if (key == "GBK" || key == "GB18030" || key == "GB2312") return key;
    return "";
}

// This consumes one complete scalar from an already validated UTF-8 string.
std::string escape_scalar(char*& p, std::size_t& left)
{
    const unsigned char lead = *p++;
    --left;
    if (lead < 128)
        return std::string(1, static_cast<char>(lead));
    const unsigned int count = lead < 224 ? 1 : lead < 240 ? 2 : 3;
    unsigned int scalar = lead & (0x3f >> count);
    for (unsigned int i = 0; i < count; ++i) {
        scalar = (scalar << 6) | (*p++ & 63);
        --left;
    }
    char buffer[16];
    std::sprintf(buffer, scalar < 65536 ? "\\u%04X" : "\\U%08X", scalar);
    return buffer;
}

class Converter {
public:
    Converter(const char* to, const char* from) : handle(iconv_open(to, from)) {}
    ~Converter() { if (valid()) iconv_close(handle); }
    bool valid() const { return handle != reinterpret_cast<iconv_t>(-1); }
    iconv_t handle;
private:
    Converter(const Converter&);
    Converter& operator=(const Converter&);
};

std::string convert(const std::string& text, bool output)
{
    const char* source = output ? "UTF-8" : encoding.c_str();
    const char* target = output ? (escape_output ? "ASCII" : encoding.c_str()) : "UTF-8";
    Converter codec(target, source);
    if (!codec.valid() && !output)
        throw std::runtime_error("Terminal conversion unavailable; use UTF-8 and --check-terminal");
    std::string data(text), result;
    char* cursor = &data[0];
    std::size_t left = data.size();
    while (left) {
        if (codec.valid()) {
            char buffer[4096];
            char* dest = buffer;
            std::size_t room = sizeof(buffer);
            const std::size_t status = iconv(codec.handle, &cursor, &left, &dest, &room);
            const int error = errno;
            result.append(buffer, sizeof(buffer) - room);
            if (status != static_cast<std::size_t>(-1) || error == E2BIG)
                continue;
            if (!output || error != EILSEQ || !left)
                throw std::runtime_error("Invalid terminal input; check the terminal encoding");
        }
        result += escape_scalar(cursor, left);
    }
    return result;
}

} // namespace

void configure_encoding(const std::string& requested, bool ascii)
{
    codeset = std::setlocale(LC_CTYPE, "") ? nl_langinfo(CODESET) : "unavailable";
    encoding = canonical(requested.empty() ? codeset : requested);
    if (!requested.empty() && encoding.empty())
        throw std::runtime_error("--terminal-encoding expects UTF-8, GBK, GB2312 or GB18030; see --help");
    escape_output = ascii || encoding.empty();
}

bool inline_encoding()
{
    return !escape_output && encoding == "UTF-8" && canonical(codeset) == "UTF-8";
}

void encoding_notice()
{
    if (!isatty(STDERR_FILENO) || (!isatty(STDIN_FILENO) && !isatty(STDOUT_FILENO)))
        return;
    if (escape_output)
        std::cerr << "pi98: ASCII terminal output; use --check-terminal to check encoding and locale\n";
    else if (encoding != "UTF-8")
        std::cerr << "pi98: " << encoding << " terminal conversion; plain mode, UTF-8 model and session data\n";
}

std::string prompt_utf8(const std::string& text, bool terminal)
{
    std::string result = text;
    if (!text.empty() && terminal && !encoding.empty() && encoding != "UTF-8")
        result = convert(text, false);
    validate_text(result, 1024UL * 1024UL);
    return result;
}

std::string terminal_text(const std::string& text, int fd)
{
    validate_text(text, 4UL * 1024UL * 1024UL);
    if (text.empty() || !isatty(fd) || (!escape_output && encoding == "UTF-8"))
        return text;
    return convert(text, true);
}

void check_terminal(bool plain)
{
    Terminal terminal(plain);
    const char* term = std::getenv("TERM");
    std::cout << "Terminal: " << (term ? preview_line(term) : "unset") << "\nLocale codeset: " << preview_line(codeset)
              << "\nTerminal input: " << (encoding.empty() ? "UTF-8 validation only" : encoding)
              << "\nTerminal output: " << (escape_output ? "ASCII escapes" : encoding)
              << "\nEditor: " << (terminal.enabled() ? "inline" : "plain")
              << "\nColor: " << (terminal.color() ? "on" : "off") << '\n';
    struct winsize size;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_col)
        std::cout << "Size: " << size.ws_col << " columns, " << size.ws_row << " rows\n";
    if (isatty(STDOUT_FILENO) && !escape_output)
        std::cout << "CJK width probe (U+4E2D twice; right edges should align):\n|1234|\n|"
                  << terminal_text("\xe4\xb8\xad\xe4\xb8\xad", STDOUT_FILENO) << "|\n";
    std::cout << "Check the terminal encoding menu and font manually. Prefer UTF-8.\n"
              << "Use --plain for cursor issues, --ascii for missing glyphs.\n";
}

} // namespace pi98
