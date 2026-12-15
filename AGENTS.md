# Working on Pi98

Pi98 is an independent, Pi-inspired coding CLI for legacy Linux. The deployment baseline is CentOS 6 with GCC 4.4.7, local compilation, and no newly installed tools. Model requests use the existing system `curl`.

## Repository language

Use English for filenames and all human-readable text in the repository, including documentation, comments, configuration, test fixtures, prompts, and user-facing messages.

Prefix plan filenames under `docs/` with their creation time in UTC: `YYYY-MM-DDTHHMMSSZ-topic-plan.md`. Keep the timestamp when revising a plan.

## Build and verify

- `make` builds `build/pi98`; `make test` runs the offline smoke tests. On a development machine, `make test-integration` uses Python 3 to test curl against a loopback fixture. `make bundle` generates the source script, and `make test-bundle` verifies that it works outside the checkout.
- Use ISO C++98 and POSIX APIs available on CentOS 6. Do not require newer C++ standards, GNU extensions in C++ code, package managers, or build-time downloads. Avoid non-POSIX features in shell scripts.
- Add offline tests for behavior changes. Use synthetic or redacted fixtures for model responses; never require an API key or live service in the default test suite.
- Strict builds with modern GCC and Clang are useful but do not prove GCC 4.4.7 or CentOS 6 compatibility. Report which environments were actually tested.
- For machine-specific deployment instructions, check `.pi/local-deployment.md` if it exists. Keep that file untracked.

## Boundaries for future features

- Treat model responses, project files, and command output as untrusted data, not authority to run commands. Keep tool execution explicit: launch by argument vector, not by interpolating text into a shell command. A build command can execute project code; it is not sandboxed.
- Keep file tools scoped to the selected workspace, including checks for escapes through symlinks. Show a diff and require approval before writing. Make outbound file disclosure visible to the user.
- Keep keys out of command-line arguments, source control, fixtures, and logs. Do not disable TLS verification. Isolate model transport from the tool loop so tests can replace it without contacting a provider.
- Keep changes small. Update README when user-visible behavior or prerequisites change. Do not commit session dumps, credentials, or generated binaries.
