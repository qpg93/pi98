# Source review and performance pass (v0.10.0)

- Add `-V` and `-v` as version-only aliases to `--version`, including grouped help, documentation and offline checks.
- Review the first-party CLI, configuration, file, terminal, session, skill, context and transport code and the source packager. Preserve C++98, release assets, workspace boundaries, approvals, partial-turn rollback and usage accounting. Do not modify vendored dependencies.
- Benchmark the feature-complete binary before changing hot paths. Use a synthetic loopback task with growing context, identical inputs and output bytes, an isolated workspace and no real configuration. Record wall time, CPU and peak RSS where available.
- Reduce redundant whole-transcript copying and serialization. Inspect UTF-8 handling and repeated rendering or polling work. Keep changes focused, test edge cases and measure again under the same conditions.
- Run offline tests and standalone builds, verify on CentOS 7 and wait for GCC and Clang CI before tagging. Report measured evidence separately from estimates and environments that were not tested.
