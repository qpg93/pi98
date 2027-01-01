# Reliability roadmap after v0.18.0

The v0.18.0 loopback baseline for a 32,000-token window and three 50 KiB files was inconsistent: paged tool reads used about 66%, but whole `@` attachments reached about 125% and were sent unless `maxTokens` was also set. A single `a` grant also covers unrelated non-hidden subtrees. Fix these user-facing boundaries before expanding the tool set. Keep strict C++98, standalone offline builds and normal conversation without Plan/Act modes.

## Current tranche

1. **v0.18.1 — request budgets.** Check the serialized request, including prompts, project text, skills, history and tool definitions, against a configured context window even with provider-default output. Leave reply space. Explain attachment costs and allow explicit line selection instead of silently clipping files. Preserve the separate 1 MiB wire bound, fallback estimates, explicit approvals, rollback and no automatic retries.
2. **v0.19.0 — scoped read approvals.** Offer exact files, directory subtrees and current-task reads alongside one-off and conversation approvals. Share the decision across reads, searches and attachments. Display scope, require explicit terminal consent, support inspection and revocation, and never persist grants. Keep hidden paths, links, traversal, project settings, skills, changes and shell commands outside these grants.
3. **v0.20.0 — large projects.** Benchmark real tool paths on synthetic files and trees before optimizing. Prioritize repeated deep reads, paged searches and completion. Bound memory, invalidate stale accelerators, preserve disclosure and cancellation, and compare returned bytes, work, latency and peak memory. Do not introduce a persistent index, daemon, network or extra runtime dependency.

## Candidates after field feedback

- **v0.21:** Improve tool selection, edit mismatch feedback and stale-result handling. Evaluate opt-in request and token budgets against complete tasks.
- **v0.22:** Improve terminal history search, multiline paste, completion and compact review, keeping native scrollback and the plain fallback.
- **v0.23:** Exercise reusable skills for review, debugging, legacy C++ and optional RTL or simulation workflows, not mandatory core modes.
- **v0.24:** Consolidate local diagnostics and deployment guidance without revealing secrets or making network calls by default.
- **v1.0 gate:** Require genuine CentOS 6 and RHEL 6 GCC 4.4.7 builds, system curl TLS and streaming checks, separate graphical terminal/IME checks, resource and recovery baselines, permission and session isolation, documented CLI/configuration/session compatibility and verified standalone releases. Begin target validation as soon as machines are available. Modern CI and CentOS 7 cannot substitute for it.

## Verification and results

For each milestone run offline smoke, loopback/PTY integration and standalone bundle checks. Verify the release commit with GCC and Clang CI before a separate annotated tag. Publish in order, verify checksums and compare the downloaded script with the tagged source. Record measured results and untested environments here.

- **v0.18.1:** GCC 14.2 smoke, integration and standalone bundle checks passed locally. With three 50 KiB attachments in a 32,000-token window the loopback server received zero requests in both transports, with and without an explicit output cap. Exact line selections succeeded without sending unselected lines. Checked invalid ranges, quoted names, project and skill text, output headroom, provider defaults and a one-shot pipe. Kept the 1,000-token threshold test text-only and used a 4,000-token window for tool fixtures because the tool schema alone exceeds 1,000 estimated tokens. GCC and Clang CI and both v0.18.1 release downloads passed verification.
- **v0.19.0:** GCC smoke, integration and standalone bundle checks passed locally. PTY and synthetic gateway checks cover single-file grants shared by attachments and tools, directory boundaries, mixed attachments, task expiry and pause, grant reset, fork/resume and model changes. A file replaced by a directory did not authorize recursive search. Hidden, linked and traversing paths, writes and Bash could not inherit a grant. GCC and Clang CI and both v0.19.0 release downloads passed verification.
- **v0.20.0:** Clean GCC 14.2 and Clang 19.1 builds passed smoke, loopback/PTY integration and standalone bundle checks. Regression cases cover nonsequential CRLF pages, replacement at equal size and mtime, approval even on a cache hit, matcher and file changes, the 16 MiB logical scan limit, `--no-read-cache`, fuzzy completion, local result shortening and SIGINT without sending partial results or executing later calls. A separate seeded comparison of 48 reads and 48 searches returned identical results with caching on and off.

### Local workspace measurements

`python3 tests/bench_workspace.py BEFORE AFTER` alternated the v0.19.0 and v0.20.0 GCC builds for five runs each. The benchmark verified the requested line numbers, matching rows and completion target before comparing results. Each cell shows the median before and after. `rchar` counts bytes returned by reads in the Pi98 process, not disk traffic. The workload uses loopback responses, not a live provider.

| Synthetic task | Seconds | `rchar` bytes | Peak RSS (KiB) |
| --- | ---: | ---: | ---: |
| 16 pages near line 1,900,000 of a 32 MiB file | 0.323 → 0.086 | 486,592,340 → 30,625,620 | 4,868 → 4,880 |
| 16 grep pages across 16 files | 0.275 → 0.093 | 158,435,010 → 32,606,970 | 6,840 → 6,860 |
| 12 fuzzy completions in a 5,001-file directory | 0.119 → 0.034 | 288 → 288 | 5,008 → 4,564 |

These timings are machine-specific. The completion shortcut requires directory entries that report file types. The task-local metadata cache assumes reliable timestamps; disable it on filesystems with stale metadata. No CentOS 6, RHEL 6 or graphical terminal validation is implied.
