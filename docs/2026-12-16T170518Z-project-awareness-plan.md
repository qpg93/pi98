# Project awareness and file references (v0.7.0)

**Status:** Implemented for v0.7.0. The local GCC build passed smoke, loopback, PTY and standalone bundle tests. The project fixture passed on CentOS 7 with stock GCC 4.8.5, curl 7.29.0 and system Git. CLI help was checked locally at 40, 60, 80 and 120 columns; chat help was checked at 46 columns. No CentOS 6 or graphical terminal claim.

## Scope and trust

- In terminal tool mode, discover the starting workspace's `AGENTS.md`. Before the first model request, show its path and size and ask whether to send it as untrusted project context. Declining still allows the prompt. Do not search parent directories or load hidden project resources as credentials or executable code. Reset the choice on a new conversation, restored session or new provider route.
- Read only an optional workspace `.pi/pi98.json`, without following links. Allow a small set of flags to turn off project context, file mentions and Git status, and an optional lower tool-call limit. Reject unknown fields. A project cannot enable permissions, change a model destination, set credentials, execute commands or change the session store. `--no-project` disables project integration. Keep pipes and text-only runs free of implicit file reads.
- Support `@path` and quoted `@"path with spaces"` references with local Tab completion. Do not treat email addresses as references. Reject traversal, hidden paths, links, special files, excessive sizes and invalid text. Show what is sent and use the existing workspace read approval rules. Never expand saved prompts again on resume or store expanded attachments as original prompts.
- Show the Git branch and change status in the editor when available. Read `.git/HEAD` directly for the branch; `/git` requests a one-time local status snapshot and clears it on the next prompt. Do not silently execute repository code. Use bounded local inspection and require explicit permission before running any Git status command that can invoke repository helpers. Keep status local, optional and independent of model requests. Remain usable without Git.

## Verification

- Exercise project enablement and opt-out, prompt placement and isolation, permissions, unsafe files, completion, session projection, Git status and unavailable Git in offline pseudo-terminal tests. Update grouped CLI and chat help, completion, usage examples, configuration, security notes and rollout instructions in English.
- Build the standalone bundle with strict C++98 on CentOS 7. Verify deployment, GCC/Clang CI and release checksums before reporting completion. Keep CentOS 6 and graphical terminal verification separate from automated tests.
