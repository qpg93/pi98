# CentOS 6 and RHEL 6 terminal compatibility (v0.10.0)

**Status:** Implemented. Six terminal cases passed locally and ten passed with CentOS 7 glibc, including native zh_CN GBK, GB2312, GB18030 and UTF-8 locales. Neither EL6 graphical desktop was available.

- Keep model, project and session data UTF-8. Check terminal codeset independently of color and editor selection. Provide a local `--check-terminal` probe without configuration or network access. Make the limits clear: the process cannot query the GNOME Terminal encoding menu or prove font coverage.
- Support EL6 glibc locale names, UTF-8 and safe, plain terminal conversion for GBK, GB2312 and GB18030 using existing libc iconv. Do not guess for unsupported encodings. Offer a plain ASCII fallback, escape unrepresentable characters, reject malformed input rather than sending partial prompts and keep redirected data UTF-8. Never transcode a command or diff approval into ambiguous text.
- Test UTF-8 streams, buffered text, legacy encodings, C locale, cursor width, narrow terminals and opt-outs. Keep the repository ASCII/English, use synthetic codepoint fixtures and never install packages. Validate available guest locales on CentOS 7. Document manual GNOME Terminal checks on both EL6 variants separately from PTY evidence.
