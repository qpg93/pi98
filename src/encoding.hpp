#ifndef PI98_ENCODING_HPP
#define PI98_ENCODING_HPP

#include <string>

namespace pi98 {

void configure_encoding(const std::string& requested, bool ascii);
bool inline_encoding();
void check_terminal(bool plain);
void encoding_notice();
std::string prompt_utf8(const std::string& text, bool terminal);
std::string terminal_text(const std::string& text, int fd);

} // namespace pi98
#endif
