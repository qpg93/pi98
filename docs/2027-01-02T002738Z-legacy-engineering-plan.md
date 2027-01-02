# Legacy engineering roadmap, v0.23.1 to v0.25

The previous milestones shipped. Testing on CentOS 7.7 showed a one-second upload stall with curl 7.29.0 and a loopback gateway ignoring Expect, and a clipped 4,095-byte canonical line. Address those before editor and simulation work. Keep the single-script C++98 build, explicit disclosure and review, native scrollback, no retries and no new permissions or mandatory modes.

1. **v0.23.1: reliable input and transport.** Suppress curl's automatic Expect header, guard the ambiguous canonical line limit, keep malformed slash commands local, and distinguish attachments from RTL event controls, escaped mentions and fenced samples. Check both transports, UTF-8 and legacy locales, exact bytes or zero requests, and ordinary attachments and approvals.
2. **v0.24.0: editor.** Add in-memory reverse history search, vertical and word movement, selectable completion, bounded paste folding and preservation of unfinished input across replies. Keep approvals separate, drafts private, raw data intact, and plain mode usable. Exercise narrow PTYs, CJK boundaries, cancellation, restoration, queued requests and history resets. Prefer existing local previews and scrollback to hiding review text.
3. **v0.25.0: large logs and diagnostics.** Stream literal searches of explicitly selected large files in bounded, cancellable windows, without expanding recursive scans or weakening path checks. Improve simulation diagnostics, suppress zero-count summaries, group repetitions, prioritize fatal events and offer exact, approved text-only diagnostic excerpts. Test split blocks, deep matches, truncation, errors, cancellation, privacy and both command paths.

## Verification

For each milestone: smoke, loopback and PTY, standalone script, exact-commit GCC and Clang CI, separate annotated tag, published checksums and binary smoke test. Build the verified script on CentOS 7, run isolated offline fixtures with system curl, install the checked pair and compare both files. Preserve user configuration and clean staging. Neither PTYs nor CentOS 7 establish graphical IME or EL6 support.

## Later candidates

- v0.26: optional review, debugging, legacy C++, RTL, UVM and timing skills.
- v0.27: offline, redacted host and configuration diagnostics.
- v0.28: longer engineering tasks, recovery and resource benchmarks. Separate scripted behavior from provider quality.
- v1.0: retain the [target verification gates](2027-01-01T124519Z-reliability-roadmap-plan.md), especially real EL6 GCC 4.4.7, curl/TLS, graphical input and CLI/session compatibility.
