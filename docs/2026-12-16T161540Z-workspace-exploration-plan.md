# Workspace exploration and tool feedback (v0.4.0)

**Status:** Implemented for v0.4.0. The source bundle passed the native search, tool permission, terminal, streaming and model switching fixtures on CentOS 7.7 (GCC 4.8.5, curl 7.29.0). A live DeepSeek request through a temporary SOCKS tunnel used `ls`, `find` and `grep` with one read grant and returned the expected synthetic marker. CentOS 6 verification is pending.

## User experience

- Offer native `ls`, `find` and `grep` alongside the existing workspace tools in both streaming and buffered chat. Prefer these read-only tools to Bash for normal exploration. Keep `--no-tools`, the text-only pipe default and explicit approval for writes, skill resources and commands.
- `ls` lists a directory, `find` recursively matches file basenames using `*` and `?`, and `grep` recursively searches UTF-8 files for a case-sensitive literal, returning path, line number and matching line. An optional workspace-relative `path` defaults to `.`. Use bounded results, stable ordering, and explicit notices for incomplete searches.
- Before sending names or matches, show the scope and query. The existing `a` grant covers these non-hidden reads until `/clear`, a successful model selection or exit. Skip hidden entries, links and special files even with a grant. Open directories and files by descriptor without following symlinks. Do not run a shell or external search program.
- Display a concise local result, elapsed time and success/denial/failure status for each call on stderr. Never include raw tool results or unescaped terminal controls in status text. Show a bounded red/green line diff before applying a change; retain explicit approval, exact byte disclosure and stale-file checks. Respect `NO_COLOR`, `--plain` and noninteractive output.
- `/tools` reports available tools, read permission and call budget locally. `--max-tool-calls N` sets a per-turn budget from 1 to 64, default 8. Enforce it across all batches, including streamed calls, before dispatch. Count conversation turns independently of tool messages.

## Verification and rollout

- Add offline loopback and pseudo-terminal coverage for search semantics and limits, denied disclosures, shared permissions, symlinks and hidden paths, approval isolation, escaped and colored diffs, command completion and tool budgets. Keep request and file size limits intact.
- Build the source script on CentOS 7 with stock GCC and curl. Check streaming tool use and terminal output against synthetic fixtures, deploy verified artifacts to the fixed directory, and clean staging. Run GCC and Clang CI before tagging. Verify release checksums and compare the deployed source bundle. Do not infer CentOS 6 compatibility from these tests.
