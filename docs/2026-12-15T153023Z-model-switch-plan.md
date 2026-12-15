# In-session model switching

**Status:** Implemented and verified on CentOS 7.7 with GCC 4.8.5 in strict C++98 mode. The two-gateway fixture verified selected model IDs, history retention on the same route, and isolation across endpoints, accounts, and providers.

## Behavior

- `/model` lists models explicitly declared in the active agent directory's `models.json` and marks the current selection. Listing is local, does not resolve credentials, and does not fetch a catalog.
- `/model <id>` selects an exact ID in the current provider. `/model <provider> <id>` selects an exact provider and model. Model IDs may include `/`; do not split them on that character. Commands apply only to interactive chat.
- Reload and validate the selected configuration with the existing model loader before committing the switch. If selection fails, keep the previous model, history, and active skill. Do not write `models.json` or `settings.json`.
- Keep history only if the provider, effective endpoint, and resolved HTTP headers are unchanged. Otherwise clear the transcript and active skill and report the reset without printing endpoint credentials or header values. This avoids sending prior prompts, files, and tool results to a different gateway or account.

## Verification and rollout

1. Test the command through a pseudo-terminal with two offline model gateways. Cover listing without requests, a model ID containing `/`, same-route history retention, failed validation, a model-level endpoint override, and provider or credential changes. Confirm that configuration files remain byte-for-byte unchanged.
2. Run GCC and Clang CI and build the published source bundle with strict C++98 on the CentOS 7 VM. Verify the switch there with local gateways and deploy to the configured fixed directory. Publish the tested release.

Streaming, network routing, automatic provider fallback, model search, and persistence are out of scope.
