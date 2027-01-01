# Engineering task completion, v0.20.1 to v0.23

The v0.18.1-v0.20 milestones shipped. The next measure of progress is whether a coding task can finish after a mismatch, rollback, long log or budget stop. Keep ordinary conversation, explicit approvals, isolated sessions and the standalone C++98 build. Do not add a planning mode, daemon or automatic retries.

1. **v0.20.1: compaction.** Avoid double escaping transcripts. Keep source roles, call IDs and outcomes as untrusted data; budget the actual summary request, preserve complete recent turns when possible and leave history intact on failure. Prefer one summary, never silently split into paid calls. Reproduce the two 35,100-byte JSONL attachments at 32K in both transports, manual and automatic paths, then send another 16,000 bytes.
2. **v0.21.0: tool quality.** Improve tool selection guidance and indexed edit failures without revealing surrounding file text, guessing replacements or changing exact-match review. Detect equivalent JSON argument objects across complete consecutive batches, preserving meaningful argument and call order. Test mismatch recovery, repeated searches and changed arguments.
3. **v0.22.0: task continuity and cost.** Introduce opt-in request and token budgets, including summaries, distinguish estimates from provider reports and expose task usage. Preserve completed actions at a cap, allow explicit continuation without bypassing tool ceilings or replaying effects. Offer reviewed, optional synchronization of local reversals. Benchmark an offline multi-step task; do not infer model quality from a scripted gateway.
4. **v0.23.0: large files and diagnostics.** Allow explicit bounded line attachments from large files without lifting the whole-file cap. Add bounded context to searches and log inspection, and keep a limited set of diagnostics independently of head/tail truncation. No implicit disclosure, path following or execution from logs. Test deep ranges, scan limits, command output and background builds.

## Verification

Each version gets offline smoke, loopback/PTY and standalone bundle checks, updated documentation, then separate GCC and Clang CI on the release commit before its annotated tag. Verify both downloads and compare the published script with the tagged source. Keep real EL6 and graphical terminal checks separate and start them when hosts become available.

- **v0.20.1:** GCC 14.2 smoke, loopback/PTY integration and the standalone bundle passed. Two JSONL files of 35,100 bytes each now take one summary request at 32K in both transports with automatic and manual compaction, followed by a successful 16,000-byte attachment. Also tested a shorter complete prefix selected locally, zero requests for an irreducible turn, cancellation, invalid summaries and mid-task call/result preservation.

- **v0.21.0:** GCC smoke, integration and bundle checks passed. Streamed and buffered tests distinguish failed item 2/2 and overlapping original indices, repair an edit via a separately approved targeted read, and keep nearby private text out of the transcript. Reordered keys stopped a third equivalent batch; different offsets and reordered calls completed. Scripted results do not measure real-model tool selection.

- **v0.22.0:** GCC smoke, integration and bundle tests passed. Verified both transports, invalid CLI values, zero-send preflight, reported vs estimated totals, explicit output caps, summaries, declined extensions, continuation after a save, tool-free completion under a hard call ceiling, and reviewed reversal notices without attachment expansion. Corrected a test expectation: a new task resets its allowance but still pays for prior history until cleared. Five scripted GCC runs per version verified seven requests, eight calls, three saves and one failed then successful syntax check. Median elapsed time and Pi98 peak RSS were 0.146 s / 4,840 KiB on v0.21.0 and 0.138 s / 4,852 KiB on v0.22.0; normalized request size stayed at 41,997 bytes. This is a local control-flow check, not a speed or billing guarantee. Both earlier releases passed GCC/Clang CI and download verification.

## Later candidates

- v0.24: terminal history search, multiline drafts, paste, completion and compact review with plain fallback.
- v0.25: optional skills for reviews, debugging, legacy C++, RTL and simulation workflows.
- v0.26: consolidate local diagnostics without revealing credentials or contacting providers by default.
- v1.0: retain the [compatibility and validation gates](2027-01-01T124519Z-reliability-roadmap-plan.md), including GCC 4.4.7, system curl, graphical IME and session/CLI compatibility.
