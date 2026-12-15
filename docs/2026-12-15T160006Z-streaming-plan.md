# Default text streaming

**Status:** Implemented and verified on CentOS 7.7 with GCC 4.8.5 and curl 7.29.0. The loopback fixture verified early output, cancellation, error handling, and history retention. A live DeepSeek hello through a temporary SOCKS tunnel also completed with streamed output.

## CLI behavior

- Stream text by default for interactive chat and one-shot prompts. `--no-stream` selects the existing buffered mode for endpoints that do not support SSE. Do not reissue a failed request in another mode automatically.
- `--tools` keeps the existing buffered tool loop and tells the user which mode is active. Reject explicit `--stream --tools` instead of dropping tools or silently changing modes. Streamed tool calls and reasoning display are out of scope.
- Ctrl-C cancels the current streamed request and returns to the interactive prompt. Keep only successfully completed turns in history. One-shot cancellation exits with status 130.

## Transport and display

- Use the system curl with `--no-buffer` and `--include` so older curl releases do not buffer a separate header dump until completion. Verify the HTTP status and `text/event-stream` content type before displaying deltas. Keep the existing credential handling, TLS verification, timeout limits, and no-retry policy.
- Parse SSE data across arbitrary transport chunks, CRLF line endings, comments, and multiline events. Display each valid text delta immediately. Ignore reasoning deltas, reject unexpected tool calls, and require an explicit `[DONE]` event before adding the final reply to history. Keep response and event sizes bounded, and never print untrusted HTTP error bodies as assistant text.
- Keep the terminal in its existing input mode. This release does not implement a new TUI, new providers, or proxy configuration.

## Verification and rollout

1. Use a local endpoint that holds the final event until the test sees the first text delta. Test truncation, HTTP errors, cancellation, text history, and the `--no-stream` and `--tools` modes.
2. Run GCC and Clang CI. Compile the same source bundle with `-std=c++98 -pedantic-errors` on the CentOS 7 VM and run the streaming fixture with its existing curl. Deploy the verified build in the fixed host directory and clean the temporary staging files. Publish v0.2.0 and record what was actually tested.
