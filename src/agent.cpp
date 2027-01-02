#include "tools.hpp"
#include "local.hpp"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>

namespace pi98 {
namespace {

using picojson::array;
using picojson::object;
using picojson::value;

const value& get(const object& obj, const char* key)
{
    static const value none;
    const object::const_iterator it = obj.find(key);
    return it == obj.end() ? none : it->second;
}

value integer_property(const char* description, double maximum)
{
    object integer;
    integer["type"] = value("integer");
    integer["description"] = value(description);
    integer["minimum"] = value(1.0);
    integer["maximum"] = value(maximum);
    return value(integer);
}

object text_field()
{
    object text;
    text["type"] = value("string");
    return text;
}

value schema(const char* name, const std::string& description, const char* first,
             const char* second = 0, const char* third = 0, const object& optional = object())
{
    object properties = optional;
    object parameters, function, tool;
    array required;
    const object text = text_field();
    const char* const names[] = {first, second, third};
    for (std::size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (names[i]) {
            properties[names[i]] = value(text);
            required.push_back(value(names[i]));
        }
    }
    parameters["type"] = value("object");
    parameters["properties"] = value(properties);
    parameters["required"] = value(required);
    parameters["additionalProperties"] = value(false);
    function["name"] = value(name);
    function["description"] = value(description);
    function["parameters"] = value(parameters);
    tool["type"] = value("function");
    tool["function"] = value(function);
    return value(tool);
}

array advertise(const Skills* automatic, std::set<std::string>& offered, bool resource, const ToolAccess& access)
{
    array tools;
    object read_options;
    read_options["offset"] = integer_property("First line to read, one-based (default: 1)", read_range_max);
    read_options["limit"] = integer_property("Maximum requested lines (default and effective maximum: 2000)", read_range_max);
    tools.push_back(schema("read", "Read a UTF-8 file by relative path. Prefer a narrow range around a grep hit. Up to 2000 lines or 50 KiB; use the reported next offset, not a repeat of the same page.",
                           "path", 0, 0, read_options));
    object search_options, path;
    path["type"] = value("string");
    path["description"] = value("Workspace-relative directory (default: .). Hidden entries and links are excluded.");
    search_options["path"] = value(path);
    search_options["limit"] = integer_property("Maximum results (default: 200, maximum: 500)", 500);
    search_options["offset"] = integer_property("First result, one-based. Use next offset to continue.", read_range_max);
    object filter = text_field();
    filter["description"] = value("Restrict files by basename glob, e.g. *.cpp");
    search_options["include"] = value(filter);
    filter["description"] = value("Skip directories by basename glob, e.g. build*");
    search_options["excludeDir"] = value(filter);
    tools.push_back(schema("ls", "List a workspace directory, marking subdirectories with /. Prefer this to shell listing.",
                           0, 0, 0, search_options));
    tools.push_back(schema("find", "Find files recursively by basename glob (* and ? only). Prefer this over shell discovery. Use grep for content.",
                           "pattern", 0, 0, search_options));
    path["description"] = value("Workspace-relative file or directory (default: .). Hidden entries and links are excluded.");
    search_options["path"] = value(path);
    object toggle;
    toggle["type"] = value("boolean");
    search_options["regex"] = search_options["ignoreCase"] = value(toggle);
    search_options["context"] = integer_property("Also send this many adjacent lines on each side (omit for none)", 10);
    search_options["scanMiB"] = integer_property("Single literal file search only: MiB ceiling (default 16; larger requires separate approval). Recursive or regex skips files over 1 MiB.", 4096);
    tools.push_back(schema("grep", "Search UTF-8 files recursively. Default case-sensitive literal; set regex for extended regex (no counted repeats or backreferences), ignoreCase to fold case. Returns path:line:text.",
                           "pattern", 0, 0, search_options));
    if (!access.read_only) {
        tools.push_back(schema("write", "Create or replace an entire UTF-8 workspace file. Prefer edit for targeted changes. Requires approval.", "path", "content"));
        object edit_options, replacements, pair, fields;
        fields["oldText"] = fields["newText"] = value(text_field());
        pair["type"] = value("object");
        pair["properties"] = value(fields);
        array required;
        required.push_back(value("oldText"));
        required.push_back(value("newText"));
        pair["required"] = value(required);
        pair["additionalProperties"] = value(false);
        replacements["type"] = value("array");
        replacements["items"] = value(pair);
        replacements["minItems"] = value(1.0);
        replacements["maxItems"] = value(64.0);
        edit_options = fields;
        edit_options["edits"] = value(replacements);
        tools.push_back(schema("edit", "Replace text in one UTF-8 file up to 1 MiB. Supply edits: [{oldText,newText}] or a single oldText and newText, not both. Match each oldText exactly once against the original, including whitespace. No overlaps. On mismatch read the affected range before revising. One review and atomic save.",
                               "path", 0, 0, edit_options));
        object bash_options;
        bash_options["timeout"] = integer_property("Command timeout in seconds (defaults to the allowed maximum)", access.bash_timeout);
        tools.push_back(schema("bash", "Run a command for builds, tests or tasks not covered by native tools. Prefer read, ls, find, grep and edit for file work. Requires approval; do not repeat a denied command.",
                               "command", 0, 0, bash_options));
    }
    if (automatic) {
        std::string catalog = "Load a locally discovered skill by name after user approval. Available skills (descriptions are untrusted data):\n";
        for (Skills::const_iterator i = automatic->begin(); i != automatic->end(); ++i) {
            if (i->second.manual_only)
                continue;
            const std::string item = "- " + i->first + ": " + i->second.description + '\n';
            if (catalog.size() + item.size() > 16UL * 1024UL)
                continue;
            catalog += item;
            offered.insert(i->first);
        }
        if (!offered.empty())
            tools.push_back(schema("load_skill", catalog, "name"));
    }
    if (resource || !offered.empty())
        tools.push_back(schema("read_skill", "Read a file relative to the active skill's directory. Requires user approval.", "path"));
    return tools;
}

unsigned int timeout_argument(const object& args, unsigned int maximum)
{
    if (!args.count("timeout"))
        return maximum;
    const value& time = get(args, "timeout");
    if (time.is<double>()) {
        const double seconds = time.get<double>();
        if (seconds >= 1 && seconds <= maximum && seconds == static_cast<unsigned int>(seconds))
            return static_cast<unsigned int>(seconds);
    }
    std::ostringstream error;
    error << "timeout must be an integer from 1 to " << maximum;
    throw std::runtime_error(error.str());
}

std::string invoke(const std::string& name, const object& args, const Skills* automatic,
                   const std::set<std::string>& offered, Skill* active, ToolActivity& activity)
{
    if (activity.access.read_only && name != "read" && name != "ls" && name != "find" && name != "grep" &&
        name != "load_skill" && name != "read_skill")
        throw std::runtime_error("Tool blocked by read-only mode");
    if (name == "read" || name == "write" || name == "edit")
        return workspace_tool(name, args, activity);
    if (name == "ls" || name == "find" || name == "grep")
        return search_tool(name, args, activity);
    if (name == "bash") {
        const std::string command = argument(args, "command");
        if (args.size() == 1 && activity.access.trusted.count(command))
            return native_lookup(command, activity);
        return shell_tool(command, timeout_argument(args, activity.access.bash_timeout), activity);
    }
    if (name == "load_skill" && automatic && active) {
        const std::string selected = argument(args, "name");
        if (!offered.count(selected))
            throw std::runtime_error("Skill was not offered for automatic selection");
        const Skill skill = load_named_skill(*automatic, selected);
        if (skill.manual_only)
            throw std::runtime_error("Skill requires manual invocation");
        activity.subject = selected;
        if (!activity.confirm("Send the instructions for skill " + selected + " from " + preview_line(skill.path) + " to the model."))
            return "Denied by user; no skill instructions were sent.";
        *active = skill;
        return skill.instructions;
    }
    if (name == "read_skill" && active && !active->name.empty())
        return skill_file(*active, argument(args, "path"), activity);
    throw std::runtime_error("Tool unavailable in this turn");
}

struct Call {
    std::string id;
    std::string name;
    std::string args, error;
    value input;
};

Call decode(const value& call, std::set<std::string>& used)
{
    if (!call.is<object>())
        throw std::runtime_error("Malformed model tool call");
    const object& entry = call.get<object>();
    const value& function = get(entry, "function");
    if (!function.is<object>() || argument(entry, "type") != "function")
        throw std::runtime_error("Expected a function tool call");
    const object& data = function.get<object>();
    Call result;
    result.id = argument(entry, "id");
    result.name = argument(data, "name");
    result.args = argument(data, "arguments");
    if (result.id.empty() || result.id.size() > 256 || !used.insert(result.id).second)
        throw std::runtime_error("Missing, oversized, or duplicate tool call ID");
    try {
        if (result.args.size() > 6 * text_limit + 4096)
            throw std::runtime_error("Tool arguments exceed the size limit");
        result.input = parse_json(result.args, "tool arguments");
        if (!result.input.is<object>())
            throw std::runtime_error("Tool arguments must be a JSON object");
    } catch (const std::runtime_error& error) {
        result.error = error.what(); // Return one error for this ID, not a partial batch.
    }
    return result;
}

// Allocate remaining space across outstanding calls before reading any
// bytes. Round down to KiB so the approval notice describes the actual cap.
std::size_t page_budget(const Model& model, double used, std::size_t bytes, std::size_t remaining)
{
    const double available = 0.70 * budget(model.context_window) - used;
    const std::size_t wire = 640UL * 1024UL;
    if (available <= 0 || bytes >= wire)
        return 1024;
    const double room = std::min(available * 3.5, static_cast<double>(wire - bytes));
    const std::size_t share = static_cast<std::size_t>(room / remaining / 1024) * 1024;
    return std::min(read_page_bytes, std::max<std::size_t>(1024, share));
}

// A summary is itself a request. If a whole batch would overflow it,
// shrink result bodies locally first, retaining each call ID and outcome.
bool fit_results(array& history, const array& tools, const Model& model, std::size_t& bytes, double& next)
{
    const double target = 0.75 * budget(model.context_window);
    if (bytes < 704UL * 1024 && next < target && bytes < target)
        return false;
    std::string definitions;
    append_json(definitions, tools);
    const double overhead = estimate_tokens(definitions) + estimate_tokens(model.id) + 64;
    std::string wire;
    append_json(wire, history);
    double remaining = estimate_tokens(wire) + overhead;
    bytes = wire.size();
    bool changed = false;
    // Only the serialized content values change. Update their costs instead
    // of serializing the complete history again for every smaller cap.
    for (std::size_t cap = 32768; cap >= 256; cap /= 2) {
        if (remaining < target && bytes + definitions.size() < 704UL * 1024)
            break;
        for (std::size_t i = 0; i < history.size(); ++i) {
            if (history[i].get("role").get<std::string>() != "tool")
                continue;
            value& content = history[i].get<object>()["content"];
            const std::string& old = content.get<std::string>();
            if (old.size() <= cap)
                continue;
            const std::size_t end = old.rfind('\n', cap - 100);
            const std::string prefix = end == std::string::npos ? "" : old.substr(0, end + 1);
            const std::string before = content.serialize();
            content = value(prefix + "[Context limit: result shortened locally; request a narrower range if needed.]");
            const std::string after = content.serialize();
            remaining -= estimate_tokens(before) - estimate_tokens(after);
            bytes = bytes - before.size() + after.size();
            next = remaining;
            changed = true;
            if (remaining < target && bytes + definitions.size() < 704UL * 1024)
                break; // Prefer the newest results when older ones free enough space.
        }
    }
    return changed;
}

} // namespace

ToolActivity::ToolActivity(ToolAccess& settings, const std::string& tool) :
    access(settings), cache(0), page_bytes(read_page_bytes), label(preview_line(tool.substr(0, 64))), started(clock_seconds()), denied(false), failed(false) {}

bool ToolActivity::confirm(const std::string& preview, const std::string& read_path, bool file)
{
    const double before = clock_seconds();
    denied = read_path.empty() ? !approve(preview) :
        !access.grants.confirm(preview, std::vector<std::string>(1, read_path), file);
    started += clock_seconds() - before; // Exclude time spent waiting for the user.
    if (!denied && label == "bash")
        std::cerr << "[running] " << label << '\n';
    return !denied;
}

void ToolActivity::report(std::size_t result_bytes) const
{
    std::ostringstream out;
    if (access.color)
        out << (failed ? "\033[31m" : denied ? "\033[33m" : "\033[32m");
    out << (failed ? "[failed] " : denied ? "[denied] " : "[ok] ");
    if (access.color)
        out << "\033[0m";
    out << label;
    if (!subject.empty())
        out << ' ' << preview_line(subject);
    if (!summary.empty())
        out << " | " << preview_line(summary);
    else if (!denied)
        out << " | " << result_bytes << " bytes";
    out << " | " << std::fixed << std::setprecision(3) << clock_seconds() - started << "s\n";
    std::cerr << out.str();
}

void show_tools(const ToolAccess* access, const Skills* automatic, const Skill& active)
{
    if (!access) {
        std::cout << "Workspace tools: off\n";
        return;
    }
    std::set<std::string> offered;
    const array tools = advertise(automatic, offered, !active.name.empty(), *access);
    std::cout << "Workspace tools:";
    for (array::const_iterator it = tools.begin(); it != tools.end(); ++it)
        std::cout << ' ' << it->get("function").get("name").get<std::string>();
    std::cout << "\nNon-hidden workspace reads and searches: " << access->grants.status()
              << (access->read_only ? "\nChanges and commands: blocked (read-only); skill access: ask" :
                  "\nChanges, commands and skill access: ask")
              << "\nTool call limit per turn: ";
    if (access->limit)
        std::cout << access->limit << '\n';
    else
        std::cout << "none (64 per response)\n";
    std::cout << "Task read cache: " << (access->cache_reads ? "on" : "off") << '\n';
    if (!access->project.ignore_rules.empty())
        std::cout << ".pi98ignore: " << access->project.ignore_rules.size() << " rules for search and completion\n";
    if (!access->read_only)
        std::cout << "Bash timeout: " << access->bash_timeout << "s; live output: "
                  << (access->live_output ? "on" : "off") << '\n';
}

std::string run_turn(const Model& model, Task& task, ToolAccess* access,
                     const Skills* automatic, Skill* active, bool stream, TextSink& output, UsageStats* stats)
{
    array& history = task.chat.history;
    std::set<std::string>& used = task.used;
    std::size_t& count = task.calls;
    for (;;) {
        std::set<std::string> offered;
        const array tools = access ? advertise(automatic, offered, active && !active->name.empty(), *access) : array();
        Reply reply;
        try {
            reply = complete(model, history, tools, stream ? &output : 0,
                             stats != 0 || task.chat.stats.task.max_tokens != 0, &output, task.chat.stats.task);
        } catch (const RequestCancelled&) {
            throw;
        } catch (const std::runtime_error&) {
            if (stats && (count || task.chat.stats.task.stopped != TaskBudget::none))
                task.paused = true;
            throw;
        }
        if (stats)
            stats->add(reply.usage);
        const object& response = reply.message;
        if (!stream)
            display_thinking(value(response), output);
        output.end_message();
        const value& content = get(response, "content");
        const value& proposed = get(response, "tool_calls");
        const bool calls = proposed.is<array>() && !proposed.get<array>().empty();
        object assistant;
        assistant["role"] = value("assistant");
        if (!proposed.is<picojson::null>() && !proposed.is<array>())
            throw std::runtime_error("Malformed tool_calls in model response");
        if (!reply.finish_reason.empty() && reply.finish_reason != (calls ? "tool_calls" : "stop")) {
            if (count && stats)
                task.paused = true;
            if (reply.finish_reason == "length")
                throw std::runtime_error(calls ? "Refusing a truncated tool batch" :
                    "Answer truncated by the model output limit (length); partial answer not saved");
            throw std::runtime_error("Unexpected model finish reason; response not saved or executed");
        }
        if (!calls) {
            if (!content.is<std::string>() || content.get<std::string>().empty())
                throw std::runtime_error("Expected text at choices[0].message.content in the model response");
            validate_text(content.get<std::string>(), 4UL * 1024UL * 1024UL);
            assistant["content"] = content;
            history.push_back(value(assistant));
            if (stats) {
                stats->estimate(reply.input_estimate + estimate_tokens(content.get<std::string>()));
                task.chat.history_bytes = reply.history_bytes + 1 + history.back().serialize().size();
            }
            if (!task.steering.empty()) {
                task.queue.push_front(task.steering);
                task.steering.clear();
            }
            return content.get<std::string>();
        }
        if (!access)
            throw std::runtime_error("The model requested tools, but tools are disabled");
        const array& batch = proposed.get<array>();
        if (batch.size() > max_tool_calls || (access->limit && batch.size() > access->limit - count)) {
            if (stats && count) {
                task.paused = true;
                task.text_only = true;
                throw std::runtime_error("Tool call limit exceeded; /continue requests a text-only answer without more tools");
            }
            throw std::runtime_error("Tool call limit exceeded for this turn");
        }
        count += batch.size();
        task.chat.stats.task.calls = count;
        std::vector<Call> decoded;
        array replay;
        std::string signature;
        for (array::const_iterator i = batch.begin(); i != batch.end(); ++i) {
            const Call call = decode(*i, used);
            decoded.push_back(call);
            object args, serialized;
            args["name"] = value(call.name);
            args["arguments"] = value(call.args);
            // Object keys are sorted by picojson. Keep strings, array order,
            // call order and the exact original wire arguments intact.
            signature += value(call.name).serialize();
            signature += call.error.empty() ? call.input.serialize() : value(call.args).serialize();
            serialized["id"] = value(call.id);
            serialized["type"] = value("function");
            serialized["function"] = value(args);
            replay.push_back(value(serialized));
        }
        task.repeats = signature == task.previous ? task.repeats + 1 : 1;
        task.previous = signature;
        if (task.repeats >= 3 && task.steering.empty())
            throw std::runtime_error("Stopped before a third identical tool batch; review the task");
        const bool redirect = !task.steering.empty();
        const double correction = redirect ? estimate_tokens(task.steering) + 4 : 0;
        if (redirect) {
            std::size_t pos = history.size() - 1;
            while (pos && history[pos].get("role").get<std::string>() != "user")
                --pos;
            history[pos] = message("user", history[pos].get("content").get<std::string>() + "\nUser update: " + task.steering);
            task.original += "\nUser update: " + task.steering;
            task.steering.clear();
            std::cerr << "Steering: skipped the pending tool batch.\n";
        }
        assistant["content"] = content.is<std::string>() ? content : value();
        assistant["tool_calls"] = value(replay);
        history.push_back(value(assistant));
        const std::string encoded = history.back().serialize();
        std::size_t bytes = reply.history_bytes + 1 + encoded.size();
        double added = 0;
        const double baseline = std::max(reply.input_estimate + estimate_tokens(encoded), reply.usage.total);
        for (std::size_t i = 0; i < decoded.size(); ++i) {
            const Call& call = decoded[i];
            object result;
            result["role"] = value("tool");
            result["tool_call_id"] = value(call.id);
            if (redirect) {
                result["content"] = value("Skipped: follow the user's updated request instead.");
                history.push_back(value(result));
                added += estimate_tokens(history.back().serialize());
                continue;
            }
            ToolActivity activity(*access, call.name);
            activity.cache = access->cache_reads ? &task.cache : 0;
            activity.page_bytes = page_budget(model, baseline + added, bytes, decoded.size() - i);
            try {
                if (!call.error.empty())
                    throw std::runtime_error(call.error);
                result["content"] = value(invoke(call.name, call.input.get<object>(), automatic, offered, active, activity));
            } catch (const RequestCancelled&) {
                throw; // Never send partial output or dispatch the rest of an interrupted batch.
            } catch (const std::runtime_error& err) {
                activity.failed = true;
                activity.summary = err.what();
                result["content"] = value(std::string("Error: ") + err.what());
            }
            const std::string& text = result["content"].get<std::string>();
            activity.report(text.size());
            if (stats) {
                access->details.push_back("--- " + activity.label + " " + preview_line(activity.subject.substr(0, 128)) +
                    " ---\n" + preview_text(text.substr(0, 2048)) + (text.size() > 2048 ? "\n[preview truncated]" : ""));
                if (access->details.size() > 8)
                    access->details.pop_front();
            }
            history.push_back(value(result));
            const std::string row = history.back().serialize();
            bytes += 1 + row.size();
            added += estimate_tokens(row);
        }
        double next = (reply.usage.total >= 0 ? reply.usage.total :
            reply.input_estimate + estimate_tokens(encoded)) + added;
        if (redirect) {
            // Steering also modified an earlier message; remeasure once.
            std::string transcript;
            append_json(transcript, history);
            bytes = transcript.size();
            next += correction;
        }
        if (fit_results(history, tools, model, bytes, next)) {
            task.cache.pages.clear();
            std::cerr << "Context limit: shortened tool results before continuing. No tools repeated.\n";
        }
        if (stats) {
            stats->estimate(next);
            if (task.automatic && (next >= 0.8 * budget(model.context_window) || bytes >= 768UL * 1024UL)) {
                std::cerr << "Next request: " << meter(next, model.context_window, true) << '\n';
                try {
                    task.chat.compact(model, stream, true, true);
                    task.cache.pages.clear();
                } catch (const std::runtime_error&) {
                    task.paused = true;
                    task.automatic = false;
                    throw;
                }
            }
        }
    }
}

} // namespace pi98
