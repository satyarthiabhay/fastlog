# Security Policy

## Supported versions

The latest released minor/patch version is supported.

## Reporting

Do not open a public issue for a suspected vulnerability. Report the repository maintainers privately
with reproduction details, affected platform/compiler, and a minimal test case.

## Safety scope

The crash handler is best-effort and is not async-signal-safe under the C++ standard. Sink implementations
may perform I/O or throw during construction. Production deployments should isolate logging from
security-critical control paths.
