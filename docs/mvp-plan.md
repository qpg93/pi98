# First release candidate: Pi configuration and chat

## Scope

1. Read Pi's user-level `models.json` and `settings.json` without changing them. Select an explicitly configured model from `defaultProvider` and `defaultModel`, with CLI overrides. Make config validation possible without contacting a provider.
2. Send non-streaming text requests to `openai-completions` endpoints through the existing system `curl`. Support literal and environment-based credentials, plus safe provider and model headers. Do not load Pi OAuth credentials, execute credential commands, or inherit project-local settings.
3. Provide one-shot prompting and a small interactive chat with in-memory history. No file tools, shell commands, sessions, or extensions in this release. Report unsupported API types clearly instead of silently choosing another provider.
4. Test configuration and HTTP requests offline, including a loopback HTTP fixture. Generate the text source bundle, test it outside the checkout, then publish a prebuilt binary, source bundle, and checksums from the tested tag.

## Checkpoints

- Push the plan and the working MVP separately, then push release packaging after local and GitHub CI pass.
- Publish `v0.1.0-rc.1` as a GitHub prerelease. Verify the downloaded artifacts and document what has actually been tested.
- A stable release still requires compiling and testing the copied source bundle on CentOS 6 with GCC 4.4.7. A modern prebuilt binary is not a substitute for that check.

See [the release plan](release-plan.md) for the source bundle contract.
