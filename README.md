# Pi98

An independent, [Pi](https://github.com/earendil-works/pi)-inspired coding CLI for legacy Linux, written in C++98 and distributed under the [MIT License](LICENSE). It targets machines where you must compile locally with GCC 4.4.7 and cannot install new tools.

Pi98 supports streaming chat, local Agent Skills, workspace tools and private local sessions with OpenAI-compatible chat endpoints. It reads Pi's model configuration but does not share Pi's session format or extension runtime.

[Build](#build-on-centos-6-or-rhel-6-from-one-file) · [Terminal check](#gnome-terminal-on-centos-6-and-rhel-6) · [Configure](#reuse-pis-model-configuration) · [Planning](#planning-in-ordinary-chat) · [Sessions](#local-sessions) · [Projects](#project-context-and-file-references) · [Editor](#terminal-editor) · [Context](#thinking-usage-and-context) · [Tools](#workspace-tools) · [Build logs](#local-builds-and-diagnostics) · [Skills](#use-agent-skills)

```text
  ######   ##   #####    #####     Pi98 v0.25.0
  ##   ##      ##   ##  ##   ##    example / code-model
  ######   ##   ######   #####     Enter send    Ctrl-J newline
  ##       ##       ##  ##   ##    Esc pause     Ctrl-C cancel
  ##       ##   #####    #####     Ctrl-O more   /help commands
```

## Quick start

With the executable on hand and a provider configured, start in your project directory. Replace `./pi98` with the path to your binary if needed.

```sh
./pi98 --check-terminal              # No provider configuration required
./pi98 --check-config                # Local validation only
./pi98                               # New interactive chat
./pi98 --no-banner                   # Skip the guide and its optional skill scan
./pi98 -c                            # Continue the latest compatible chat
./pi98 --context-window 128000        # Example: set a known input + output window
./pi98 --no-session --no-tools       # No saved session or workspace tools
./pi98 --read-only                   # Lock out workspace mutations and commands
./pi98 --no-project                  # Keep tools but skip project integration
./pi98 -h                            # Same grouped reference as --help
./pi98 -V                            # Print the version and exit
./pi98 -v --no-tools "Say hello"     # Make a request with timing diagnostics
```

In chat, type `/help` for commands and editor keys. A leading `/` is reserved for commands. Unknown or malformed commands stay local; start with a word to discuss `/paths` or commands. Trailing spaces on a bare command are ignored, not spaces in its arguments. Both help screens put each description on an indented line below its label and wrap the text for the terminal. To page the CLI reference, use `./pi98 --help | more`. A single prompt on the command line or stdin produces one answer without saving a session. Put options before the prompt; use `--` before a prompt starting with `-`.

## Build on CentOS 6 or RHEL 6 from one file

Save the `-source.sh` asset from [GitHub Releases](https://github.com/qpg93/pi98/releases) as `pi98-source.sh` in a writable directory. Then run:

```sh
sh -n pi98-source.sh
sh pi98-source.sh
./pi98 --version
```

The script uses the local `g++` (or the executable specified by `CXX`) and standard Linux utilities. It does not need Make, Python, root, or a network connection. It leaves `./pi98` in the current directory without installing it or overwriting an existing file. Use `./pi98` instead of `./build/pi98` in the examples below. The prebuilt executable is for the documented modern Linux runner, not CentOS 6 or RHEL 6. Encoding conversion uses glibc's built-in iconv interface, not an external program or a new package.

## GNOME Terminal on CentOS 6 and RHEL 6

Check the actual window where you plan to work. SSH and build tests cannot verify fonts, input methods or terminal menu settings.

```sh
locale charmap
locale -a | grep -i utf
./pi98 --check-terminal
```

The check needs no credentials and makes no model request. It shows the locale codeset, editor mode and a visual width probe. Two CJK characters should align with four digits. In older GNOME Terminal versions, check **Terminal > Set Character Encoding**. Prefer UTF-8 and match it to an installed locale from `locale -a`. Do not assume `C.UTF-8` exists on EL6. For example, if `en_US.utf8` is installed:

```sh
LC_ALL=en_US.utf8 ./pi98 --check-terminal
LC_ALL=en_US.utf8 ./pi98
```

| Symptom | What to try |
| --- | --- |
| Random characters instead of CJK | Match the terminal menu to `locale charmap`. Try `./pi98 --terminal-encoding UTF-8 --plain` in a UTF-8 terminal. |
| Legacy Chinese encoding required | Use `--terminal-encoding GBK`, `GB2312` or `GB18030` to match the terminal. Pi98 also detects these locale codesets automatically and uses plain mode. |
| Empty boxes or missing glyphs | Select an installed font with CJK coverage. `--ascii` escapes non-ASCII terminal reply characters. |
| Cursor drift, bad wrapping or IME placement | Use `--plain`. Old VTE and libc width tables can disagree, especially for combining marks, emoji and ambiguous-width characters. `NO_COLOR` does not disable cursor movement. |
| ASCII escapes in the C locale | Select an installed UTF-8 locale. Unknown locales default to plain mode, UTF-8 input validation and escaped terminal replies. |

Conversion applies to terminal prompts, replies and displayed provider reasoning, not filenames, file formats or approval previews. Unrepresentable output uses Unicode escapes. Malformed prompts are not sent. A mismatched encoding can still decode to valid but unintended characters. Check the probe before sending sensitive text. Requests, snapshots, redirected replies and stdin pipes stay UTF-8. Older terminals may lack bracketed paste: avoid pasting unreviewed multiline text.

## Build from a checkout

You need `g++` and GNU Make. The build does not download dependencies. Chat uses the system `curl` and requires Linux `/proc` with `/proc/self/fd` available.

```sh
make
./build/pi98 --version
make test
```

`make test` runs offline smoke tests with POSIX `sh`. On a development machine with Python 3, `make test-integration` exercises curl against a loopback fixture and checks tool approvals in a pseudo-terminal. `make bundle` generates `dist/pi98-source.sh`; `make test-bundle` tests a copy outside the checkout.

For an optional local comparison on Linux, run `python3 tests/bench_workspace.py /path/to/before ./build/pi98`. This alternates five runs per binary on the same synthetic workspace, checks matching tool results and the expected completion, and reports median time, process read counts (`rchar`, **not** physical disk traffic) and peak RSS. No provider credentials are used.

`python3 tests/bench_agent.py ./build/pi98` runs five scripted search, read, edit, failed build, repair and verification tasks in temporary workspaces on Linux. It approves fixed fixture actions, including two `g++ -fsyntax-only` checks per run. It checks the final files, call counts and saves, and reports medians including Pi98 peak RSS and normalized request sizes. Use trusted binaries only. This checks the tool loop, not a real model's ability to solve a task.

## Reuse Pi's model configuration

Pi98 reads `models.json` and (if present) `settings.json` from `~/.pi/agent`. Use `--agent-dir DIR` or `PI_CODING_AGENT_DIR` to point at another copy. Pi98 never rewrites those files. It ignores project-level Pi model and settings files. The optional `.pi/pi98.json` described below cannot select credentials or a destination.

For example, `models.json` can contain:

```json
{
  "providers": {
    "gateway": {
      "baseUrl": "https://gateway.example.com/v1",
      "api": "openai-completions",
      "apiKey": "$GATEWAY_API_KEY",
      "models": [{ "id": "my-model", "contextWindow": 128000, "maxTokens": 8192 }]
    }
  }
}
```

The matching `settings.json` is:

```json
{
  "defaultProvider": "gateway",
  "defaultModel": "my-model"
}
```

Set the referenced environment variable in your shell without putting its value in source control. Then run:

```sh
./build/pi98 --check-config
./build/pi98 "Reply with a short greeting."
./build/pi98
```

The last command starts terminal chat; workspace tools are enabled by default in a terminal. Use `--no-tools` for a text-only endpoint, `/clear` to reset the conversation and read grant, and `/quit` to leave. Piped stdin instead supplies one prompt, including newlines. `--provider ID` and `--model ID` override the defaults. If there is only one provider or model, its corresponding default can be omitted. The config check validates settings and resolves credentials without calling the endpoint.

### Planning in ordinary chat

Ask for the workflow you want, for example: `Inspect the failing test and suggest a fix. Do not change files yet.` Follow up with feedback or `Apply the smaller fix and run the test.` There is no Plan/Act switch, automatic intent detection or required planning step. A request to wait is guidance, not an access control. Use `--read-only` for a locked session or `/permissions read-only` to block changes and commands until you explicitly return to normal permissions. In normal mode each change and shell command still requires approval. Reusable conventions can live in a skill or project instructions.

`/tasks` is an optional **local view**, not a task runner. Ask for a Markdown checklist and it shows the latest completed answer containing items like `- [x] Reproduce` and `- [ ] Verify`. It recognizes `-`, `*` and `+` bullets outside fenced code, with up to three leading spaces, at most 64 items and 8 KiB. A newer checklist replaces it; other replies leave it alone. Check marks reflect the answer, not verified actions. `/tasks` makes no request, starts nothing and grants no permissions.

The view follows the conversation through compaction, fork and resume. Compacted snapshots can retain the checklist separately as plaintext even when the original answer has been summarized. It is not added to requests or exports as a separate field. Ordinary answers and summaries may still contain the same text. `/new` clears the active view; `--no-session` keeps it in memory only.

### Local sessions

Interactive chat saves a snapshot after each successful turn or manual compaction. Each new invocation starts fresh unless you ask to resume. To avoid reading or writing snapshots for an entire run, start `./pi98 --no-session`.

| Action | Command |
| --- | --- |
| Continue the most recently updated compatible chat | `./pi98 -c` or `./pi98 --continue` |
| List the 20 most recent compatible IDs, newest first | `/resume` |
| Browse sessions or search by ID, title or original prompt | `/sessions` or `/sessions build issue` |
| Name the current chat | `/rename Build investigation` |
| Save and switch to a separate copy | `/fork Alternative fix` or `/fork` |
| Review and export the current transcript | `/export notes.md` |
| Load a saved conversation without making a model request | `/resume <id>` |
| Start fresh without deleting prior snapshots | `/new` or `/clear` |

Snapshots live in `<agent-dir>/.pi98-sessions/` (normally `~/.pi/agent/.pi98-sessions/`). Directories are private (`0700`) and files are owner-only (`0600`). A session must match the workspace path and identity, provider, effective endpoint and resolved headers. Changing a credential can therefore hide previous sessions. Continuing creates a separate snapshot on the next save; the original is not overwritten.

`/sessions` searches up to the 100 most recently modified eligible snapshots and shows up to 20 matches, newest first. Search is literal and case-sensitive (up to 256 UTF-8 bytes). The list shows IDs, turn counts and titles, not prompt excerpts. `/rename` saves a local title (one line, up to 120 UTF-8 bytes). Renaming after resume creates a separate snapshot. Titles are not added to model requests.

`/fork` copies the completed conversation text and switches to a new snapshot immediately, keeping the title unless you supply another. As with resume, Pi98 clears permissions, active skill, input recall, usage, local tool previews, logs and undo data. File references are not expanded again. The original snapshot and workspace files are unchanged. These operations require no model requests and are disabled with `--no-session`.

`/export` saves the title, summary if present, original prompts and final answers in literal Markdown blocks. The path must be a **new** workspace-relative `.md` file. Pi98 shows escaped pages of the proposed text and requires approval of every page before creating the file (0600; maximum 1 MiB). Declining any page cancels the export. This does not contact the model. Export requires sessions and writable tool mode. **The file is plaintext in your workspace**, outside the private session store. Later workspace reads, searches or source control could disclose it.

**These are plaintext files, not an encrypted vault.** Snapshots contain original prompts and final answers. They can also contain a title, a compacted summary and a retained checklist. All of these can include sensitive information. Pi98 omits expanded skill instructions, project context, attached file bodies, intermediate tool calls and results, and separate thinking fields. Answers and summaries can still quote that content. Resume resets usage, active skill, input recall and approvals. It does not run commands or undo workspace changes. The next prompt sends the restored conversation and summary, not the local title or separate checklist, to the selected endpoint. To remove snapshots, close Pi98 and delete the corresponding local JSON files.

### Terminal editor

Start `./build/pi98` without a prompt to edit inline. The transcript stays in native terminal scrollback. Interactive startup shows a retro Pi98 wordmark, version, selected model, useful keys, permissions, local storage, context budget and discovered skill names. The five-row lettering uses only ASCII, with cyan `Pi` and amber `98` on color terminals. Plain and narrow terminals use `[ Pi98 ]`. No startup request is made. Names do not mean skill instructions have been sent. Project skills remain opt-in. `--no-banner` skips the welcome and its optional scan while keeping a short policy notice. Explicit `--auto-skills` still needs discovery. One-shot prompts and pipes do not show the guide.

Press **Ctrl-O** while editing to show or hide a resource guide without submitting or losing the draft. Use `/startup` in any chat to print the full guide, including available skill commands. This refreshes manual skill discovery locally, or shows the fixed auto-skills catalog for this run. `/help` lists the controls.

The editor shows the current provider and model, streaming and tool modes, workspace read permission and working directory.

| Key | Action |
| --- | --- |
| Enter / Ctrl-J | Send / insert a newline |
| Left / Right, Home / End | Move by UTF-8 character or jump to the ends of the draft |
| Backspace / Delete | Remove the previous / next character |
| Ctrl-U / Ctrl-K | Erase before / after the cursor |
| Ctrl-O | Toggle the shortcut and resource guide without submitting |
| Up / Down | Move one logical line, keeping the cell column when possible; at the edges recall inputs or return to the draft |
| Ctrl-Left / Ctrl-Right | Move between whitespace-separated words |
| Ctrl-R | Search previous inputs by literal substring; repeat for older matches. Enter selects without sending. Ctrl-G cancels and restores the draft. |
| Tab / Shift-Tab | Complete a command or trailing `@path`; repeat Tab to cycle, Shift-Tab to go backwards |
| Ctrl-P | Expand or refold a large bracketed paste before sending |
| Ctrl-C / Ctrl-D | Clear the draft / exit if empty |

Pasting in a terminal with bracketed paste support inserts text, including newlines, without sending it. A paste over six lines or 1,024 bytes shows a compact badge until expanded or edited. Ctrl-P toggles the preview. Enter sends the full draft, not the badge; the full prompt can still be stored in a session. Folding never hides an approval preview. For terminals without bracketed paste, use Ctrl-J to enter multiple lines or pipe the prompt instead. Drafts are limited to 64 KiB. Pi98 remembers up to 64 inputs in memory only, skipping consecutive duplicates. `/clear`, selecting a model or exiting clears input recall. Approval answers are never added to recall.

The editor uses POSIX terminal controls and the system UTF-8 locale for character widths. It needs no additional packages. `--plain` keeps the original line prompt. Linux canonical input can silently truncate a long line, so Pi98 rejects plain interactive lines of 4,095 raw bytes or more, even an exact fit. Use shorter lines, the inline editor or a UTF-8 pipe for longer text. Pi98 also uses plain input for `TERM=dumb`, non-UTF-8 locales, redirected streams or unavailable terminal dimensions. Set `NO_COLOR=1` to disable colors without disabling editing. One-shot prompts do not start the editor.

### Reply formatting and tool previews

Color chat highlights Markdown headings, emphasis, table separators, inline code, diff lines and fenced code as it arrives. The lightweight lexer recognizes common C/C++, Verilog/SystemVerilog, Python and shell keywords. It keeps the original punctuation and indentation for copying. This is not a Markdown parser: split words, nested markup and complex syntax may not highlight fully. No external formatter is required.

- `/render` checks highlighting. Use `/render off`, `/render on` or start with `--no-render`. `NO_COLOR=1` disables all color styling. Plain and one-shot replies are never highlighted.
- `/render compact` waits for the completed answer before showing up to 12 lines or 2,048 UTF-8 bytes, even on a streaming connection. `/render last` prints the full folded answer locally without another request. One folded answer is kept in memory until the next completed answer, `/render full` (default display), a history reset, model selection or exit. It may contain sensitive text. This does not shorten approval previews, tool notices, displayed reasoning, request history or saved answers, and does not reduce token costs.
- Tool results have a one-line status by default. Approved Bash commands also show bounded live feedback unless you use `--no-live-output`. `/details` shows local, escaped previews of the last eight results, up to 2048 source bytes each. They may contain sensitive text. `/details clear` drops them without changing model history or terminal scrollback. Model selection, successful resume or fork, `/new`, `/clear` and exit also drop previews. Previews are not saved to sessions.
- The footer puts context first. For an optional USD estimate, set model `"cost": {"input": 2, "output": 4}` using your actual rates **per million tokens**. The footer and `/usage` show an estimate only with both prices and complete reported input/output counts. The estimate includes tool requests and summaries but ignores cache discounts, tiered pricing and other fees. It is not an invoice.

### Streaming replies

Text replies stream by default in terminal chat and one-shot mode. The endpoint must support OpenAI-compatible SSE (`text/event-stream` and `[DONE]`). For endpoints that only return a single JSON response, run `./build/pi98 --no-stream`. Pi98 does not automatically replay the request if streaming fails.

Press Ctrl-C to cancel a streamed reply and return to the terminal prompt. Partial replies from failed or cancelled requests are not added to the conversation. An explicit `length` finish reports a truncated answer; other unexpected finish reasons also fail the turn. Streamed text may already be visible. No incomplete answer is saved or retried. Provider reasoning is hidden unless explicitly enabled. Tool arguments can arrive in fragments. Pi98 waits for a complete tool batch, `finish_reason: "tool_calls"`, `[DONE]` and a successful transfer before processing the calls. Cancelling a later request does not undo earlier actions.

### Thinking, usage and context

- `/thinking on` or `--show-thinking` displays provider-returned `reasoning_content` or `reasoning` text on stderr before the answer. `/thinking off` hides it. This is a display setting, not a request for extra reasoning. Pi98 does not add this field to conversation history.
- `/context` estimates token use by conversation, expanded input, file/search results, other tools and summary. It inspects active or paused history locally without printing content. The numbers exclude tool definitions and request framing; `/usage` is the separate provider report.
- `/usage` shows the current or last task's attempts, summaries, tool calls and tokens. It also reports last-request and cumulative token counts since startup, `/clear` or model selection. This includes intermediate tool requests and summaries. `--usage` also prints counters on stderr. `?` means unknown; totals can be partial. Reported reasoning tokens are part of output, not added again.
- Interactive streams and `--usage` request `stream_options.include_usage`. If a gateway rejects this field, set `"compat": {"supportsUsageInStreaming": false}` on its provider or model in `models.json`. Model settings take precedence. Set the model `contextWindow` to the full context capacity in tokens, **not** `maxTokens` (the separate output limit). For example, with a window of 128000 and an output limit of 8192, the 80% threshold is 102400 tokens. `--context-window N` overrides the configured window for this run, including after model switches. Without either value, Pi98 labels and uses a local 65536-token budget, not a claim about the model. Use `/usage` to check the effective budget and threshold.
- Set `maxTokens` on the model or use `--max-tokens N` to cap each completion, including summaries. Pi98 reduces this cap to estimated remaining space when a window is configured. With no cap, it omits the field for provider defaults. In either case a configured context window is checked before each request, including summaries and one-shot prompts. The estimate includes the serialized prompt, attachments, project and skill text, history and tool definitions. Pi98 leaves 10% of the window (at least one token, at most 1024, or a smaller explicit cap) for a reply. This is a local estimate, not a tokenizer or a guarantee of provider acceptance. If the check fails, shorten the prompt or attachments, or compact earlier turns. Pi98 does not silently clip attachments or retry. The local fallback is not a hard provider window. The wire field is `max_tokens` unless provider or model `compat.maxTokensField` selects `max_completion_tokens` (model wins). Both CLI token limits accept 1–2147483647. Substitute values supported by your actual endpoint for the example above.
- During requests the inline meter shows `ctx ~N` estimates (roughly one token per four ASCII bytes or per non-ASCII character), corrected by provider usage when available. It may hide when the line has no space. Usage reported by a provider may include hidden reasoning. Billing totals are separate and never filled in with estimates.
- `/compact` makes an extra, potentially billable request to the current model without tools, replacing older complete turns with a summary. Pi98 keeps up to two recent turns intact when space permits. Raw text is encoded just once, even for JSON files. If the summary request would exceed the window or wire limit, local preflight can select a smaller prefix of complete turns, keeping more recent history. Each compaction makes at most one request; check `/context` before requesting another. If even one turn cannot fit, start with `/new` and provide a shorter excerpt. Summaries can lose details. No reasoning display or tool execution occurs in that request. A failed or cancelled summary leaves history intact and does not send a pending prompt.
- Chat checks 80% after an answer and between complete tool batches, including estimated new tool results. It also checks 32 turns or 768 KiB of history before a new prompt. Mid-task summaries preserve the current request and replace prior batches with notes, not replayable calls. A summary can lose details and costs an extra request. It never runs mid-response. Before continuing, Pi98 can shorten large tool results locally, marking omissions and preserving call/result pairs. This safety limit also applies with automatic summaries off and makes no extra request. A large prompt, tool arguments or other irreducible history can still exceed the window or the 1 MiB request limit. Automatic compaction pauses on failure. Use `--no-auto-compact`, `/compact off` or `/compact on`. One-shot prompts never auto-compact.

### Control a running task

In the inline editor, while a model request is in flight:

| Input | Effect |
| --- | --- |
| Text, then Enter | Steer the task. Skip the pending tool batch and supply the correction. If the model has already finished, send a follow-up instead. |
| `/queue TEXT` or Alt-Enter after text | Queue a follow-up after the task succeeds (up to eight). Each can make additional paid requests. |
| Esc or `/pause` | Stop this model request and keep the task in memory. |
| Ctrl-C | Cancel the request, not previously approved side effects. |

After a successful reply, unsubmitted text returns to the next inline prompt, even across queued requests. It stays in memory (64 KiB combined), is not an approval and does not start a request. Clear it with Ctrl-C. Cancellation and errors can drop unfinished input. These in-flight editing controls do not answer approval prompts. During an approved Bash command, Ctrl-C stops the command group and cancels the task. During an active `grep`, `find` or `ls` scan, Ctrl-C cancels the search and its task. In either case Pi98 does not send partial results or run later calls in that batch. Earlier actions are not reversed. Use `/continue` to send a **new** request from a paused task or `/discard` to forget it. A transport error after tools, or a failed mid-task summary, can also leave a paused task. Completed tool results are retained in memory; no partial response or pending task is restored from disk. A third consecutive batch with identical names and arguments is stopped before execution. For valid JSON objects, differences in key order or formatting do not count as progress. Changes to strings, array order, call order or a page offset still count. Pi98 keeps the model's original arguments in the request history. There are no automatic retries.

### Optional task budgets

```sh
./build/pi98 --max-requests 30 --task-token-budget 200000 --max-tokens 4096
```

Both task budgets are off by default and accept 1-2147483647. Each new prompt, queued prompt or manual `/compact` starts a new budget. `/continue` retains it. Automatic summaries before, during and after an answer count against the same task. Local validation failures do not consume a request. Counters are in memory only.

- `--max-requests N` counts attempts, including failed transfers. A final allowed request can still return a batch for normal review. No further request starts without an extension.
- `--task-token-budget N` checks cumulative usage plus the next estimated input (including history) and at least one reply token. Reported totals replace estimates when available. `~` includes local estimates; a failed transfer counts its estimated input only. Pi98 can reduce an explicit output cap to the remaining allowance but otherwise keeps the provider's default. Replies and actual billing **can exceed the estimate**; this is not a spending guarantee.
- If blocked during interactive work, `/continue` asks to add one more block of the exhausted allowance for this task only. Declining keeps it paused; `/discard` drops it. No automatic retries or repeated actions. One-shot runs stop instead. A blocked post-answer summary keeps the answer and pauses automatic summaries.
- A separate `--max-tool-calls` or project limit never increases. If a later batch exceeds it after prior calls, Pi98 retains the completed results. `/continue` then requests a **text-only** answer without the rejected batch or any new tools.

### Switch models during chat

Type `/model` to list the models declared in `models.json` and see the current selection. Use `/model <id>` to switch within the current provider or `/model <provider> <id>` to switch to another provider. IDs are exact and may contain `/`. Listing and switching are local operations and do not change your default settings.

Pi98 validates the selected configuration before switching. It keeps the conversation only if the provider, effective endpoint, and request headers are unchanged. Otherwise it clears the conversation and active skill so that prior prompts and tool results are not sent to the new destination.

### Compatibility boundaries

- Configure an explicit provider and model with `api: "openai-completions"`. Set `baseUrl` to the API root (typically ending in `/v1`), not the full `/chat/completions` URL. Model-level `api` and `baseUrl` override provider values.
- `apiKey` accepts a literal, `$NAME`, or `${NAME}`. An explicitly configured `Authorization` header takes precedence over the default Bearer header. Provider and model `headers` support the same credential syntax; model headers override provider headers. Credential commands (`!command`) are rejected, never executed.
- Pi98 does not use Pi's `auth.json`, OAuth login, built-in model catalog, API extensions, other API protocols, or thinking settings. Unrelated settings and model metadata are ignored.
- Use HTTPS for remote endpoints whenever possible. TLS certificate verification stays enabled, and Pi98 does not follow redirects. Each chat turn sends the current conversation to the configured endpoint. Workspace file contents require a one-time approval or a matching read grant. Do not grant broad read access in a workspace containing secrets.

### Use an HTTP-only gateway

Loopback HTTP works without any extra setting. For a remote HTTP-only gateway on a trusted network, add `"allowInsecureHttp": true` next to `baseUrl` in the provider object in `models.json`. It applies to that provider, including models with their own `baseUrl`. The default is `false`.

For example, set these two fields on your gateway provider and keep its existing `api`, `apiKey`, and `models` settings:

```json
{
  "baseUrl": "http://192.168.1.10:8000/v1",
  "allowInsecureHttp": true
}
```

Plain HTTP bypasses forward proxies. Credentials, prompts, and tool results travel unencrypted. Pi98 warns when you select a remote HTTP endpoint, including during `--check-config`.

A CentOS 6 user verified model replies, `/skills`, and `/quit` with the v0.1.0 release candidate. Paginated reads were verified on CentOS 7.7 with GCC 4.8.5 using a loopback model fixture. Workspace tool execution is covered by modern GCC and Clang CI but has not been confirmed on that CentOS 6 host.

### Diagnose and adjust network timeouts

**Case matters:** `-V` / `--version` prints the version without loading configuration or contacting a provider. `-v` / `--verbose` runs normally and adds numeric request diagnostics to stderr, including request and captured byte counts, HTTP status, curl exit code and timing milestones when available. Captured bytes include the curl report and, for streaming, HTTP headers. This is not curl's verbose mode: it does not log headers, addresses, prompts, tool arguments or model content. Normal chat, tool notices and approvals can still contain sensitive information. Do not share a complete terminal recording without reviewing it.

For a slow remote gateway, optionally set these fields on its provider in `models.json`:

```json
{
  "connectTimeoutSeconds": 45,
  "requestTimeoutSeconds": 150
}
```

The connection limit covers DNS, TCP, and TLS setup. It defaults to 30 seconds and accepts integers from 1 to 120. The request limit covers the entire transfer. It defaults to 120 seconds, accepts integers from 1 to 600, and cannot be shorter than the connection limit.

Pi98 suppresses curl's automatic `Expect: 100-continue` header so legacy clients can upload tool requests without waiting for an interim response. TLS verification, timeouts and the no-retry policy are unchanged.

On curl exit 28, Pi98 reports the latest phase curl recorded. A longer deadline can help a slow connection, but it cannot fix an unreachable endpoint. Pi98 does not automatically retry or resend requests, including tool results. `--check-config` validates the settings without contacting the gateway.

## Project context and file references

Start Pi98 in the project root. In tool mode, these features use the starting directory only, never a parent. Use `--no-project` to turn off project integration, including `.pi98ignore`, while keeping ordinary workspace tools. This is **not** a sandbox: tools can still request approved reads and commands. `--no-tools` and default piped use skip project integration. Explicit `--project-skills` is separate.

### Project instructions

If a nonempty `AGENTS.md` exists, Pi98 shows its size and asks whether to include it with your first prompt. Press Enter to send the prompt without it. The approved file is included as untrusted user-level context, not permission to run tools. It stays in the active conversation and may be summarized. Restarting a chat, resuming one or switching provider routes resets this choice. Changes to the file do not silently update a running chat.

### Attach files with `@`

```text
Explain @src/main.cpp and compare it with @src/editor.cpp
Review @"design notes.txt"
Compare @src/main.cpp#L10-L25 with @"design notes.txt"#L3
Explain @sim.log#L150000-L150030
```

Start a reference at the beginning of the prompt or after whitespace. Separate it from punctuation with a space. Email addresses, RTL event controls (`@(posedge clk)` and `@*`) and lines inside backtick or tilde fences stay literal. When mentions are enabled, type `@@name` for a literal `@name` outside fences (for example `@@staticmethod`); quote a path beginning with `@`, `(` or `*` to attach it. Escapes are not processed inside attachment text or old prompts. In the inline editor press Tab at the end of a path prefix to complete it, descend into a directory or see matches. If the prefix matches nothing, Tab searches eligible filenames under that directory for the typed characters in order, ignoring ASCII case. For example, `@sgnmgr` can match `src/SignalManager.cpp`. A unique hit completes the path; multiple fuzzy hits initially show up to eight suggestions without changing the draft. Press Tab again or Shift-Tab to select. Direct prefix completion can cycle through up to 256 matches. A partial scan does not auto-select a file. Completion is local and does not contact the model. For command-line use, quote the entire prompt so the shell preserves the inner quotes.

By default the entire file is attached. Append `#L10-L25` for lines 10 through 25 inclusive, or `#L3` for just the third line. A range must exist in full. Put the suffix **outside** quotes; quote the entire filename for a literal `#L` in the path. A whole-file attachment must fit 64 KiB. With a line range, the **selected text** must fit 64 KiB, even if the file is much larger. Pi98 scans from the start without retaining skipped lines; it validates the selected UTF-8 text and refuses incomplete, oversized or changing ranges. Tab can complete large files too. Pi98 lists paths, selected ranges, bytes and approximate token costs before sending. Declining cancels the prompt. `a` grants conversation-wide eligible workspace reads, **not just the named files**. The limit is eight distinct attachments from regular files. No hidden paths, traversal, symbolic links, hard links or special files. `AGENTS.md` still has a whole-file limit of 64 KiB. Use the paginated `read` tool for longer excerpts. Attachments consume context and can increase billing. Resume restores original reference text, not file contents, and does not expand old references again.

### Git status

The editor reads `.git/HEAD` directly to display the branch or detached commit. No Git process runs on startup. Use `/git` to check for changes locally. With approval, Pi98 runs `/usr/bin/git --no-pager status --porcelain` once, with a five-second timeout. Git can run repository helpers; do not approve in untrusted checkouts. `clean` or `changes` is a snapshot, cleared on the next model prompt. No status data is sent to the provider. The optional command requires system Git; the branch label does not. Linked worktrees using a `.git` file and parent repositories are not followed.

### Optional `.pi98ignore`

Put one basename glob per line in `.pi98ignore` at the workspace root. This lightweight format is independent of `.gitignore`. For example:

```text
# Skip generated directories and logs anywhere in the tree
build/
work*/
*.log
```

`*` and `?` match within one name. A trailing `/` matches directories only. Blank lines and lines starting with `#` are skipped. No other slashes or leading `!` negations are supported. Pi98 reads at most 64 rules of up to 256 bytes from a regular, non-linked UTF-8 file of up to 8 KiB at startup. Invalid files stop project mode; correct them or use `--no-project`. `/tools` shows the active count.

These rules narrow `ls`, `find`, `grep` and Tab suggestions. They **do not restrict access** through explicit `@` references, `read`, changes or Bash. Do not use them as a security policy.

### Optional `.pi/pi98.json`

All keys are optional. The three booleans default to `true` in tool mode. The example keeps file references, disables project instructions and Git integration, and caps tool calls per prompt:

```json
{
  "agents": false,
  "mentions": true,
  "git": false,
  "maxToolCalls": 16
}
```

`maxToolCalls` accepts 1–64. Omit it for no project cap. If `--max-tool-calls` is also set, the lower cap wins. `/tools` shows the effective limit. Unknown keys, invalid values, links and files larger than 8 KiB stop startup in project mode. Correct the file or use `--no-project`. Settings are read once at startup, not by `--check-config` or `--list-skills`.

## Use Agent Skills

Pi98 can reuse directory-form Pi `SKILL.md` files. Discover skills with `./build/pi98 --list-skills`, or type `/skills` during chat. To invoke a skill in chat, enter `/skill:<name> [request]`. For a one-shot request, pass `--skill PATH` with a skill directory or its `SKILL.md`.

Discovery checks user-configured `settings.json` skill paths first, then `<agent-dir>/skills/` and `~/.agents/skills/`. Relative paths in `settings.json` resolve from the agent directory. Use `--project-skills` to also include `.pi/skills/` and `.agents/skills/` in the starting workspace. Skills are instructions sent to your model, not programs run on your machine. Their text remains in the in-memory conversation until you clear it.

For model-driven skill selection, opt in with `--auto-skills` in tool mode. The model receives only names and descriptions until you approve loading a skill. `disable-model-invocation: true` makes a skill manual-only. When a skill is active, the `read_skill` tool can request approved reads of its supporting files. Skills never pre-approve a tool or execute scripts automatically.

## Workspace tools

Start Pi98 in the workspace directory. Terminal chat and terminal one-shot prompts offer `ls`, `find`, `grep`, `read`, `write`, `edit` and `bash` by default. The endpoint must support OpenAI-style function calling. `--no-tools` disables tools independently of `--no-stream`. Pipes and redirects default to text only. Explicit `--tools` requires terminal input and stderr for approvals.

```sh
./build/pi98 "Find the C++ sources and locate the main function."
./build/pi98 --max-tool-calls 16
./build/pi98 --auto-skills
./build/pi98 --no-tools
```

Type `/tools` in chat to see available tools, read permission and the call budget without contacting the model. By default, Pi98 keeps working through successive tool batches until the model answers, a request fails or you interrupt it. There is **no cumulative tool-call cap by default**. Long tasks may make many billable requests. Use `--max-tool-calls N` to impose a limit of 1–64 calls per prompt, including denied or unsuccessful calls. A batch that would exceed an explicit cap is rejected before it starts. Each individual model response is limited to 64 calls. The active history is limited to 32 user turns between compactions and a 1 MiB request; tool messages count toward the size but not the turn count.

At a prompt, enter `y` or `yes` to approve once, or press Enter to deny. For eligible non-hidden workspace reads and searches, additional choices are shown when applicable:

| Key | Scope sent to the model without further approval |
| --- | --- |
| `f` | This file path, including future pages and revisions, for this conversation. |
| `d` | The named directory and its non-hidden subtree for this conversation. For a file, the preview names its parent. Not offered for the workspace root. |
| `t` | **All eligible workspace reads and searches** for the current task, including `/continue`, but not the next queued or typed prompt. |
| `a` | **All eligible workspace reads and searches** for this conversation. |

Grants can disclose sensitive data. `read`, `ls`, `find`, `grep` and `@` references share these scopes. A directory grant for `src/` does not cover `src-old/` or a search starting at `.`. An attachment batch is automatic only if every file is covered. Multi-file reviews do not offer `f` or `d`. Automatic operations still show paths, ranges or search queries. Tool status and summaries go to stderr with approval waits excluded. Use `/permissions` to inspect scopes and `/permissions reset` to revoke them. Mode changes, `/new`, `/clear`, successful resume, fork or model selection, and exit also revoke grants. They are never saved to disk. Hidden paths still require individual approval unless blocked outright; project instructions, skill resources, changes and commands require separate review.

### Permission modes

Normal mode asks for each change and each shell execution. `--read-only` enables terminal tools and locks out `write`, `edit`, `bash`, `/build start`, `/git`, `/undo`, `/checkpoint`, `/restore` and `/export` for the whole process. Pi98 both omits blocked tools from the request and refuses them if the model calls them anyway. This restricts **workspace actions**, not network access or session storage. File reads can still send sensitive information to the provider. Combine `--read-only --no-session --no-project` when appropriate.

| Chat command | Effect |
| --- | --- |
| `/permissions` | Inspect mode, grants and locked policies locally. |
| `/permissions read-only` | Revoke grants and block changes and commands. |
| `/permissions normal` | Revoke grants and restore per-action review unless locked by the CLI. |
| `/permissions allow-read src/parser.cpp` | Review a file path for this conversation. Use the literal relative path, including any spaces. |
| `/permissions allow-read src/` | Review a directory subtree. A trailing slash requires a directory. Up to 64 file or subtree grants. |
| `/permissions allow-reads` | Ask once to enable the same conversation grant as `a`. |
| `/permissions trust pwd` | Confirm a single native lookup for this conversation. |
| `/permissions reset` | Revoke grants without changing the mode or clearing history. |

Only exact `pwd`, `date -u` and `uname -s` requests with no other arguments are eligible for individual trust in normal mode. They return the workspace path, UTC timestamp or OS name using native functions. No shell is started. Whitespace changes, pipelines, additional options, redirects and compound commands never inherit the grant. Every actual Bash invocation still needs approval. Grants are not restored from snapshots, settings or project files. Mode restrictions survive a new conversation; grants do not. Revoking access does not remove previous results from history.

### Native exploration

These tools work without a shell or external search programs. `path` defaults to `.` and stays relative to the starting workspace. Hidden entries, symlinks, hard-linked files and special files are excluded. They do not consult `.gitignore`.

- `ls(path)` lists immediate entries, with `/` after directory names.
- `find(pattern, path)` recursively matches file basenames. `*` matches zero or more characters and `?` matches one. For example, use `pattern: "*.cpp"` and `path: "src"`.
- `grep(pattern, path)` searches a file or directory recursively for **case-sensitive literal text** by default. Use `ignoreCase: true` for ASCII case folding or `regex: true` for POSIX extended regular expressions on individual lines. Regex case folding uses the system locale. Expressions containing `{` or backreferences are rejected. Regex skips lines of 32 KiB or more. Results show the relative path, one-based line number and original line. For a literal hit on a line too long for one result, Pi98 marks a UTF-8 excerpt of up to 1 KiB around the match instead of stopping the scan.
- Optional `grep` argument `context` (1-10; omit for none) also sends up to that many adjacent lines on **each side** of each match. Check the disclosure notice. Context rows are numbered with `-`, can repeat across matches, and do not increment offsets or match counts. Neighbors over 1 KiB or context blocks too large for a page are marked as omitted.
- All three tools support optional `include` (file basename glob), `excludeDir` (directory basename glob), `limit` and a one-based result `offset`. A truncated page can report the next offset. Reuse the same options with that offset. Each call checks permissions and traverses current paths with its own scan budget. For the same matcher within one task, `grep` can use counts from up to 512 fully scanned files to skip re-reading unchanged files entirely before the requested page. It reopens and checks each file and charges its size against the scan limit even on a hit. Changed files can shift results. Scan limits cannot be bypassed by paging. Example `grep` arguments:

```json
{"path":"src","pattern":"^error[0-9]+","regex":true,"ignoreCase":true,"include":"*.cpp","excludeDir":"generated","offset":1,"limit":25,"context":2}
```

Patterns are single-line UTF-8 strings of at most 256 bytes. Each call returns at most 200 entries or matches by default (`limit`: 1–500) and 32 KiB of result rows. Traversal visits at most 10,000 entries and descends up to 16 directory levels. Recursive `grep` scans up to 16 MiB per call. Recursive and regex searches skip non-text files and files over 1 MiB. If results are incomplete, narrow the scope or use paginated `read`.

For a large log, ask for a **literal search of one named file**. An example tool request is `{"path":"sim.log","pattern":"UVM_FATAL","context":2,"limit":5,"scanMiB":256}`. The default file ceiling is 16 MiB. `scanMiB` accepts 1-4096 for this search only; values above 16 require a separate approval on every call even with a read grant. A file exceeding the ceiling is refused, not silently searched in part. Above 1 MiB Pi98 streams 64 KiB chunks, checks the entire file for valid UTF-8 without NULs and rechecks metadata before returning a page. Even a short result page can require a full scan. Ctrl-C cancels the task. No persistent index, recursive scan expansion or extra shell command is involved.

### File and command tools

- `read` sends an approved page of a UTF-8 workspace file to the model. Use an optional one-based `offset` and a `limit` in lines. Each page is capped at 2,000 lines or 50 KiB, whichever comes first, and reports the next offset when there is more to read. No single request sends a partial line. Pi98 allocates 1-50 KiB per read before approval based on remaining context, wire space and outstanding calls. Follow the offset for more. Within a task an identical full-budget page with unchanged file identity, size and timestamps can refer to its earlier result instead of reading and sending the same text twice. Normal approval still applies. Shortening results, compaction and task completion discard this optimization.
- To speed up distant pages, Pi98 remembers up to 256 line offsets for each of eight files per task. The read cache holds metadata, not extra file bodies or approvals. It checks file identity, size, permissions and modification and status-change times before reuse. It does not persist across tasks or to disk. If file metadata can be stale on a shared filesystem, start `./pi98 --no-read-cache` to disable line offsets, unchanged-page reuse and `grep` counts. `/tools` shows the setting. This does not remove already approved text from history.
- `write` creates or replaces a file. `edit` accepts either `oldText` and `newText` or an `edits` array of 1-64 such pairs. Each nonempty `oldText` must match exactly once in the **original** file and the matches must not overlap. Ordering does not matter. A rejected or invalid batch changes nothing. Errors identify the edit by its original one-based index, distinguish missing and ambiguous matches, and name both overlapping edits. Pi98 does not send nearby source lines or guess a replacement. Read the current range or include more surrounding text before retrying. Both tools support UTF-8 files up to 1 MiB; tool argument and request limits still apply. The separate 64 KiB attachment limit applies to the whole file or the explicitly selected range.
- Each file gets one review with numbered diff hunks, two lines of surrounding context, and red deletions and green additions in color mode. Pi98 escapes non-ASCII and control bytes. If the diff is too long, an exact byte preview uses original file offsets. A change that cannot fit a 16 KiB preview is refused. After confirmation Pi98 checks the original again and publishes by atomic replacement. Paths must be workspace-relative and cannot traverse links.
- `/changes` lists the most recent 64 successful Pi98 file changes in memory, not shell actions or changes by other processes. This local list is cleared on `/new`, `/clear`, resume, fork, model selection or exit. It is not sent automatically or saved in snapshots.
- `/diff` or `/diff src/main.cpp` shows the retained Pi98 edits by task, not a Git diff or a live view of external modifications. This can expose sensitive local text. Large exports may be omitted from this display. `/undo` reverses the latest `edit`, `write` or `/export`; `/undo 3` reverses three saves, newest first. Undoing a creation deletes the file.
- `/checkpoint` marks the current undo depth. `/restore` reverses subsequent Pi98 file saves. Only one marker is active; undoing past it or evicting a required record invalidates it. The before/after journal holds up to 64 saves or 8 MiB in memory, whichever comes first, and resets with `/changes`. It never stores Bash actions or grants.
- Pi98 checks every target for external changes, reviews each inverse change, rechecks all targets after approval, and checks each again before writing. Declining any preview cancels the whole review. **Publication is per file, not an atomic transaction**: a late conflict or disk error can leave some changes reversed. Check the reported actions and `/diff`. There is no redo, shell rollback, Git reset or automatic change to model history.
- `/changes send` lets you review reversal events retained in `/changes` after `/undo` or `/restore`. Approval sends the listed paths and reversal types with the current conversation for a potentially billable text-only reply, without opening files or expanding `@` references. These are historical events, not a fresh workspace scan. The new message remains in active history. Snapshots store the slash command, not the event list, but replies and summaries may quote it.
- `bash` shows the full command before running it with `/bin/bash` from the workspace in a minimal environment. The default and maximum timeout is 30 seconds. Set `./pi98 --bash-timeout 300` for longer builds (1-3600 seconds); the model can request a shorter timeout, not raise this ceiling. The approval shows the actual limit. **Bash is not sandboxed:** an approved command can access anything your user can access. Stopping its process group cannot reverse side effects or guarantee that detached descendants stop.
- Foreground Bash commands show elapsed time and up to the first 4 KiB of escaped output on stderr. `--no-live-output` hides this progress only. Pi98 sends the exit status and up to 32 KiB of combined stdout and stderr to the model, keeping the beginning and end when truncated. A timeout still reports a result; Ctrl-C cancels instead. Output can include secrets and consume billable context.

For example, a model can request two replacements with one approval:

```json
{"path":"src/main.cpp","edits":[{"oldText":"count = 2;","newText":"count = 3;"},{"oldText":"return 1;","newText":"return 0;"}]}
```

### Local builds and diagnostics

Use `/build start make -j2` to review and launch one background Bash command while you keep chatting. This is a **user command**, not a model tool. It uses the same workspace, minimal environment and `--bash-timeout` (default 30 seconds), without live output or automatic disclosure. Builds are not sandboxed and may modify files while you work. Do not put secrets in the command. Use `/build` for status, `/build cancel` to stop the group. Timeouts work even while Pi98 waits for input. Resetting permissions, switching permission mode or model, clearing, resuming, forking or exiting stops the build and drops any uncollected output. Detached processes and earlier changes may remain.

- `/build`, `/errors` and `/log` collect finished builds. `/log list` lists the last four collected Bash or build logs (up to 256 KiB each, head and tail, memory only). `/log 2` shows page two of the latest log; `/log #3 2` selects log 3. Pages are 8 KiB before escaping. `/log clear` forgets collected logs, not a running build, previous tool results, `/details` or scrollback. Logs also clear with `/changes`.
- `/errors [#ID]` keeps up to 50 separate diagnostic previews (at most 512 source bytes each, under 32 KiB total per log) in memory before head/tail truncation. Fatal markers take priority over other errors, then `file:line:` locations. Examples include `UVM_FATAL`, `UVM_ERROR`, `Error-[`, `** Error:`, `*E,`, `*F,` and `ERROR:`. Standalone zero-count UVM error/fatal summaries are ignored. Identical complete lines share their first line number and a total such as `[x60]`; truncated lines are not merged. This is a heuristic on line prefixes, not a complete parser. Previews may contain secrets. The local list is never automatically submitted, persisted or used to open files. `/log clear` forgets them too.
- `/log #3 find undefined reference` shows up to 50 literal matches. `/log tail 100` shows the last 100 lines (1-100); `/log #3 around 15320 10` shows line 15320 and up to ten on each side (1-20). These commands use only retained text and print local previews of up to 512 source bytes per row. Numbers after `#ID:` refer to the original combined output, even across an omitted middle. A cut line can be partial. Use `/errors` to check for diagnostics missing from the retained text.
- `/errors send` reviews all retained diagnostic previews for the latest log. `/errors #3 send 45` selects the diagnostic labeled `#3:45` by original row, including from an omitted middle. `/log #3 send around 45 2` reviews the retained context only, with up to two neighbors on each side. It cannot reconstruct omitted output. `/log #3 send 2` reviews a whole page and its status. Omit `#ID` for the latest log.
- Each `send` asks before sending the displayed excerpt with the current conversation for a **text-only** explanation. Tools and file-reference expansion are disabled for that turn. This may incur charges; review the text for secrets. The excerpt stays in active history and can be sent again with later requests. Snapshots store the original slash command rather than the raw excerpt, but answers and summaries may quote it. Other log commands are local.

## License

Pi98's original code and documentation are licensed under the [MIT License](LICENSE). Copyright (c) 2026 Qing Peng. Keep the copyright and permission notice when redistributing copies or substantial portions.

The bundled [picojson](third_party/picojson/README.md) retains its own [BSD-2-Clause license](third_party/picojson/LICENSE). The standalone source script includes both full notices. The Linux archive includes `LICENSE` and `picojson-LICENSE.txt`. If you redistribute a locally built executable, include both notices with it.

## Development plans

- [Release packaging](docs/2026-12-14T151035Z-release-plan.md)
- [First chat MVP](docs/2026-12-14T151703Z-mvp-plan.md)
- [Workspace tools](docs/2026-12-14T233959Z-tools-plan.md)
- [Agent Skills](docs/2026-12-14T234115Z-skills-plan.md)
- [Paginated workspace reads](docs/2026-12-15T133224Z-paginated-read-plan.md)
- [Model transport timeouts](docs/2026-12-15T134104Z-network-timeout-plan.md)
- [In-session model switching](docs/2026-12-15T153023Z-model-switch-plan.md)
- [Default text streaming](docs/2026-12-15T160006Z-streaming-plan.md)
- [Interactive agent and inline terminal](docs/2026-12-16T154811Z-interactive-agent-plan.md)
- [Workspace exploration and tool feedback](docs/2026-12-16T161540Z-workspace-exploration-plan.md)
- [Thinking display, usage and compaction](docs/2026-12-16T163147Z-context-management-plan.md)
- [Local sessions](docs/2026-12-16T164548Z-session-plan.md)
- [Tool loop continuation](docs/2026-12-16T165139Z-tool-budget-continuation-plan.md)
- [Project awareness and file references](docs/2026-12-16T170518Z-project-awareness-plan.md)
- [Live context and task control](docs/2026-12-16T171813Z-live-tasks-plan.md)
- [Terminal rendering and task feedback](docs/2026-12-16T173726Z-terminal-rendering-plan.md)
- [Permission modes and trusted lookups](docs/2026-12-16T174207Z-permission-modes-plan.md)
- [EL6 terminal compatibility](docs/2026-12-16T174435Z-el6-terminal-plan.md)
- [Source review and offline performance comparison](docs/2026-12-16T175112Z-source-review-plan.md)
- [Interactive startup guide](docs/2026-12-16T180200Z-startup-plan.md)
- [MIT licensing and distribution](docs/2026-12-16T180717Z-mit-license-plan.md)
- [Coding workflow roadmap, v0.11-v0.14](docs/2027-01-01T031759Z-coding-workflow-plan.md)
- [Engineering workflow roadmap, v0.14.1-v0.18](docs/2027-01-01T120553Z-engineering-workflow-plan.md)
- [Reliability roadmap, v0.18.1-v0.20](docs/2027-01-01T124519Z-reliability-roadmap-plan.md)
- [Engineering task completion, v0.20.1-v0.23 and candidates to v1.0](docs/2027-01-01T133625Z-task-completion-plan.md)
- [Legacy engineering roadmap, v0.23.1-v0.25 and candidates to v1.0](docs/2027-01-02T002738Z-legacy-engineering-plan.md)

See [AGENTS.md](AGENTS.md) for development guidelines.
