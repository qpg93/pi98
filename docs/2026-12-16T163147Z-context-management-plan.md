# Thinking display, usage and conversation compaction (v0.5.0)

**Status:** Implemented for v0.5.0. The source bundle passed loopback tests on CentOS 7.7 with GCC 4.8.5 and curl 7.29.0, including usage, thinking, compaction, cancellation, rollback and terminal integration. CentOS 6 remains unverified.

## Display and counters

- Keep thinking hidden by default. `--show-thinking` and `/thinking on|off` control display only. Show only provider-returned text fields (`reasoning_content` or `reasoning`) on stderr, filtered like the answer. Never synthesize reasoning, change provider reasoning settings, save it in history or include it in summaries. Preserve stdout for answers in one-shot mode.
- Read OpenAI-style `usage` in buffered JSON and SSE, including a final usage-only chunk. Request `stream_options.include_usage` for chat and `--usage` unless `compat.supportsUsageInStreaming` disables it (model overrides provider). No retries. Count a response once, including intermediate tool steps and compaction. Do not fabricate missing token counts.
- `/usage` shows last request, cumulative reported tokens and missing reports. `--usage` also prints usage to stderr. Display the last normal request's total relative to the model's optional `contextWindow` in the editor. This is a snapshot, not a tokenizer or a bill. Clear accounting on `/clear` and model selection.

## Compaction

- `/compact` summarizes completed older turns with the selected model and no tools. Keep up to two recent whole user turns, never split a tool call from its results, and fold previous summaries into the next one. Keep generated summaries at conversation level, never as system instructions or permissions. Do not persist history.
- Before a new prompt, compact automatically at 32 user turns, 768 KiB of serialized history or 80% of a known context window. Announce this additional potentially billable request. `--no-auto-compact` disables automatic requests, not manual compaction. No automatic replay after provider errors. Keep the existing 1 MiB request cap.
- Validate a complete bounded text summary before swapping histories. Reject tool calls, incomplete responses and unusable summaries. Failure or cancellation preserves the original history and does not send a pending prompt. Do not change read grants or approve actions during compaction.

## Tests and rollout

- Exercise both response modes with synthetic reasoning, usage, tool loops, history isolation, multi-stage compaction, cancellation, failures and automatic thresholds. Check commands, completion, status and clean output on a pseudo-terminal.
- Run strict C++98 builds, offline tests and source bundle checks. Verify on CentOS 7 with stock GCC and curl, deploy verified artifacts and clean staging. Run GCC/Clang CI before tagging and verify release hashes. Do not infer CentOS 6 support from these tests.
