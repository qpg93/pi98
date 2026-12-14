# Pi98 release plan

Status: Approved for implementation. The first GitHub release will be a release candidate until the source bundle is verified on CentOS 6.

## Goal

Publish a prebuilt Linux executable and a plain-text source bundle from the same Git tag. The source bundle must work when the user can only copy text onto a CentOS 6 machine and compile locally with GCC 4.4.7. Compiling the bundle must not require network access, root, or new tools.

## Release assets

For a tag such as `v0.1.0`:

| Asset | Purpose |
| --- | --- |
| `pi98-v0.1.0-source.sh` | Self-contained source bundle, intended for local builds on legacy Linux. |
| `pi98-v0.1.0-linux-x86_64.tar.gz` | Prebuilt executable for the documented Linux environment. Release notes state the build environment and where the executable was tested. |
| `SHA256SUMS` | SHA-256 hashes of both assets, including the unmodified source script. |

Do not label a prebuilt executable as CentOS 6-compatible unless that exact asset has been tested there. Running a bundle built from source on CentOS 6 does not validate the prebuilt executable.

## Source bundle behavior

The user saves the plain-text asset as `pi98-source.sh` in a writable directory, preserving the complete contents and LF line endings:

```sh
sh -n pi98-source.sh
sh pi98-source.sh
./pi98 --version
```

- The bundle uses POSIX shell syntax, the target's `g++`, and base system utilities such as `mktemp` and `rm`. It does not invoke `make`, `curl`, or a package manager. No executable bit is needed on the script.
- Generate the script from an explicit list of build inputs. Embed source files as readable text in quoted here-documents, with delimiters that cannot collide with any source line. Keep repository-relative paths for headers and additional sources. Do not include local configuration, credentials, session logs, or generated binaries.
- Extract sources into a private temporary directory, then compile with the project's C++98 flags. Clean up temporary files on success and failure. Put the entry point after the embedded sources so an incomplete copy cannot start the build.
- Leave `./pi98` in the current directory only after compilation succeeds. Refuse to replace an existing `./pi98`, including a symlink. Do not install or run the resulting program automatically. Report a missing compiler or a compiler failure with a nonzero exit status.
- Generate the script deterministically for a given revision and version: stable input order, no timestamps, and no paths from the build machine. The script is generated, not checked in. Its checksum can be compared after copying if `sha256sum` is available.

## Milestones

### 1. Local bundle and legacy verification

1. Add `make bundle` to generate `dist/pi98-source.sh` on the development machine. Any generator dependencies stay on that machine, not on CentOS 6.
2. Test the bundle on modern GCC and Clang: check the shell syntax, copy only the script to a fresh directory outside the checkout, build it with `sh`, and run the existing CLI smoke tests against its output. Test that compiler failure, an incomplete copy, and an existing output path do not create or replace an executable.
3. Copy the script as text onto the actual CentOS 6 host when available. Record `uname -rm`, `g++ --version`, the build result, and the executable's `--help` and `--version` output. A release candidate may be published before this check, but do not publish a stable release until the results are reviewed.

### 2. Tagged GitHub releases

1. Initially trigger the release workflow only for release candidate tags such as `v0.1.0-rc.1`. Add stable tag support only after legacy verification. Generate the source bundle and build the executable from that bundle. Both must report the tag version (without the `v`) through `--version`.
2. Rerun offline tests against both release artifacts and generate checksums using their final asset names. Publish only if the tests pass. Keep build and test jobs read-only; grant `contents: write` only to the publishing job.
3. Add the text-copy instructions, build prerequisites, and tested platform to the release notes. Keep the source bundle prominent for CentOS 6 users. Verify that the published files match `SHA256SUMS`.

## Not in scope

No automatic installation, self-updates, portable-binary claims for untested systems, or additional architecture builds in the first release.
