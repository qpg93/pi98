# Pi98

A Pi-inspired coding agent for legacy Linux, written in C++98.

Pi98 targets CentOS 6 machines where you must compile locally with GCC 4.4.7 and cannot install new tools. It is an independent project inspired by [Pi](https://github.com/earendil-works/pi), with no guarantee of compatibility with Pi's session format or extensions.

**Current status:** The CLI skeleton and offline tests are in place. Pi98 does not yet call models, edit files, or run builds.

## Build and test

Run these commands from the project directory on the target machine. You need `g++`, GNU Make, and a POSIX `sh`. The build does not download dependencies.

```sh
make
./build/pi98 --help
./build/pi98 --version
make test
```

CI checks strict C++98 conformance and runs the offline tests with modern GCC and Clang. That does not prove compatibility with GCC 4.4.7 or CentOS 6. Build and test on the target machine before deploying.

## Roadmap

1. Use the system `curl` for a single-turn, non-streaming model request. Test against redacted responses without contacting a live model service.
2. Let the agent read files within the workspace and run a build command configured by the user. Return build output and exit status to the model.
3. Show a diff and wait for approval before writing files, then rerun the build.

Treat model responses and project files as untrusted input. Do not execute model text as a shell command. Make it clear to the user before sending source code to a model. Keep local configuration and credentials out of version control, and leave TLS certificate verification enabled.

See [`AGENTS.md`](AGENTS.md) for development guidelines.
