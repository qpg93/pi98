# Permission modes and trusted lookups (v0.10.0)

**Status:** Implemented. GCC smoke, bundle and PTY permission tests passed locally, including unauthorized tool dispatch, exact versus compound commands, mode locks and grant reset.

- Add `/permissions` inspection, `read-only`, `normal` and `reset`, plus `--read-only` as a non-relaxable process policy. Hide changes and Bash from the advertised tools and independently reject malicious requests at dispatch. Block `/git` in this mode because Git may run helpers. Local sessions are separate from project permissions.
- Let users explicitly authorize eligible workspace reads up front. Add optional, exact trusted lookups for `pwd`, `date -u` and `uname -s`. Use fixed POSIX functions, not a shell or PATH, for these exact inputs only. Never trust arbitrary scripts, prefixes or compound commands. Require a new confirmation for any actual shell execution and a diff and approval for every change.
- Show effective permissions and optional limits locally. Clear grants on reset, mode changes, new chat, resume, successful model selection and exit. Persist no grants. Document what the modes do not protect, including disclosure and previously approved actions.
- Offline fixtures cover advertised tools, unadvertised calls, grant boundaries, exact matching and reset, terminal flags, per-action approval and cancellation. Verify the standalone source, CentOS 7 deployment, GCC/Clang CI and downloaded release assets.
