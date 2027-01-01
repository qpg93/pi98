# Coding workflow roadmap (v0.11.0 through v0.14.0)

1. **v0.11.0: edit and review.** Keep the single replacement API and add up to 64 original-relative, unique, nonoverlapping edits. Review separated changes with line numbers and context, preserve the bounded exact-byte fallback and use one confirmation and atomic replacement. Increase the file limit for mutations only. Keep a bounded local `/changes` record.
2. **v0.12.0: command feedback.** Let the user set a command ceiling, keep per-call approval and timeouts, show elapsed time and bounded escaped live output, and retain head/tail output and local log pages in memory. Test interruption and truncation without running a real build from a model.
3. **v0.13.0: project navigation.** Add lightweight exclusion rules, per-call file and directory filters, optional regex and case folding, result pagination and fuzzy reference completion. Keep traversal and output bounded and disclosure explicit. Do not run Git, grep or a shell to search.
4. **v0.14.0: local history.** Add `/sessions` search, `/rename`, `/fork`, reviewed Markdown `/export` and a guarded single-step `/undo`. Project only the same completed conversation text as snapshots. Never persist undo data, command output or grants. Reject stale undo targets, unsafe paths and mutations in read-only mode.

## Verification

For each milestone add isolated offline loopback/PTY cases and update grouped help, completion, README and release notes. Exercise strict GCC and Clang builds, `make test test-integration test-bundle`, clean builds between compilers, and check the resulting version. Record results below. Keep release tagging, artifact verification, legacy system and graphical terminal checks separate from local testing.

- **v0.11.0:** Local GCC 14.2 smoke, integration and standalone source bundle tests passed. A three-hunk edit of a 78 KB file took one approval. Fixtures covered denial, stale contents, missing/ambiguous/overlapping matches, permissions and local history reset. A separate deterministic loopback check reconstructed 125 synthetic file revisions from their rendered hunks. GCC/Clang CI run 53081660672 passed.
- **v0.12.0:** Local GCC 14.2 smoke, integration and standalone source bundle tests passed. Tests checked a raised and rejected timeout, exit status, stderr, escaped output, 40,000- and 500,000-byte logs, paging, quiet mode and SIGINT during a command with no subsequent dispatch or request. GCC/Clang CI run 53081965656 passed.
- **v0.13.0:** Local GCC 14.2 smoke, integration and standalone source bundle tests passed. Added two-page regex and literal searches, direct/subtree exclusions, invalid filters, ignored generated files, unsafe ignore-file rejection, project opt-out, and fuzzy completion followed by normal attachment review.
