# Pi98

A Pi-inspired coding CLI for legacy Linux, written in C++98. It targets machines where you must compile locally with GCC 4.4.7 and cannot install new tools.

The first release candidate supports text chat with a compatible model endpoint. It does not yet read or edit project files, run build commands, or implement Pi's sessions or extensions.

## Build from a checkout

You need `g++` and GNU Make. The build does not download dependencies. Chat uses the system `curl` and requires Linux `/proc` with `/proc/self/fd` available.

```sh
make
./build/pi98 --version
make test
```

`make test` runs offline smoke tests with POSIX `sh`. On a development machine with Python 3, `make test-integration` also exercises a real curl process against a loopback HTTP fixture.

## Reuse Pi's model configuration

Pi98 reads `models.json` and (if present) `settings.json` from `~/.pi/agent`. Use `--agent-dir DIR` or `PI_CODING_AGENT_DIR` to point at another copy. Pi98 never rewrites those files or loads project-level Pi configuration.

For example, `models.json` can contain:

```json
{
  "providers": {
    "gateway": {
      "baseUrl": "https://gateway.example.com/v1",
      "api": "openai-completions",
      "apiKey": "$GATEWAY_API_KEY",
      "models": [{ "id": "my-model" }]
    }
  }
}
```

The matching `settings.json` is:

```json
{
  "defaultProvider": "gateway",
  "defaultModel": "my-model"
}
```

Set the referenced environment variable in your shell without putting its value in source control. Then run:

```sh
./build/pi98 --check-config
./build/pi98 "Reply with a short greeting."
./build/pi98
```

The last command starts terminal chat; use `/clear` to reset the in-memory conversation and `/quit` to leave. Piped stdin instead supplies one prompt, including newlines. `--provider ID` and `--model ID` override the defaults. If there is only one provider or model, its corresponding default can be omitted. The config check validates settings and resolves credentials without calling the endpoint.

### Compatibility boundaries

- Configure an explicit provider and model with `api: "openai-completions"`. Set `baseUrl` to the API root (typically ending in `/v1`), not the full `/chat/completions` URL. Model-level `api` and `baseUrl` override provider values.
- `apiKey` accepts a literal, `$NAME`, or `${NAME}`. An explicitly configured `Authorization` header takes precedence over the default Bearer header. Provider and model `headers` support the same credential syntax; model headers override provider headers. Credential commands (`!command`) are rejected, never executed.
- Pi98 does not use Pi's `auth.json`, OAuth login, built-in model catalog, API extensions, other API protocols, or thinking settings. Unrelated settings and model metadata are ignored.
- For remote endpoints, use HTTPS with normal certificate verification. Plain HTTP is allowed only for loopback, and redirects are not followed. Each chat turn sends the current conversation to the configured endpoint. Pi98 does not automatically send any local files.

Modern GCC and Clang CI checks do not prove compatibility with GCC 4.4.7 or CentOS 6. See the [MVP plan](docs/mvp-plan.md), [release plan](docs/release-plan.md), and [development guidelines](AGENTS.md).
