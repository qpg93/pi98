# Source review and performance pass (v0.10.0)

- Use `-V` for `--version`. Reserve `-v` for `--verbose` to prevent collisions. Show bounded numeric request diagnostics on stderr only, without recording prompts, output, URLs, headers, tool arguments or credentials. Add grouped help, documentation and offline checks.
- Review the first-party CLI, configuration, file, terminal, session, skill, context and transport code and the source packager. Preserve C++98, release assets, workspace boundaries, approvals, partial-turn rollback and usage accounting. Do not modify vendored dependencies.
- Benchmark the feature-complete binary before changing hot paths. Use a synthetic loopback task with growing context, identical inputs and output bytes, an isolated workspace and no real configuration. Record wall time, CPU and peak RSS where available.
- Reduce redundant whole-transcript copying and serialization. Inspect UTF-8 handling and repeated rendering or polling work. Keep changes focused, test edge cases and measure again under the same conditions.
- Run offline tests and standalone builds, verify on CentOS 7 and wait for GCC and Clang CI before tagging. Report measured evidence separately from estimates and environments that were not tested.

**Status:** Released as v0.10.0 (4aae22b). CentOS 7, GCC/Clang CI 49865937447 and release 49866578059 passed. Both assets matched the published SHA256SUMS and the source script matched the deployed copy. No graphical EL6 test was performed.

## Results

Reviewed the first-party source and the bundle generator. The largest repeated work in a long chat was deep-copying and serializing the same history for the meter, request body, limit checks and successful commit. The request now serializes each message directly into its output string, derives its input estimate from that buffer and tracks the encoded length of additions. Successful turns transfer ownership of history without another deep copy. Steering remeasures edited history. A separate working copy still protects rollback. The SSE path retains a short tail for curl reporting rather than the complete wire body, while counting every received byte against the limit. Repaints are throttled, and oversized search lines are rejected before building a large display string.

`PYTHONDONTWRITEBYTECODE=1 python3 tests/bench_chat.py /path/to/before /path/to/after` alternated five runs of each GCC 14.2 `-O2` build on Debian 13, using 24 buffered turns, a PTY, loopback curl, no tools or session writes, and 24480-byte synthetic answers. The before binary was built from the feature-complete code at 440953b. The two outgoing request sequences had identical SHA-256 digests.

| Median | Before | After | Reduction |
| --- | ---: | ---: | ---: |
| Wall time | 0.450 s | 0.317 s | 29.6% |
| CPU including children | 0.417 s | 0.286 s | 31.4% |
| Pi98 peak RSS (VmHWM) | 8340 KiB | 7072 KiB | 15.2% |

These are local client-side measurements, not provider speedups or EL6 performance claims. The smoke, integration and source bundle tests passed locally, including redacted verbose output, a long SSE response and steering during a live request.
