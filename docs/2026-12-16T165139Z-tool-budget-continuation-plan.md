# Tool loop continuation (v0.6.0)

**Status:** Released in v0.6.0 (06f4a51). Superseded the proposed pause every eight calls. Offline tests covered ten reads across two batches, explicit limits and truncated calls. Passed local GCC, CentOS 7 fixture tests and GCC/Clang CI 49853674681. Published assets and deployed source verified.

[Pi's agent loop](https://github.com/earendil-works/pi/blob/71fd880db42492dbf6a583190a967e9af44976fe/packages/agent/src/agent-loop.ts#L245-L326) continues after tool results until the agent finishes, stops or is aborted. There is no fixed default cumulative call count in that loop.

- Continue by default without a cumulative tool-call cap or periodic budget prompts. Preserve `--max-tool-calls N` as an explicit opt-in cap of 1-64 per user request. Report the actual policy via `/tools`, `--help` and the README.
- Bound a single model response to 64 tool calls in both transport modes. Reject a truncated tool batch before dispatch. Keep read permissions, change and Bash approval, response and request sizes, timeouts and cancellation independent of the call count. Long runs can incur additional API costs.
- Test more than eight calls across multiple batches without flags, explicit caps and incomplete calls. A tool request must never gain permission from a previous session or from generated text.
