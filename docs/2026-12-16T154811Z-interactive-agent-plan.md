# Interactive agent and inline terminal plan

**Status:** First milestone implemented for v0.2.1. Verified with the source bundle on CentOS 7.7 (GCC 4.8.5, curl 7.29.0) using loopback fixtures and a live DeepSeek read of a synthetic file through a temporary SOCKS tunnel. The v0.3.0 inline editor passed pseudo-terminal tests on CentOS 7.7 with its stock compiler and curl. Manual GNOME Terminal IME and scrollback checks and CentOS 6 verification are still pending.

## Reference and constraints

Pi's [CLI](https://github.com/earendil-works/pi/blob/a6ff98767c77d03043fdce16a38b0cf400441583/packages/coding-agent/docs/cli.md) enables read, bash, edit and write by default. Its security documentation distinguishes startup resource trust from tool permissions. Bash can affect anything the account can access. Pi98 must keep changes reviewable and must not silently grant unsandboxed shell access or transmit workspace files just because a model asks.

## First milestone: defaults without a streaming regression

- Enable workspace tools for terminal chat and terminal one-shot prompts when stdin, stdout and stderr are terminals. Retain `--tools` for explicit use. Provide `--no-tools` for text-only models and sessions. Keep pipes and redirects text-only by default. Do not enable automatic skill discovery for the model by default.
- Keep streaming enabled. Assemble OpenAI-style tool deltas by index while displaying answer text, never partial arguments. Require a complete tool finish reason, `[DONE]`, valid transport status and a validated batch before dispatch. Do not retry. Preserve the eight-call limit, cancellation and `--no-stream` compatibility.
- At the first workspace read, offer one read, all eligible non-hidden workspace reads for this conversation, or deny. Announce each outgoing page even under a grant. Clear the grant on `/clear`, model selection or exit. Do not persist it or extend it to skill files, commands or changes. Preserve path restrictions and reject links. Approval prompts accept `y` or `yes`; Enter denies. Show exact changes or commands before requesting approval. Never accept queued prompt input as an approval.
- Test with loopback SSE and pseudo-terminals: interleaved calls, early text, truncation, cancellation, failed finish, replays, grant scope, explicit denial, write review, no-tools and redirected input. Build the source script on CentOS 7 with stock curl. Run GCC and Clang CI before publishing.

## Following milestone: GNOME Terminal inline UI

Pi's regular terminal mode leaves scrollback to the terminal, coalesces redraws and places the hardware cursor at the edit point for input methods. Reuse these principles, not its runtime. Keep the transcript append-only and redraw only the active editor and status lines. Use POSIX termios and ANSI sequences, not an alternate screen or a new library.

1. Separate input, rendering and approvals from the chat loop. Show the current model, workspace, stream mode and read grant. Keep plain output for pipes, `TERM=dumb` and an explicit fallback. Restore terminal state before approvals and on exit, suspension and errors.
2. Implement bounded in-memory history, cursor editing, UTF-8 character boundaries, locale-aware column widths, multiline input, bracketed paste and slash-command completion. Keep pasted data separate from approvals. Handle narrow windows and resize without clearing scrollback.
3. Exercise editing, paste, cancellation and terminal restoration with a pseudo-terminal. Check CJK input and scrollback manually in GNOME Terminal. Do not infer CentOS 6 compatibility from a CentOS 7 run.

### v0.3.0 interaction contract

- Enable the inline editor for interactive UTF-8 terminals with a usable window size. Keep `--plain`, dumb terminals, redirected streams and one-shot prompts free of UI controls. Respect `NO_COLOR`.
- Use Enter to submit, Ctrl-J to insert a newline, Tab to complete slash commands, Up/Down for history, Ctrl-C to clear the draft and Ctrl-D on an empty draft to exit. Bound drafts and keep history in memory only. Reset recall on `/clear` and model selection so recalled prompts do not cross destinations.
- Keep terminal echo and canonical input restored outside editing. Treat bracketed paste as text, never as a sequence of commands or approval answers. Preserve the real cursor for IMEs, avoid the alternate screen, and show the stream wait state only until text or a tool arrives.
- Run offline PTY tests in both modes, including a resize, a split UTF-8 character, paste, grant prompts, interruption and exit. Verify the source bundle on CentOS 7, run CI, and verify published checksums.
