# Engineering workflow roadmap: v0.14.1 to v0.18.0

The v0.11-v0.14 workflow is shipped. The next acceptance test is a long, reviewable task: inspect a project without overflowing a request, change several files, diagnose a build, and continue from a visible plan. Each milestone must keep C++98, offline builds and explicit disclosure and action approvals.

1. **v0.14.1 — recoverable limits.** Reject incomplete answers in SSE and buffered chat, without saving or replaying them. Keep oversized tool batches usable by reducing bulky result bodies, preserving complete call/result pairs, the current user request and action status. Cover three 50 KiB reads with a 32K window, 21 reads against the wire limit and a failed continuation after a change.
2. **v0.15.0 — context management.** Budget reads before execution and share space among results. Prefer recent changes and necessary excerpts to duplicate pages. Add a local `/context` breakdown with clearly labeled estimates. Preserve paging, approval, opt-outs and normal small calls.
3. **v0.16.0 — multi-file review.** Bound the in-memory journal by count and bytes. Group changes by task, show `/diff [path]`, support repeated `/undo`, `/checkpoint` and `/restore`. Check all targets for conflicts before restoring and recheck each before publication. Require review for each file. Never promise cross-file atomicity or shell rollback.
4. **v0.17.0 — build diagnostics.** Retain several bounded command logs, parse file/line diagnostics, support `/errors`, log search, individually approved log excerpts and a user-controlled background build with timeout, cancellation and cleanup. Never start a command from stored data or follow paths from logs.
5. **v0.18.0 — progress without modes.** Follow Pi's minimal agent design. Keep planning, feedback and implementation in ordinary conversation. No Plan/Act switch, keyword classifier, required planning phase, implicit execution or new authority. Let `/tasks` display the latest ordinary Markdown checklist from a completed answer. Keep it inert across compaction, fork and resume. Optional workflow conventions belong in skills or instructions. The existing read-only policy and individual approvals remain independent of user intent.

## Verification and release

Use isolated synthetic loopback and PTY tests per milestone, grouped help and completion, README and release notes. Run `make`, smoke, integration and standalone source tests. Push separate commits, wait for green GCC and Clang CI for each exact SHA, then tag and verify the GitHub releases in order. Verify downloads against SHA256SUMS and compare the source with the tagged build. Keep deployment, EL6 and graphical-terminal checks separate. The next candidates after this tranche are narrower read grants (v0.19), compatibility and performance review (v0.20), then the v1.0 stability gate.

## Results

- **v0.14.1:** GCC smoke, integration and standalone bundle tests passed. The 3-page and 21-page oversized cases now finish, both transports reject length and filter stops, and a continuation after a truncated reply preserves a single approved write. Revised the v0.18 design to avoid any Plan/Act mode.
- **v0.15.0:** Local GCC smoke, integration and standalone bundle tests passed. Both oversized scenarios now return complete lines with continuation offsets. Verified duplicate reads still prompt without a grant, a file changed during approval is rejected, and `/context` stays local and clears with the conversation.
- **v0.16.0:** Local GCC smoke, integration and standalone bundle tests passed. Checked cancellation during review, multi-file and repeated same-file reversals, refusal of stale targets, read-only enforcement, journal eviction and checkpoint expiration after five edits to a large file.
