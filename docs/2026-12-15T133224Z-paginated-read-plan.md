# Paginated workspace reads

**Status:** Implemented and verified on CentOS 7.7 with GCC 4.8.5. The source bundle was compiled with `sh` and read back byte-for-byte through three approved tool pages. Pagination has not been separately verified on CentOS 6.

## Goal

Read useful sections of large UTF-8 workspace files on CentOS 6 and 7 without buffering the entire file. Follow [Pi's offset and limit interface](https://github.com/earendil-works/pi/blob/e679abd353e314fbc393b855faf21b36a4f2dbb1/packages/coding-agent/src/core/tools/read.ts), but stop at the end of the requested page instead of scanning the rest of the file to count its lines.

## Tool contract

- Extend `read` to accept `{ "path": "source.sh", "offset": 201, "limit": 200 }`. `offset` is a one-based line number and defaults to 1. `limit` is a maximum number of lines. Omitted limits default to 2,000 lines. Both arguments must be positive integers.
- Return complete lines only, capped at 2,000 lines or 50 KiB of file content, whichever comes first. Preserve newline bytes. When more content is available, give the actual next offset in the result. A whole-file read that fits on one page still returns the original text without a footer.
- Count lines while scanning fixed-size chunks. Stop after the page and enough lookahead to determine whether more data exists. Do not load or count the remaining file. A far-away offset still requires scanning earlier lines.
- If the first selected line cannot fit, tell the caller which line is oversized and how to skip it or request an approved byte excerpt. Do not send a partial line or read the rest of that line just to report its size. Reject offsets beyond EOF.
- Keep existing workspace and file-type restrictions. For each page, show the starting line and maximum disclosure in the approval prompt before returning file contents. Keep `edit`, `write`, `read_skill`, and the HTTP transport unchanged.

## Verification

1. Exercise multiple pages and continuation offsets through the tool API. Check line and byte caps, UTF-8, CRLF, an unterminated final line, empty files, invalid ranges, denial, symlinks, and oversized single lines.
2. Verify bounded reads with an oversized or sparse fixture, without requiring target-side test dependencies. Run GCC, Clang, and source bundle CI.
3. Compile the generated source bundle with `sh` on the CentOS 7 VM and use an offline model fixture to read portions of the bundle itself. Record the tested compiler and host; do not claim separate CentOS 6 verification for pagination.
