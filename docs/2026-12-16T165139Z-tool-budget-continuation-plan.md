# Interactive tool budget continuation (v0.6.0)

**Status:** Planned alongside local sessions.

- Preserve the initial per-turn budget (`--max-tool-calls N`, default 8, range 1-64). One-shot runs still reject an over-budget batch before any of its actions.
- In terminal chat, pause before a decoded batch would exceed the remaining budget. Show the spent and requested call counts. Ask whether to add another block for this turn only, large enough to cover the pending batch. Enter declines. No unattended extension, repeated model request, or partial batch execution.
- Extending the budget is not approval for any tool. Keep all existing path, read grant, diff and Bash approval checks. Preserve pending call IDs and prior results on continuation. Never persist permission or budget increases.
- Cover continuation and denial in streaming and buffered fixtures and document both behaviors in CLI help and README.
