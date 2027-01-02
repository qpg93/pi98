# Legacy engineering roadmap, v0.23.1 to v0.25

The previous milestones shipped. Testing on CentOS 7.7 showed a one-second upload stall with curl 7.29.0 and a loopback gateway ignoring Expect, and a clipped 4,095-byte canonical line. Address those before editor and simulation work. Keep the single-script C++98 build, explicit disclosure and review, native scrollback, no retries and no new permissions or mandatory modes.

1. **v0.23.1: reliable input and transport.** Suppress curl's automatic Expect header, guard the ambiguous canonical line limit, keep malformed slash commands local, and distinguish attachments from RTL event controls, escaped mentions and fenced samples. Check both transports, UTF-8 and legacy locales, exact bytes or zero requests, and ordinary attachments and approvals.
2. **v0.24.0: editor.** Add in-memory reverse history search, vertical and word movement, selectable completion, bounded paste folding and preservation of unfinished input across replies. Keep approvals separate, drafts private, raw data intact, and plain mode usable. Exercise narrow PTYs, CJK boundaries, cancellation, restoration, queued requests and history resets. Prefer existing local previews and scrollback to hiding review text.
3. **v0.25.0: large logs and diagnostics.** Stream literal searches of explicitly selected large files in bounded, cancellable windows, without expanding recursive scans or weakening path checks. Improve simulation diagnostics, suppress zero-count summaries, group repetitions, prioritize fatal events and offer exact, approved text-only diagnostic excerpts. Test split blocks, deep matches, truncation, errors, cancellation, privacy and both command paths.

## Verification

For each milestone: smoke, loopback and PTY, standalone script, exact-commit GCC and Clang CI, separate annotated tag, published checksums and binary smoke test. Build the verified script on CentOS 7, run isolated offline fixtures with system curl, install the checked pair and compare both files. Preserve user configuration and clean staging. Neither PTYs nor CentOS 7 establish graphical IME or EL6 support.

- **v0.23.1:** Local GCC smoke, integration and standalone bundle checks passed. Stock CentOS 7.7 GCC 4.8.5 compiled the same bundle; smoke and 13 Python 2-compatible offline suites passed, including 10 encoding cases. With curl 7.29.0 the eight-request loopback fixture observed no Expect header or previous one-second wait. Tested 4,094 bytes intact, 4,095/4,096/8,192 refused in plain chat, an intact 8,192-byte pipe, bad commands, escaped references, RTL and nested fence lengths. Adjusted the live test for Python 2 flushing a deliberately disconnected pause response and reran it on both hosts. No live provider or graphical test.

- **v0.24.0:** GCC smoke, integration, standalone build and workspace benchmark checks passed. The CentOS 7.7 source build and all 13 compatible suites passed. Exercised Ctrl-R selection and cancellation, wide characters, short intervening lines, word jumps, Tab and Shift-Tab (including spaces and fuzzy paths), folded and expanded pastes, queued replies, drafts, history isolation and Ctrl-C. Corrected first reverse completion to choose the last match. Also tested opt-in `/render compact` at the line and UTF-8 byte edges, full local expansion, unchanged requests and resets. Full streaming display remains the default; no tool approval is shortened. v0.23.1 passed both CI jobs, download checks and post-install comparison on CentOS 7.

## Later candidates

- v0.26: optional review, debugging, legacy C++, RTL, UVM and timing skills.
- v0.27: offline, redacted host and configuration diagnostics.
- v0.28: longer engineering tasks, recovery and resource benchmarks. Separate scripted behavior from provider quality.
- v1.0: retain the [target verification gates](2027-01-01T124519Z-reliability-roadmap-plan.md), especially real EL6 GCC 4.4.7, curl/TLS, graphical input and CLI/session compatibility.
