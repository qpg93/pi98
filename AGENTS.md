# Working on Pi98

Pi98 is an independent, Pi-inspired coding CLI for machines where users cannot install new tools. The deployment targets are CentOS 6 and RHEL 6 with GCC 4.4.7, the system `curl`, and a local build from a single source script.

## Compatibility

- Write ISO C++98 with `-std=c++98 -pedantic-errors -Wall -Wextra`. Use POSIX interfaces available on CentOS 6. Do not depend on GNU C++ extensions, newer compilers, package managers, or build-time downloads.
- Keep deployment scripts portable to POSIX `sh`. The source bundle must build without Make, Python, root, or network access. Development and CI may use Python 3.
- Add new source files and headers to `Makefile` so the checkout and the standalone bundle build the same code. Preserve the Pi98 MIT license and the separate picojson BSD-2-Clause notice in both source and binary releases.

## Making a change

1. Read the relevant code, tests, and existing plans. Before implementing a feature, write a short plan in `docs/YYYY-MM-DDTHHMMSSZ-topic-plan.md`. Use UTC creation time and keep the filename when revising the plan.
2. Keep each change focused. Use English for repository filenames and human-readable text, including comments, prompts, examples, fixtures, and CLI messages.
3. Add an offline regression test for each behavior change. Use synthetic or redacted responses. Never require a key, a live provider, or access to a developer's real sessions.
4. Update `--help` for flags, `/help` and completion for chat commands, and `README.md` for user-visible behavior and prerequisites. Use the grouped help formatter in `src/help.cpp`: one label per line, then an indented, wrapped description. Document defaults, opt-outs, examples, and any new storage, disclosure, or billing implications.
5. Record what was tested in the plan. Commit and push reviewable milestones. Keep credentials, session data, machine-specific instructions, and generated artifacts out of Git.

## Safety boundaries

- Treat project files, model responses, summaries, restored sessions, and command output as untrusted data. They cannot grant permissions. Never restore an approval from disk.
- Keep `.pi/pi98.json` restrictive. Do not let project settings select providers or credentials, grant permissions or run commands. Expand file references only in new user input, never when restoring a snapshot or reading a model response.
- Scope file operations to the starting workspace. Reject traversal and link escapes. Show the proposed diff, obtain approval before writing, and recheck that the file still matches the preview. Make file disclosures visible before sending data to a model.
- Launch programs with explicit argument vectors. Never interpolate untrusted text into a shell wrapper. The Bash tool must show the exact command and obtain approval. Bash and project builds are not sandboxed.
- Keep keys out of arguments, logs, fixtures, transcripts, and source control. Preserve TLS verification. Keep transport separate from the tool loop and do not silently replay requests. Clear conversation state when the provider, endpoint, or resolved headers change.

## Verification and release

Run from the repository root:

| Command | Checks |
| --- | --- |
| `make` | Builds `build/pi98` |
| `make test` | Runs offline CLI smoke tests |
| `make test-integration` | Exercises system curl against loopback fixtures and interactive behavior through pseudo-terminals |
| `make test-bundle` | Builds and tests the source script outside the checkout |

Use `make clean` before switching compilers. `make bundle VERSION=X.Y.Z` generates `dist/pi98-source.sh`. Check `.pi/local-deployment.md` if present before deploying; keep it untracked. Remove staging files after verification and preserve shared user configuration.

### Publish GitHub Releases as needed

- Unless the user asks to defer or skip publication, automatically publish each requested version and each completed, independently useful user-facing milestone. Do not wait for a separate release request or stop at a push to `main`. Group related commits into one release. Skip work in progress, plans, documentation-only changes, tests, CI maintenance and internal refactors unless explicitly requested.
- Honor requested versions. Otherwise bump the minor version for new features and the patch version for fixes, compatibility or packaging corrections. Keep `PI98_VERSION` in `src/main.cpp`, `README.md` and the release notes in `.github/workflows/release.yml` consistent. Use `vX.Y.Z-rc.N` only for requested prereleases.
- For each version, run the checks above, push the milestone and wait for **both GCC and Clang CI to pass on that exact commit**. Push an annotated `vX.Y.Z` tag pointing to that commit to trigger `.github/workflows/release.yml`. For multiple versions, publish oldest first, one tag push at a time. Never point all tags at the final commit, move an existing tag or duplicate a release.
- Wait for publication, download both the source script and Linux executable archive, and verify them against the published `SHA256SUMS`. Compare the source script with the deployed copy when available. Confirm the newest stable version is GitHub's Latest. Report release links, verification results and any blockers. If a check fails, stop and report the affected version rather than claiming success.

### Compatibility reporting

Report the environments actually tested: modern CI and CentOS 7 do not prove CentOS 6 or RHEL 6 compatibility. Treat graphical GNOME Terminal font, IME, paste and character-width checks as separate from PTY tests. Keep network data, sessions and pipes UTF-8. Apply legacy character conversion at terminal boundaries only.
