# Model transport timeouts

**Status:** Implemented. CentOS 7.7 with GCC 4.8.5 and curl 7.29.0 verified source compilation, timeout classification, and no retries. Live DeepSeek chat and tool requests timed out before HTTPS setup completed; the network path is not verified as recovered.

## Problem

CentOS 7 requests to DeepSeek intermittently timed out before the HTTPS handshake. When the connection succeeded, the endpoint accepted both a tool call and a synthetic tool result. Pi98 v0.1.1 reports curl exit code 28 without telling the user where the timeout occurred.

## Scope

- Add provider-level `connectTimeoutSeconds` and `requestTimeoutSeconds` in `models.json`. Default to 30 seconds for DNS/TCP/TLS setup and 120 seconds for the entire request. Accept integer connect values from 1 to 120 and request values from 1 to 600; the request timeout cannot be shorter than the connect timeout.
- Use existing curl timing fields to distinguish no TCP connection, incomplete HTTPS setup, no HTTP response after connecting, and a timeout after an HTTP response started. If curl does not return usable timing data, report that the phase is unknown. Do not log request or response bodies, headers, credentials, or sensitive URLs.
- Preserve HTTP status handling, certificate verification, and the existing request and response size limits. Do not add retries or automatically resend a tool result. Do not change streaming, file tools, model switching, or the UI.

## Verification and rollout

1. Test timeout settings, custom curl arguments, each diagnostic phase, and an actual local HTTP timeout. Keep tests offline and verify that timeout handling does not issue a second request.
2. Run GCC and Clang CI and build the single-file bundle on CentOS 7.7 using the installed compiler and curl.
3. On CentOS 7, send `hello` to the configured DeepSeek provider and perform one approved read of a synthetic file. Report any network failure honestly instead of treating a longer timeout as proof that the path is fixed. Publish tested artifacts and deploy the verified build to the configured CentOS 7 installation directory when requested.
