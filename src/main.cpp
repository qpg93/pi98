#include "pi98.hpp"

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <unistd.h>

#ifndef PI98_VERSION
#define PI98_VERSION "0.1.0-dev"
#endif

namespace {

void print_help()
{
    std::cout << "Usage: pi98 [--agent-dir DIR] [--provider ID] [--model ID] [--] [PROMPT...]\n"
              << "       pi98 [options] --check-config\n"
              << "       pi98 --help | --version\n"
              << "Read Pi's models.json and settings.json from ~/.pi/agent.\n"
              << "Without a prompt, start a terminal chat or read one prompt from stdin.\n";
}

std::string agent_dir()
{
    const char* override_dir = std::getenv("PI_CODING_AGENT_DIR");
    if (override_dir && *override_dir)
        return override_dir;
    const char* home = std::getenv("HOME");
    if (!home || !*home)
        throw std::runtime_error("HOME is unset; specify --agent-dir");
    return std::string(home) + "/.pi/agent";
}

picojson::value message(const std::string& role, const std::string& content)
{
    picojson::object item;
    item["role"] = picojson::value(role);
    item["content"] = picojson::value(content);
    return picojson::value(item);
}

void print_answer(const std::string& text)
{
    for (std::string::size_type i = 0; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == '\n' || c == '\t' || (c >= 32 && c != 127))
            std::cout.put(text[i]);
    }
    std::cout << '\n';
}

void chat(const pi98::Model& model)
{
    picojson::array history;
    std::cout << "Pi98 chat. Use /clear to reset and /quit to exit.\n";
    std::string line;
    while (std::cout << "> " << std::flush, std::getline(std::cin, line)) {
        if (line == "/quit")
            break;
        if (line == "/clear") {
            history.clear();
            continue;
        }
        if (line.empty())
            continue;
        if (history.size() >= 64) {
            std::cerr << "pi98: conversation limit reached; use /clear\n";
            continue;
        }
        history.push_back(message("user", line));
        try {
            const std::string answer = pi98::complete(model, history);
            history.push_back(message("assistant", answer));
            print_answer(answer);
        } catch (const std::runtime_error& error) {
            history.pop_back();
            std::cerr << "pi98: " << error.what() << '\n';
        }
    }
}

} // namespace

int main(int argc, char* argv[])
{
    if (argc == 2 && std::string(argv[1]) == "--help") {
        print_help();
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "--version") {
        std::cout << "pi98 " << PI98_VERSION << '\n';
        return 0;
    }
    std::string dir, provider, model, prompt;
    bool check = false;
    bool positional = false;
    bool has_prompt = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (!positional && arg == "--") {
            positional = true;
        } else if (!positional && arg == "--check-config") {
            check = true;
        } else if (!positional && (arg == "--agent-dir" || arg == "--provider" || arg == "--model")) {
            if (++i == argc || !*argv[i]) {
                std::cerr << "pi98: option requires a value; see --help\n";
                return 2;
            }
            if (arg == "--agent-dir")
                dir = argv[i];
            else if (arg == "--provider")
                provider = argv[i];
            else
                model = argv[i];
        } else if (!positional && !arg.empty() && arg[0] == '-') {
            std::cerr << "pi98: invalid arguments; see --help\n";
            return 2;
        } else {
            if (has_prompt)
                prompt += ' ';
            prompt += arg;
            has_prompt = true;
            positional = true;
        }
    }
    if (check && has_prompt) {
        std::cerr << "pi98: --check-config does not take a prompt; see --help\n";
        return 2;
    }
    try {
        const pi98::Model selected = pi98::load_model(dir.empty() ? agent_dir() : dir, provider, model);
        if (check) {
            std::cout << "Configuration OK (openai-completions)\n";
            return 0;
        }
        if (!has_prompt && isatty(STDIN_FILENO)) {
            chat(selected);
            return 0;
        }
        if (!has_prompt) {
            char c;
            while (std::cin.get(c)) {
                prompt += c;
                if (prompt.size() > 1024UL * 1024UL)
                    throw std::runtime_error("Prompt exceeds 1 MiB");
            }
            if (std::cin.bad())
                throw std::runtime_error("Cannot read the prompt from stdin");
        }
        if (prompt.empty())
            throw std::runtime_error("Provide a nonempty prompt");
        picojson::array messages;
        messages.push_back(message("user", prompt));
        print_answer(pi98::complete(selected, messages));
    } catch (const std::runtime_error& error) {
        std::cerr << "pi98: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
