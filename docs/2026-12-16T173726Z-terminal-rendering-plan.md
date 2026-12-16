# Terminal rendering and task feedback (v0.9.0)

**Status:** Released as v0.9.0 (a96ceb2). CentOS 7, GCC/Clang CI 49862423834 and release 49863126215 passed. Both download hashes and deployed source matched. Local GCC tests passed, including the source bundle and PTY fixtures for split fences, control sequences, colors, opt-outs, prices and preview clearing. Keyword highlighting is best effort across token splits.

- Add lightweight Markdown, table, diff and code highlighting to color chat. Preserve original text, live delivery, copyable source and native scrollback. Keep provider escapes inert, use no new packages and leave plain, piped, one-shot and NO_COLOR output unstyled. Support `--no-render` and `/render on|off`.
- Keep tool activity compact and expose bounded, escaped local previews through `/details`. Do not persist preview data; clear it on conversation and model changes. Show a readable status and usage meter, including estimated cost only if model prices and token data are present. Emphasize returned thinking separately without synthesizing it.
- Test streamed and buffered formatting, split chunks, control characters, plain fallback, cost availability and preview lifecycle through offline PTYs. Run strict builds, source bundle and CentOS 7 verification, GCC/Clang CI and release asset comparisons.
