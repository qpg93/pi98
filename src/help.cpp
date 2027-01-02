#include "terminal.hpp"

#include <algorithm>
#include <iostream>
#include <sstream>
#include <sys/ioctl.h>
#include <unistd.h>

namespace pi98 {
namespace {

// All help strings are ASCII. Keep labels on their own lines, and indent
// every wrapped line of a description by the same number of columns.
class Help {
public:
    Help() : width_(78)
    {
        struct winsize size;
        if (isatty(STDOUT_FILENO) && ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_col >= 24)
            width_ = std::min<std::size_t>(width_, size.ws_col - 1);
    }
    void section(const char* title) const { std::cout << '\n' << title << "\n\n"; }
    void item(const char* label, const char* description) const
    {
        std::cout << "  " << label << '\n';
        paragraph(description, 6);
    }
    void paragraph(const char* text, std::size_t indent = 0) const
    {
        std::istringstream words(text);
        std::string word, line;
        const std::string margin(indent, ' ');
        while (words >> word) {
            if (!line.empty() && indent + line.size() + 1 + word.size() > width_) {
                std::cout << margin << line << '\n';
                line.clear();
            }
            if (!line.empty())
                line += ' ';
            line += word;
        }
        std::cout << margin << line << '\n';
    }
private:
    std::size_t width_;
};

} // namespace

void print_help()
{
    Help h;
    std::cout << "Usage: pi98 [options] [--] [PROMPT...]\n"
              << "       pi98 [options] --check-config\n"
              << "       pi98 [options] --list-skills\n\n";
    h.paragraph("Start in your project directory. Run pi98 for chat, pass a prompt for a single reply, or pipe text into stdin. Put options before the prompt.");
    h.section("Chat and sessions");
    h.item("-c, --continue", "Resume the latest compatible chat in this workspace. Interactive only.");
    h.item("--no-banner", "Skip the startup guide and its skill scan. Keep the permission and storage notice. --auto-skills still discovers skills.");
    h.item("--no-session", "Do not read or save sessions. Interactive chat saves locally by default.");
    h.item("--plain", "Use a simple line prompt without the inline editor or colors. Keep terminal lines below 4095 bytes or use a UTF-8 pipe.");
    h.item("--check-terminal", "Check locale, editor mode and CJK width locally. No configuration or network needed.");
    h.item("--terminal-encoding NAME", "Override the terminal encoding: UTF-8, GBK, GB2312 or GB18030. Match the terminal menu. Pipes and files stay UTF-8.");
    h.item("--ascii", "Use plain mode and escape non-ASCII terminal replies. Does not change model text or saved sessions.");
    h.item("--context-window N", "Override contextWindow. Reject estimated overflows even without --max-tokens, leaving up to 1024 tokens for replies. Without a window, 65536 is a local estimate only.");
    h.item("--max-tokens N", "Override maxTokens, the output cap per request. Default: provider limit. This is not the context window.");
    h.item("--max-requests N", "Limit request attempts for one task, including summaries. Default: unlimited. In chat, /continue asks before increasing an exhausted budget.");
    h.item("--task-token-budget N", "Check total task usage plus the next estimated input before sending. Default: unlimited. Replies can overshoot; not a billing cap. Use --max-tokens to bound each reply.");
    h.item("--no-auto-compact", "Disable automatic summaries at 80% context or history limits. Each summary makes an extra model request.");
    h.section("Models and configuration");
    h.item("--agent-dir DIR", "Read configuration and store sessions here. Defaults to PI_CODING_AGENT_DIR or ~/.pi/agent.");
    h.item("--provider ID", "Select a provider from models.json.");
    h.item("--model ID", "Override the default model for this run.");
    h.item("--check-config", "Validate configuration and credentials without contacting a provider.");
    h.section("Response display");
    h.item("--stream", "Print text as it arrives (default). Requires an SSE endpoint.");
    h.item("--no-stream", "Wait for a single JSON reply instead of streaming.");
    h.item("--no-render", "Disable Markdown and code highlighting in color chat. NO_COLOR disables all styling.");
    h.item("--show-thinking", "Show provider-returned reasoning on stderr. Hidden by default.");
    h.item("-v, --verbose", "Print HTTP status, byte counts and elapsed time on stderr. Never log request headers or content.");
    h.item("--usage", "Print reported token counts and context usage on stderr.");
    h.section("Workspace tools");
    h.item("--tools", "Enable tools. On by default in a terminal, off in pipes. Approvals require terminal input and stderr.");
    h.item("--read-only", "Enable terminal tools but block edits, writes, Bash, /build start, /git, /export, /undo, /checkpoint and /restore for this run. Reads still require permission. Sessions are separate.");
    h.item("--no-tools", "Use text-only chat, even in a terminal.");
    h.item("--bash-timeout N", "Bash default and maximum seconds per command (1-3600, default 30). Commands still require approval.");
    h.item("--no-read-cache", "Disable task-local page reuse, line offsets and grep match counts. Use when filesystem timestamps are unreliable. Approvals still apply.");
    h.item("--no-live-output", "Hide live Bash output and elapsed notices. Does not disable /log or sending approved results to the model.");
    h.item("--max-tool-calls N", "Limit calls per prompt to N (1-64). No cumulative cap by default. Long tasks may make many paid requests.");
    h.item("--no-project", "Skip .pi/pi98.json, .pi98ignore, AGENTS.md, @file references and Git status. These features normally run in tool mode only. Project skills are separate.");
    std::cout << '\n';
    h.paragraph("Review changes and commands before approval. Bash is not sandboxed.", 2);
    h.section("Skills");
    h.item("--list-skills", "List discovered skills locally, without a model request.");
    h.item("--skill PATH", "Send skill instructions with one prompt. PATH can be a skill directory or a SKILL.md file.");
    h.item("--auto-skills", "Offer skill selection to the model. Requires tools.");
    h.item("--project-skills", "Include skills from .pi/skills and .agents/skills in this workspace.");
    h.section("Other options");
    h.item("--", "Treat remaining arguments as prompt text, even if they start with '-'.");
    h.item("-h, --help", "Show this help. Type /help in chat for commands and keys.");
    h.item("-V, --version", "Print the installed Pi98 version.");
    h.section("Examples");
    std::cout << "  pi98 --check-config\n"
              << "  pi98 -c\n"
              << "  pi98 --no-tools \"Explain make test.\"\n"
              << "  printf 'What is POSIX?' | pi98\n";
}

void Terminal::help() const
{
    Help h;
    h.section("Conversation");
    h.item("/new, /clear", "Start fresh. Saved sessions remain on disk.");
    h.item("/resume [id]", "List recent sessions or load one by ID without contacting the model.");
    h.item("/sessions [text]", "Find up to 20 of the latest 100 compatible snapshots by ID, title or original prompt. Local, literal and case-sensitive.");
    h.item("/rename name", "Save the current chat with a local title (up to 120 UTF-8 bytes). A resumed chat gets a new snapshot.");
    h.item("/fork [name]", "Save a separate branch and switch to its completed text. Reset grants, active skill and local tool history.");
    h.item("/export new-file.md", "Review and save plaintext Markdown in a new workspace file. Includes original prompts, answers, title and summary. Requires sessions and writable tool mode.");
    h.item("/model [provider] [id]", "List models or select one. Changing the provider, endpoint or headers clears the conversation.");
    h.item("/render [on|off]", "Check or change reply highlighting in a color terminal.");
    h.item("/render compact|full", "Preview completed answers (12 lines or 2048 bytes), or restore full output (default). No change to approvals, context or billing.");
    h.item("/render last", "Display the most recent folded answer locally before another answer or reset. May reveal sensitive text.");
    h.item("/thinking [on|off]", "Check or change the display of provider reasoning.");
    h.item("/context", "Estimate tokens by source in current or paused history. No network request; not billing data.");
    h.item("/usage", "Show current or last task budgets, attempts and calls, plus reported session token counts. ~ includes local estimates.");
    h.item("/compact", "Summarize complete older turns. At most one extra request; use /context to check what remains.");
    h.item("/compact on|off", "Toggle automatic summaries, including inside tool loops at 80% context. A ~ marks estimated tokens.");
    h.section("Task control");
    h.item("/tasks", "Show the latest Markdown checklist from a completed answer. Local display only; never runs items, changes permissions or contacts the model.");
    h.item("/continue", "Resume with completed results. Increasing a request or token budget requires approval. After a tool limit stop, request text only.");
    h.item("/discard", "Forget a paused task without undoing completed actions.");
    if (enabled_) {
        h.item("During a reply: Enter", "Send a correction. Skip pending tools or follow up after a final answer. Unsubmitted text returns to the editor after a successful reply.");
        h.item("Alt-Enter or /queue TEXT", "Queue a follow-up to run after the task completes.");
        h.item("Esc or /pause", "Pause an active model request. Ctrl-C cancels instead.");
    }
    h.section("Permissions");
    h.item("/permissions", "Show the current mode, read grant and trusted lookups.");
    h.item("/permissions read-only", "Block changes, Bash, /build start, /git, /export, /undo, /checkpoint and /restore. Changing modes revokes all grants.");
    h.item("/permissions normal", "Restore per-action approval unless locked by --read-only.");
    h.item("/permissions allow-read PATH", "Review a non-hidden file or directory subtree for this conversation. Up to 64 paths. A trailing slash requires a directory.");
    h.item("/permissions allow-reads", "Confirm all eligible workspace reads for this conversation. At read prompts use y for once, f for a file, d for a subtree, t for the task or a for this conversation, when offered.");
    h.item("/permissions trust LOOKUP", "Confirm one exact native lookup: pwd, date -u or uname -s. No shell runs.");
    h.item("/permissions reset", "Revoke all grants without changing the mode.");
    h.section("Workspace and skills");
    h.item("@path or @\"path with spaces\"", "Attach a workspace file in tool mode. Tab completes prefixes, then tries fuzzy file matches. Fenced blocks, @( and @* stay literal. Use @@name for literal @name, or --no-project to disable expansion.");
    h.item("@path#L10-L25", "Attach exact lines, even from large files. Use #L10 for one line or put the suffix after the closing quote. Selected text must fit 64 KiB.");
    h.item("AGENTS.md", "In tool mode, Pi98 offers to include this workspace file with your first prompt. Use --no-project to skip project features.");
    h.item("/git", "Review and approve a local Git status check. Nothing is sent to the model.");
    h.item("/build start COMMAND", "Review and start one local background Bash command. Not sandboxed. The Bash timeout applies. Nothing is sent automatically.");
    h.item("/build [cancel]", "Check status and collect completed output, or cancel the command group. Changing permissions or leaving the chat stops the build.");
    h.item("/log [#ID] [page]", "Show a local Bash or build log in 8 KiB pages. Defaults to the latest collected log, page one. Ctrl-C cancels foreground Bash and its task.");
    h.item("/log list, /log clear", "List or forget four local logs (256 KiB plus diagnostic previews each). Clearing does not stop a build.");
    h.item("/errors [#ID]", "Show up to 50 local diagnostics, fatal first. [xN] groups identical lines. No path is opened or text sent.");
    h.item("/errors [#ID] send [LINE]", "Review all retained diagnostics or one original output line before sending with history for a text-only answer. May be billed.");
    h.item("/log [#ID] tail N", "Show previews of the last N lines locally (1-100). No model request.");
    h.item("/log [#ID] around LINE N", "Show retained lines near an original output line, with 1-20 on each side. Omitted lines cannot be restored.");
    h.item("/log [#ID] find TEXT", "Search locally for a case-sensitive literal. Results may contain secrets.");
    h.item("/log [#ID] send around LINE N", "Review retained context before a text-only request with history. May be billed. Omitted lines cannot be recovered.");
    h.item("/log [#ID] send PAGE", "Review one page before sending it with chat history for a text-only answer. May be billed. Answers and summaries can quote the page.");
    h.item("/changes", "List the last 64 successful file changes in this chat. Local only; not a Git or shell history.");
    h.item("/changes send", "Review retained undo and restore events before a text-only request with chat history. Sends paths, not new file contents. May be billed.");
    h.item("/diff [path]", "Review retained Pi98 file changes by task, not Git or external changes. May show sensitive text.");
    h.item("/undo [N]", "Review and reverse the last N Pi98 file saves (default 1). Up to 64 steps or 8 MiB in memory. Never reverses Bash or model history.");
    h.item("/checkpoint", "Mark the current undo depth, replacing the previous marker. No files are copied to disk.");
    h.item("/restore", "Review all changes since the checkpoint. Refuse conflicts. All approvals precede writes; publication is per file.");
    h.item("/details [clear]", "Show or forget local previews of the last eight tool results. They may contain sensitive text.");
    h.item("/tools", "Show tools, read cache status, permissions, limits and active .pi98ignore rules. Ctrl-C cancels an active search and its task.");
    h.item("/skills", "List discovered skills locally.");
    h.item("/skill:<name> [task]", "Send the skill instructions and optional task to the model.");
    h.section("Controls");
    h.item("/startup", "Show local shortcuts, model limits, permissions and skill names. No model request.");
    h.item("/help", "Show this help. Unknown slash commands are not sent; start with a word to discuss literal slash text.");
    h.item("/quit", "Exit chat.");
    if (enabled_) {
        h.section("Editor keys");
        h.paragraph("Ctrl-O: toggle the resource guide without losing the draft", 2);
        h.paragraph("Enter: send | Ctrl-J: newline | Up/Down: lines, then history", 2);
        h.paragraph("Tab: complete or cycle | Shift-Tab: reverse | Ctrl-P: expand/fold large paste", 2);
        h.paragraph("Ctrl-R: search history, repeat for older | Enter: select | Ctrl-G: cancel", 2);
        h.paragraph("Left/Right: character | Ctrl-Left/Right: word | Home/End: jump | Ctrl-U/K: erase before/after cursor", 2);
        h.paragraph("Ctrl-C: clear draft or cancel reply | Ctrl-D: exit if empty", 2);
    }
}

} // namespace pi98
