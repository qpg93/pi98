#include "skills.hpp"
#include "local.hpp"
#include "pi98.hpp"

#include <algorithm>
#include <cstdlib>
#include <dirent.h>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <sys/stat.h>
#include <vector>

namespace pi98 {
namespace {

std::string trim(const std::string& text)
{
    const std::size_t start = text.find_first_not_of(" \t\r\n");
    if (start == std::string::npos)
        return "";
    return text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1);
}

std::string scalar(const std::string& text)
{
    if (text.empty())
        return text;
    if (text[0] == '"' || text[0] == '\'') {
        const char quote = text[0];
        std::string value;
        for (std::size_t i = 1; i < text.size(); ++i) {
            if (quote == '"' && text[i] == '\\') {
                ++i;
                continue;
            }
            if (text[i] != quote) {
                value += text[i];
                continue;
            }
            if (quote == '\'' && i + 1 < text.size() && text[i + 1] == '\'') {
                value += '\'';
                ++i;
                continue;
            }
            const std::string tail = trim(text.substr(i + 1));
            if (!tail.empty() && tail[0] != '#')
                break;
            return quote == '"' ? parse_json(text.substr(0, i + 1), "quoted skill metadata").get<std::string>() : value;
        }
        throw std::runtime_error("Unterminated or unsupported quoted skill metadata");
    }
    if (text[0] == '!' || text[0] == '&' || text[0] == '*' || text[0] == '[' || text[0] == '{')
        throw std::runtime_error("Unsupported skill metadata scalar");
    for (std::size_t i = 1; i < text.size(); ++i) {
        if (text[i] == '#' && (text[i - 1] == ' ' || text[i - 1] == '\t'))
            return trim(text.substr(0, i));
    }
    return text;
}

std::string block(const std::vector<std::string>& lines, std::size_t& i, bool folded)
{
    const std::size_t start = i + 1;
    std::size_t indent = std::string::npos;
    while (i + 1 < lines.size()) {
        const std::size_t first = lines[i + 1].find_first_not_of(' ');
        if (first == 0)
            break;
        if (first != std::string::npos)
            indent = std::min(indent, first);
        ++i;
    }
    std::string result;
    for (std::size_t n = start; n <= i; ++n) {
        const std::string item = lines[n].size() > indent ? lines[n].substr(indent) : "";
        if (n != start)
            result += folded && !item.empty() && !trim(lines[n - 1]).empty() ? ' ' : '\n';
        result += item;
    }
    return trim(result);
}

bool valid_name(const std::string& name)
{
    return !name.empty() && name.size() <= 64 && name[0] != '-' && name[name.size() - 1] != '-' &&
           name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") == std::string::npos &&
           name.find("--") == std::string::npos;
}

Skill parse_skill(const std::string& path, const std::string& text)
{
    std::istringstream input(text);
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line[line.size() - 1] == '\r')
            line.erase(line.size() - 1);
        lines.push_back(line);
    }
    if (lines.empty() || (lines.front() != "---" && lines.front() != "\xef\xbb\xbf---"))
        throw std::runtime_error("Expected SKILL.md frontmatter");
    Skill skill;
    skill.manual_only = false;
    skill.path = path;
    std::map<std::string, std::string> fields;
    std::size_t i = 1;
    for (; i < lines.size() && lines[i] != "---"; ++i) {
        const std::string& item = lines[i];
        if (item.empty() || item[0] == '#' || item[0] == ' ')
            continue;
        const std::size_t colon = item.find(':');
        if (colon == std::string::npos)
            throw std::runtime_error("Invalid frontmatter mapping");
        const std::string key = trim(item.substr(0, colon));
        if (key != "name" && key != "description" && key != "disable-model-invocation")
            continue;
        if (fields.count(key))
            throw std::runtime_error("Duplicate skill metadata field");
        const std::string value = trim(item.substr(colon + 1));
        if (value == "|" || value == "|-" || value == "|+" || value == ">" || value == ">-" || value == ">+")
            fields[key] = block(lines, i, value[0] == '>');
        else
            fields[key] = scalar(value);
    }
    if (i == lines.size())
        throw std::runtime_error("Unclosed SKILL.md frontmatter");
    skill.name = fields["name"];
    skill.description = fields["description"];
    if (!valid_name(skill.name) || skill.description.empty() || skill.description.size() > 1024)
        throw std::runtime_error("A skill needs a valid name and a description of at most 1024 bytes");
    const std::string manual = fields["disable-model-invocation"];
    if (!manual.empty() && manual != "true" && manual != "false")
        throw std::runtime_error("disable-model-invocation must be true or false");
    skill.manual_only = manual == "true";
    for (++i; i < lines.size(); ++i)
        skill.instructions += lines[i] + '\n';
    if (trim(skill.instructions).empty())
        throw std::runtime_error("A skill must contain instructions");
    return skill;
}

void skill_warning(const std::string& path, const std::string& reason)
{
    std::cerr << "pi98: skill " << preview_line(path) << ": " << reason << '\n';
}

void add_skill(Skills& found, const std::string& path)
{
    try {
        Skill skill = load_skill(path);
        skill.instructions.clear();
        if (!found.insert(std::make_pair(skill.name, skill)).second)
            skill_warning(path, "duplicate name; keeping the first skill");
    } catch (const std::runtime_error& error) {
        skill_warning(path, error.what());
    }
}

void scan(Skills& found, const std::string& path, unsigned int depth, unsigned int& budget)
{
    if (depth > 8 || !budget)
        return;
    --budget;
    Fd dir(open_local(path, O_RDONLY | O_DIRECTORY));
    if (dir.get() < 0)
        return;
    struct stat info;
    if (fstatat(dir.get(), "SKILL.md", &info, AT_SYMLINK_NOFOLLOW) == 0) {
        if (S_ISREG(info.st_mode))
            add_skill(found, path + "/SKILL.md");
        return;
    }
    DIR* listing = fdopendir(dir.get());
    if (!listing)
        return;
    const int descriptor = dir.release();
    std::vector<std::string> children;
    for (struct dirent* entry = readdir(listing); entry; entry = readdir(listing)) {
        if (entry->d_name[0] == '.')
            continue;
        if (fstatat(descriptor, entry->d_name, &info, AT_SYMLINK_NOFOLLOW) == 0 && S_ISDIR(info.st_mode))
            children.push_back(entry->d_name);
        if (children.size() >= 512) {
            children.clear();
            skill_warning(path, "too many subdirectories; use an explicit skill path");
            break;
        }
    }
    closedir(listing);
    std::sort(children.begin(), children.end());
    for (std::size_t i = 0; i < children.size() && budget; ++i)
        scan(found, path + "/" + children[i], depth + 1, budget);
}

std::string configured_path(const std::string& path, const std::string& dir, const char* home)
{
    if (path.empty())
        return "";
    if (path[0] == '/')
        return path;
    if (path.compare(0, 2, "~/") == 0)
        return home && *home ? home + path.substr(1) : "";
    return dir + "/" + path;
}

} // namespace

Skill load_skill(const std::string& path)
{
    std::string file = path;
    Fd dir(open_local(path, O_RDONLY | O_DIRECTORY));
    if (dir.get() >= 0)
        file += "/SKILL.md";
    if (file.substr(file.find_last_of('/') + 1) != "SKILL.md")
        throw std::runtime_error("Specify a skill directory or SKILL.md");
    Fd descriptor(dir.get() >= 0 ? openat(dir.get(), "SKILL.md", O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW) :
                  open_local(file, O_RDONLY | O_NONBLOCK));
    return parse_skill(file, read_text(descriptor.get(), text_limit, false));
}

Skills discover_skills(const std::string& agent_dir, bool project)
{
    Skills found;
    unsigned int budget = 512;
    const char* home = std::getenv("HOME");
    const picojson::object settings = read_settings(agent_dir);
    const picojson::object::const_iterator entry = settings.find("skills");
    if (entry != settings.end()) {
        if (!entry->second.is<picojson::array>())
            throw std::runtime_error("settings.json skills must be an array of paths");
        const picojson::array& paths = entry->second.get<picojson::array>();
        for (std::size_t i = 0; i < paths.size() && budget; ++i) {
            if (!paths[i].is<std::string>())
                continue;
            const std::string path = configured_path(paths[i].get<std::string>(), agent_dir, home);
            if (path.empty())
                continue;
            if (path.substr(path.find_last_of('/') + 1) == "SKILL.md") {
                --budget;
                add_skill(found, path);
            } else {
                scan(found, path, 0, budget);
            }
        }
    }
    scan(found, agent_dir + "/skills", 0, budget);
    if (home && *home)
        scan(found, std::string(home) + "/.agents/skills", 0, budget);
    if (project) {
        scan(found, ".pi/skills", 0, budget);
        scan(found, ".agents/skills", 0, budget);
    }
    return found;
}

Skill load_named_skill(const Skills& skills, const std::string& name)
{
    const Skills::const_iterator it = skills.find(name);
    if (it == skills.end())
        throw std::runtime_error("Unknown skill; use /skills to list available skills");
    Skill loaded = load_skill(it->second.path);
    if (loaded.name != name)
        throw std::runtime_error("Skill name changed since discovery; list skills again");
    return loaded;
}

std::string skill_prompt(const Skill& skill, const std::string& request)
{
    return "Selected skill: " + skill.name + "\n\nSkill instructions:\n" + skill.instructions +
           "\nUser request:\n" + (request.empty() ? "Apply the selected skill." : request);
}

void list_skills(const Skills& skills)
{
    if (skills.empty()) {
        std::cout << "No skills found.\n";
        return;
    }
    for (Skills::const_iterator i = skills.begin(); i != skills.end(); ++i) {
        std::string description = i->second.description;
        std::replace(description.begin(), description.end(), '\n', ' ');
        std::cout << i->first << (i->second.manual_only ? " (manual only)" : "")
                  << " - " << preview_text(description) << '\n';
    }
}

} // namespace pi98
