#include "pi98.hpp"
#include "local.hpp"
#include "skills.hpp"
#include "tools.hpp"
#include "terminal.hpp"
#include "sessions.hpp"

#include <cstdlib>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <unistd.h>

#ifndef PI98_VERSION
#define PI98_VERSION "0.7.0"
#endif

namespace {

struct Options {
    Options() : stream(true), plain(false), thinking(false), usage(false), auto_compact(true),
                sessions(true), resume(false) {}
    bool stream, plain, thinking, usage, auto_compact, sessions, resume;
};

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

void print_fragment(const std::string& text, std::ostream& out = std::cout)
{
    std::string clean;
    clean.reserve(text.size());
    for (std::string::size_type i = 0; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == 0xc2 && i + 1 < text.size()) {
            const unsigned char next = static_cast<unsigned char>(text[i + 1]);
            if (next >= 0x80 && next <= 0x9f) {
                ++i;
                continue; // UTF-8 encoded terminal control characters.
            }
        }
        if (c == '\n' || c == '\t' || (c >= 32 && c != 127))
            clean += text[i];
    }
    out << clean;
}

class TerminalText : public pi98::TextSink {
public:
    TerminalText(const pi98::Terminal* ui, bool show) :
        ui_(ui), show_(show), thinking_(false), started_(false), ticks_(0) {}
    ~TerminalText() { end_message(); }
    virtual void waiting()
    {
        if (ui_ && ui_->enabled() && !started_ && !thinking_)
            std::cout << '\r' << "|/-\\"[ticks_++ % 4] << " Waiting" << std::flush;
    }
    virtual void thinking(const std::string& text)
    {
        if (!show_ || started_)
            return;
        pi98::validate_text(text, 4UL * 1024UL * 1024UL);
        stop_waiting();
        if (!thinking_)
            std::cerr << "Thinking:\n";
        thinking_ = true;
        print_fragment(text, std::cerr);
    }
    virtual void end_message()
    {
        stop_waiting();
        end_thinking();
        if (started_)
            std::cout << '\n' << std::flush;
        started_ = false;
    }
    virtual void delta(const std::string& text)
    {
        stop_waiting();
        end_thinking();
        if (!started_ && ui_)
            ui_->assistant();
        started_ = true;
        print_fragment(text);
        std::cout.flush();
    }
private:
    void end_thinking()
    {
        if (thinking_)
            std::cerr << '\n';
        thinking_ = false;
    }
    void stop_waiting()
    {
        if (ticks_)
            std::cout << "\r\033[K" << std::flush;
        ticks_ = 0;
    }
    const pi98::Terminal* ui_;
    bool show_, thinking_, started_;
    unsigned int ticks_;
};

void answer(const pi98::Model& model, pi98::Conversation& conversation, const Options& options,
            pi98::ToolAccess* access, const pi98::Skills* automatic, pi98::Skill& active, const pi98::Terminal* ui = 0)
{
    TerminalText output(ui, options.thinking);
    pi98::UsageStats* stats = ui || options.usage ? &conversation.stats : 0;
    const std::string reply = pi98::run_turn(model, conversation.history, access, automatic, &active,
                                             options.stream, output, stats);
    if (!options.stream) {
        if (ui)
            ui->assistant();
        print_fragment(reply);
        std::cout << '\n';
    }
    if (options.usage)
        std::cerr << conversation.stats.report(model.context_window) << '\n';
}

std::string use_skill(const pi98::Skill& skill, const std::string& request)
{
    std::cerr << "pi98: sending skill " << skill.name << " from " << pi98::preview_line(skill.path) << '\n';
    return pi98::skill_prompt(skill, request);
}

void warn_plain_http(const pi98::Model& model)
{
    if (model.remote_http)
        std::cerr << "pi98: warning: plain HTTP exposes credentials, prompts, and tool results to the network\n";
}

std::string model_label(const std::string& provider, const std::string& id)
{
    return pi98::preview_line(provider) + " " + pi98::preview_line(id);
}

void model_command(const std::string& args, const std::string& dir, pi98::Model& current,
                   pi98::Conversation& conversation, pi98::Skill& active, pi98::ToolAccess* access,
                   pi98::Terminal& ui, pi98::Sessions& sessions)
{
    std::istringstream tokens(args);
    std::string first, second, extra;
    if (!(tokens >> first)) {
        const std::vector<pi98::ModelChoice> choices = pi98::configured_models(dir);
        std::cout << "Current model: " << model_label(current.provider, current.id) << '\n';
        if (choices.empty())
            std::cout << "No explicit models found in models.json.\n";
        else
            std::cout << "Configured models (provider and ID):\n";
        for (std::vector<pi98::ModelChoice>::const_iterator it = choices.begin(); it != choices.end(); ++it) {
            const bool selected = it->provider == current.provider && it->id == current.id;
            std::cout << (selected ? "  * " : "    ") << model_label(it->provider, it->id) << '\n';
        }
        std::cout << "Usage: /model <id> or /model <provider> <id>\n";
        return;
    }
    const bool explicit_provider = static_cast<bool>(tokens >> second);
    if (explicit_provider && tokens >> extra)
        throw std::runtime_error("Usage: /model <id> or /model <provider> <id>");
    const pi98::Model next = explicit_provider ? pi98::load_model(dir, first, second) :
                                              pi98::load_model(dir, current.provider, first);
    const bool same_route = next.provider == current.provider && next.url == current.url && next.headers == current.headers;
    current = next;
    conversation.stats = pi98::UsageStats();
    ui.clear_history();
    if (access && access->allow_reads) {
        access->allow_reads = false;
        std::cerr << "pi98: workspace read permission reset\n";
    }
    if (!same_route) {
        if (access)
            access->project.reset();
        sessions.detach();
        conversation = pi98::Conversation();
        active = pi98::Skill();
    }
    std::cout << "Selected model: " << model_label(current.provider, current.id) << '\n';
    std::cout << (same_route ? "Conversation kept.\n" :
                  "Conversation and active skill cleared because the provider, endpoint, or headers changed.\n");
    warn_plain_http(current);
}

void chat(pi98::Model model, const std::string& dir, bool project_skills,
          Options options, pi98::ToolAccess* access, const pi98::Skills* automatic)
{
    pi98::Conversation conversation;
    picojson::array& history = conversation.history;
    pi98::Skill active;
    pi98::Terminal ui(options.plain);
    pi98::Sessions sessions(dir, options.sessions);
    if (options.resume)
        sessions.resume(model, "", conversation);
    ui.welcome(PI98_VERSION);
    if (options.sessions)
        std::cerr << "pi98: local chat snapshots on (use --no-session to disable)\n";
    std::string line;
    while (ui.prompt(model, options.stream, access, conversation.stats, line)) {
        if (line == "/compact on" || line == "/compact off") {
            options.auto_compact = line == "/compact on";
            std::cout << "Automatic compaction: " << (options.auto_compact ? "on" : "off") << '\n';
            continue;
        }
        if (line == "/usage") {
            std::cout << conversation.stats.report(model.context_window) << '\n';
            continue;
        }
        if (line == "/thinking" || line.compare(0, 10, "/thinking ") == 0) {
            if (line == "/thinking on" || line == "/thinking off")
                options.thinking = line == "/thinking on";
            else if (line != "/thinking") {
                ui.error("Usage: /thinking [on|off]");
                continue;
            }
            std::cout << "Thinking display: " << (options.thinking ? "on" : "off") << " (provider output only)\n";
            continue;
        }
        if (line == "/help") {
            ui.help();
            continue;
        }
        if (line == "/git") {
            try {
                if (!access || !access->project.git)
                    throw std::runtime_error("Project Git status disabled");
                access->project.status.clear();
                access->project.status = pi98::git_status();
                std::cout << pi98::branch_label() << ' ' << access->project.status << '\n';
            } catch (const std::runtime_error& error) {
                ui.error(error.what());
            }
            continue;
        }
        if (line == "/tools") {
            pi98::show_tools(access, automatic, active);
            continue;
        }
        if (line == "/quit")
            break;
        if (line == "/resume" || line.compare(0, 8, "/resume ") == 0) {
            try {
                if (line == "/resume") {
                    sessions.list(model);
                    continue;
                }
                if (line.size() == 8)
                    throw std::runtime_error("Usage: /resume <id>");
                sessions.resume(model, line.substr(8), conversation);
                ui.clear_history();
                active = pi98::Skill();
                if (access) {
                    access->allow_reads = false;
                    access->project.reset();
                }
            } catch (const std::runtime_error& error) {
                ui.error(error.what());
            }
            continue;
        }
        if (line == "/clear" || line == "/new") {
            sessions.detach();
            ui.clear_history();
            if (access) {
                access->allow_reads = false;
                access->project.reset();
            }
            conversation = pi98::Conversation();
            active = pi98::Skill();
            continue;
        }
        if (line.empty())
            continue;
        if (line == "/model" || line.compare(0, 7, "/model ") == 0 || line.compare(0, 7, "/model\t") == 0) {
            try {
                model_command(line.substr(6), dir, model, conversation, active, access, ui, sessions);
            } catch (const std::runtime_error& error) {
                ui.error(std::string(error.what()) + " (model unchanged)");
            }
            continue;
        }
        try {
            if (line == "/compact") {
                conversation.compact(model, options.stream, false);
                sessions.save(model, conversation);
                continue;
            }
            if (options.auto_compact && line != "/skills" && conversation.needs_compaction(model.context_window))
                conversation.compact(model, options.stream, true);
        } catch (const std::runtime_error& error) {
            ui.error(std::string(error.what()) + " (compaction failed; history unchanged, prompt not sent)");
            if (line != "/compact") {
                options.auto_compact = false;
                std::cerr << "Automatic compaction paused. Use /compact on to enable it again.\n";
            }
            continue;
        }
        const std::size_t before = history.size();
        const pi98::Skill previous_skill = active;
        const bool decided = access && access->project.decided;
        try {
            if (line == "/skills") {
                pi98::list_skills(pi98::discover_skills(dir, project_skills));
                continue;
            }
            if (conversation.turns() >= 32)
                throw std::runtime_error("Conversation limit reached; use /compact or /clear");
            const std::string original = line;
            if (line.compare(0, 7, "/skill:") == 0) {
                const std::size_t space = line.find_first_of(" \t", 7);
                const std::string name = line.substr(7, space - 7);
                const pi98::Skills skills = pi98::discover_skills(dir, project_skills);
                active = pi98::load_named_skill(skills, name);
                line = space == std::string::npos ? "" : line.substr(space + 1);
            }
            if (access) {
                line = access->project.expand(line, access->allow_reads);
                access->project.status.clear();
            }
            if (original.compare(0, 7, "/skill:") == 0)
                line = use_skill(active, line);
            history.push_back(pi98::message("user", line));
            if (access)
                access->color = ui.color();
            answer(model, conversation, options, access, automatic, active, &ui);
            conversation.prompts.push_back(original);
            sessions.save(model, conversation);
        } catch (const std::runtime_error& error) {
            if (access && history.size() > before + 1)
                std::cerr << "pi98: earlier approved actions were not rolled back\n";
            history.resize(before);
            active = previous_skill;
            if (access)
                access->project.decided = decided;
            ui.error(error.what());
        }
    }
}

} // namespace

int main(int argc, char* argv[])
{
    if (argc == 2 && (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) {
        pi98::print_help();
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "--version") {
        std::cout << "pi98 " << PI98_VERSION << '\n';
        return 0;
    }
    std::string dir, provider, model, prompt, skill_path;
    pi98::ToolAccess permissions;
    bool check = false;
    Options options;
    bool show_skills = false;
    bool project_skills = false;
    bool project = true;
    bool force_tools = false;
    bool no_tools = false;
    bool force_stream = false;
    bool no_stream = false;
    bool auto_skills = false;
    bool positional = false;
    bool has_prompt = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (!positional && arg == "--") {
            positional = true;
        } else if (!positional && (arg == "-c" || arg == "--continue")) {
            options.resume = true;
        } else if (!positional && arg == "--no-session") {
            options.sessions = false;
        } else if (!positional && arg == "--plain") {
            options.plain = true;
        } else if (!positional && arg == "--show-thinking") {
            options.thinking = true;
        } else if (!positional && arg == "--usage") {
            options.usage = true;
        } else if (!positional && arg == "--no-auto-compact") {
            options.auto_compact = false;
        } else if (!positional && arg == "--check-config") {
            check = true;
        } else if (!positional && arg == "--list-skills") {
            show_skills = true;
        } else if (!positional && arg == "--no-project") {
            project = false;
        } else if (!positional && arg == "--project-skills") {
            project_skills = true;
        } else if (!positional && arg == "--max-tool-calls") {
            const std::string number = i + 1 < argc ? argv[++i] : "";
            std::istringstream input(number);
            if (number.find_first_not_of("0123456789") != std::string::npos || !(input >> permissions.limit) ||
                permissions.limit < 1 || permissions.limit > pi98::max_tool_calls) {
                std::cerr << "pi98: --max-tool-calls requires an integer from 1 to 64\n";
                return 2;
            }
        } else if (!positional && arg == "--tools") {
            force_tools = true;
        } else if (!positional && arg == "--no-tools") {
            no_tools = true;
        } else if (!positional && arg == "--stream") {
            force_stream = true;
        } else if (!positional && arg == "--no-stream") {
            no_stream = true;
        } else if (!positional && arg == "--auto-skills") {
            auto_skills = true;
        } else if (!positional && (arg == "--agent-dir" || arg == "--provider" || arg == "--model" || arg == "--skill")) {
            if (++i == argc || !*argv[i]) {
                std::cerr << "pi98: option requires a value; see --help\n";
                return 2;
            }
            if (arg == "--agent-dir")
                dir = argv[i];
            else if (arg == "--provider")
                provider = argv[i];
            else if (arg == "--model")
                model = argv[i];
            else
                skill_path = argv[i];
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
    if ((check || show_skills) && (has_prompt || !skill_path.empty() || (check && show_skills))) {
        std::cerr << "pi98: incompatible inspection options; see --help\n";
        return 2;
    }
    const bool terminal = isatty(STDIN_FILENO);
    if (options.resume && (!terminal || !options.sessions || check || show_skills || has_prompt || !skill_path.empty())) {
        std::cerr << "pi98: --continue requires interactive chat with sessions enabled; see --help\n";
        return 2;
    }
    const bool tools = force_tools || (!no_tools && terminal && isatty(STDOUT_FILENO) && isatty(STDERR_FILENO));
    if ((force_tools && no_tools) || (force_stream && no_stream)) {
        std::cerr << "pi98: conflicting tool or stream options; see --help\n";
        return 2;
    }
    if (auto_skills && !tools) {
        std::cerr << "pi98: --auto-skills requires tools; see --help\n";
        return 2;
    }
    options.stream = !no_stream;
    try {
        if (dir.empty())
            dir = agent_dir();
        if (show_skills) {
            pi98::list_skills(pi98::discover_skills(dir, project_skills));
            return 0;
        }
        const pi98::Model selected = pi98::load_model(dir, provider, model);
        warn_plain_http(selected);
        if (check) {
            std::cout << "Configuration OK (openai-completions)\n";
            return 0;
        }
        if (tools && (!terminal || !isatty(STDERR_FILENO)))
            throw std::runtime_error("--tools requires terminal input and stderr for approvals");
        pi98::ToolAccess* access = tools ? &permissions : 0;
        if (access && project)
            access->project.configure(access->limit);
        if (tools)
            std::cerr << "pi98: workspace tools enabled for " << model_label(selected.provider, selected.id)
                      << " (use --no-tools for text only)\n";
        const pi98::Skills skills = auto_skills ? pi98::discover_skills(dir, project_skills) : pi98::Skills();
        const pi98::Skills* automatic = auto_skills ? &skills : 0;
        if (!has_prompt && terminal && skill_path.empty()) {
            chat(selected, dir, project_skills, options, access, automatic);
            return 0;
        }
        if (!has_prompt && !terminal) {
            char c;
            while (std::cin.get(c)) {
                prompt += c;
                if (prompt.size() > 1024UL * 1024UL)
                    throw std::runtime_error("Prompt exceeds 1 MiB");
            }
            if (std::cin.bad())
                throw std::runtime_error("Cannot read the prompt from stdin");
        }
        pi98::Skill active;
        if (access && (!prompt.empty() || !skill_path.empty()))
            prompt = access->project.expand(prompt, access->allow_reads);
        if (!skill_path.empty()) {
            active = pi98::load_skill(skill_path);
            prompt = use_skill(active, prompt);
        }
        if (prompt.empty())
            throw std::runtime_error("Provide a nonempty prompt");
        pi98::Conversation conversation;
        conversation.history.push_back(pi98::message("user", prompt));
        answer(selected, conversation, options, access, automatic, active);
    } catch (const pi98::RequestCancelled& error) {
        std::cerr << "pi98: " << error.what() << '\n';
        return 130;
    } catch (const std::runtime_error& error) {
        std::cerr << "pi98: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
