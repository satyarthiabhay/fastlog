# Changelog

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project follows Semantic Versioning.

## [Unreleased]

### Added
- Portable UTC test handling.
- Backend format specs for fixed float precision, hexadecimal integers, right alignment and zero padding.
- Opt-in `LOG_*` short macros with collision guards.
- Default logger helpers: `fastlog::to_file`, `fastlog::set_level` and `fastlog::set_pattern`.
- Thirteen runnable examples and CTest coverage.
- HLD, LLD, UML, techniques and standards documentation.
- Interview preparation guide.
- Optional competitor benchmark configuration and standard CI matrices.

### Changed
- CMake warning policy adds conversion and shadow checks outside MSVC.
- Test suite now verifies format-spec decoding.

### Removed
- No public API was removed.
