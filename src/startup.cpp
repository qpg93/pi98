#include "startup.hpp"
#include "local.hpp"

#include <algorithm>
#include <iostream>
#include <sstream>
#include <sys/ioctl.h>
#include <unistd.h>

namespace pi98 {
namespace {

std::size_t columns()
{
    struct winsize size;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_col >= 20)
        return std::min<std::size_t>(size.ws_col - 1, 96);
    return 78;
}

std::string paint(bool color, const char* code, const std::string& text)
{
    return color ? code + text + "\033[0m" : text;
}

std::string clip(const std::string& text, std::size_t width)
{
    return text.size() > width ? text.substr(0, width - 3) + "..." : text;
}

std::string route(const Model& model)
{
    return preview_line(model.provider) + " / " + preview_line(model.id);
}

std::string tools(const ToolAccess* access)
{
    if (!access) return "tools off";
    if (access->read_only) return "read-only";
    return std::string("tools on, reads ") + access->grants.status();
}

std::string context(const Model& model)
{
    std::ostringstream out;
    out << "context " << budget(model.context_window) << (model.context_window ? "" : " local");
    return out.str();
}

} // namespace

Startup::Startup(const std::string& version, bool sessions, bool automatic) :
    version_("v" + version), sessions_(sessions), automatic_(automatic), scanned_(false) {}

void Startup::discover(const Skills* catalog, const std::string& dir, bool project)
{
    names_.clear();
    scanned_ = false;
    try {
        Skills local;
        if (!catalog) {
            local = discover_skills(dir, project);
            catalog = &local;
        }
        for (Skills::const_iterator i = catalog->begin(); i != catalog->end(); ++i)
            names_.push_back(i->first);
        scanned_ = true;
    } catch (const std::runtime_error&) {
        // Optional discovery must not turn a usable chat into a startup error.
        std::cerr << "pi98: skill discovery unavailable; use /skills for details\n";
    }
}

void Startup::welcome(const Model& model, const ToolAccess* access, bool editor, bool color, bool banner) const
{
    const std::size_t width = columns();
    const char* cyan = "\033[1;36m";
    const char* dim = "\033[2m";
    const std::string storage = sessions_ ? "sessions on (--no-session)" : "sessions off";
    const std::string policy = tools(access) + "  |  " + storage;
    if (!banner) {
        std::cerr << "pi98: " << policy << "  |  " << context(model) << '\n';
        return;
    }
    if (editor && width >= 64) {
        // Two ASCII cells per lit pixel keep the shape legible on tall CRT fonts.
        static const char* const pi[] = {
            "######   ##", "##   ##    ", "######   ##", "##       ##", "##       ##"
        };
        static const char* const digits[] = {
            " #####    ##### ", "##   ##  ##   ##", " ######   ##### ", "     ##  ##   ##", " #####    ##### "
        };
        const char* amber = "\033[1;33m";
        const std::string hints[] = {
            paint(color, cyan, "Pi98 " + version_), paint(color, dim, clip(route(model), width - 35)),
            "Enter send    Ctrl-J newline", "Esc pause     Ctrl-C cancel", "Ctrl-O more   /help commands"
        };
        std::cout << '\n';
        for (std::size_t i = 0; i < 5; ++i)
            std::cout << "  " << paint(color, cyan, pi[i]) << "  " << paint(color, amber, digits[i])
                      << "    " << hints[i] << '\n';
        std::cout << '\n';
    } else {
        std::cout << "[ Pi98 ] " << version_ << '\n' << clip(route(model), width) << '\n'
                  << "/help commands  /quit exit\n" << (editor ? "Ctrl-O resources" : "/startup resources") << '\n';
    }
    const std::string status = policy + "  |  " + context(model);
    if (status.size() + 2 <= width)
        std::cout << paint(color, dim, "  " + status) << '\n';
    else if (policy.size() + 2 <= width)
        std::cout << "  " << policy << "\n  " << context(model) << '\n';
    else
        std::cout << "  " << tools(access) << "\n  " << storage << "\n  " << context(model) << '\n';
    std::cout << '\n' << paint(color, "\033[1;32m", "  [Skills]") << '\n';
    if (names_.empty()) {
        std::cout << (scanned_ ? "    None found" : "    Not scanned");
    } else {
        std::string row;
        unsigned int rows = 1;
        for (std::size_t i = 0; i < names_.size(); ++i) {
            if (!row.empty() && row.size() + names_[i].size() + 6 > width) {
                std::cout << "    " << row << '\n';
                row.clear();
                if (++rows > 2) {
                    row = "+ more: /skills";
                    break;
                }
            }
            if (!row.empty()) row += ", ";
            row += clip(names_[i], width - 4);
        }
        std::cout << "    " << row;
    }
    std::cout << "\n\n" << std::flush;
}

std::vector<std::string> Startup::guide(const Model& model, const ToolAccess* access,
                                        const Skill& active, bool editor, bool compact) const
{
    std::vector<std::string> lines;
    lines.push_back(compact ? "[Resources]  Ctrl-O close  |  /startup full list" : "[Resources]  Pi98 " + version_);
    lines.push_back("  Model     " + route(model));
    std::ostringstream limits;
    limits << "  Budget    " << context(model) << "  |  output ";
    if (model.max_tokens) limits << model.max_tokens;
    else limits << "provider default";
    lines.push_back(limits.str());
    lines.push_back("  Access    " + tools(access) + (access ? "  |  /permissions" : ""));
    lines.push_back(std::string("  Sessions  ") + (sessions_ ? "local snapshots on  |  /resume, /new" : "off"));
    if (access) {
        const Project& p = access->project;
        lines.push_back(std::string("  Project   ") + (p.instructions ? "AGENTS.md opt-in" : "AGENTS.md off") +
                        (p.mentions ? "  |  @files on" : "  |  @files off") + (p.git ? "  |  /git" : ""));
    }
    std::ostringstream skills;
    skills << "  Skills    ";
    if (scanned_) skills << names_.size() << " discovered";
    else skills << "not scanned";
    skills << (automatic_ ? "  |  auto offered" : "  |  manual") << "  |  active: "
           << (active.name.empty() ? "none" : active.name);
    lines.push_back(skills.str());
    if (!compact)
        for (std::size_t i = 0; i < names_.size(); ++i)
            lines.push_back("            /skill:" + names_[i]);
    lines.push_back("[Shortcuts]");
    if (editor) {
        lines.push_back("  Enter send  |  Ctrl-J newline  |  Up/Down lines or history");
        lines.push_back("  Ctrl-R search  |  Tab/Shift-Tab choices  |  Ctrl-P expand paste");
        lines.push_back("  Esc pause request  |  Ctrl-C clear/cancel  |  Ctrl-D exit if empty");
        lines.push_back("  During a reply: Enter steer  |  Alt-Enter queue  |  /pause");
    }
    lines.push_back("  /help commands  |  /model switch  |  /usage tokens  |  /quit exit");
    return lines;
}

} // namespace pi98
