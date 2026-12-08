# Standards Compliance Checklist

Status meanings: **Done**, **Partially**, or **N/A**.

| Standard/item | Status | Evidence/rationale |
|---|---|---|
| ISO C++20 public API | Done | CMake target uses `cxx_std_20`; public headers use C++20 standard constructs. |
| No compiler extensions in public API | Done | MSVC/GNU extensions are limited to guarded timestamp/pause implementation macros and portability. |
| C++ Core Guidelines: RAII | Partially | `ThreadHandle`, `Backend`, sink and ring classes own resources; signal handler and sink write paths need future review. |
| C++ Core Guidelines: const-correctness | Partially | Public getters and atomics are mostly const/noexcept; mutable backend/sink internals remain explicit. |
| C++ Core Guidelines: rule of 0/3/5 | Done | Classes explicitly delete or rely on rule of zero; file sinks declare destructors/copies appropriately. |
| C++ Core Guidelines: noexcept | Partially | Ring and hot-path functions are `noexcept`; allocating/configuration/formatting APIs expose exceptions or fail explicitly. |
| C++ Core Guidelines: owning raw pointers | Done | Registries own `unique_ptr`, shared sinks use `shared_ptr`; record pointers are non-owning. |
| gsl-style naming intent | Partially | No GSL dependency; comments and private/public naming communicate ownership. |
| SEI CERT integer handling | Partially | Ring alignment, sizes and to_chars outputs need formal integer overflow review. |
| SEI CERT concurrency/memory | Done for baseline | Separate atomics, bounded ring and no producer/consumer data ownership overlap; stress tests remain required. |
| MISRA C++ | N/A | Intentional: dynamic registry, templates, virtual sinks and allocation/configuration paths conflict with MISRA suitability for this library. |
| AUTOSAR C++ | N/A | Intentional: low-latency HFT prototype prioritizes C++20 templates and atomics over a subset designed for regulated embedded tooling. |
| C++ memory model | Done | `memory_order_release/acquire/relaxed` are documented in `ring_buffer.hpp` and `LLD.md`. |
| Atomic pairing | Done | `head_` release/acquire synchronizes payload; `tail_` release/acquire synchronizes room. |
| One namespace | Done | Public types/functions use `fastlog::`; internals use `fastlog::detail`. |
| Short macro default and collision guard | Done | `LOG_*` are enabled by default and defined only when the names are not already in use; set `FASTLOG_SHORT_MACROS=0` to disable them. |
| `#pragma once` | Done | Public and internal headers use `#pragma once`. |
| Static-init-order independence | Partially | Registry/backend use function-local statics and documented backend-before-registry construction; ABI review remains. |
| Thread-safety contract | Partially | Sinks and Logger methods have comments/registration design; public Doxygen thread contracts remain to be expanded. |
| Semantic Versioning | Done | CMake project is `1.0.0`; package policy is documented. |
| Keep a Changelog | Done | `CHANGELOG.md`. |
| Conventional Commits | Partially | Repository did not contain commit history; contribution guidance must prescribe the format. |
| Annotated tags | Partially | Release process/documentation remains to prescribe signed/annotated tags. |
| CMake target/package | Done | `fastlog::fastlog`, package config and install/export support. |
| FetchContent | Done | README and integration CMake example use a local/remote FetchContent pattern. |
| vcpkg | Partially | `vcpkg.json` to be included. |
| Conan | Partially | `conanfile.py` to be included. |
| .clang-format | Not yet | Pending repository tooling file. |
| .clang-tidy | Partially | CI/static tool configuration pending; CMake warning policy exists. |
| GCC/Clang/MSVC warnings | Partially | GCC/Clang warnings include requested flags; MSVC `/W4 /permissive-`. |
| cppcheck | Partially | CI job pending. |
| GCC/Clang/MSVC CI | Partially | Existing CI covers GCC/Clang and macOS but needs MSVC and Windows. |
| Linux/macOS/Windows CI | Partially | Existing matrix lacks Windows. |
| TSan/ASan/UBSan | Not yet verified | CMake supports all three; Windows MinGW baseline lacked runtimes and TSan. |
| Code coverage | Partially | CMake coverage flag exists; upload/report job pending. |
| libFuzzer | Not yet | Format decoder needs an optional harness. |
| Doxygen public symbols | Not yet | Public comments exist but not complete Doxygen tags. |
| SPDX headers | Not yet | Add SPDX headers across source/installable headers. |
| README/LICENSE/CONTRIBUTING/SECURITY/CODE_OF_CONDUCT | Partially | README and LICENSE exist; remaining files pending. |
| Issue/PR templates | Partially | CI workflow exists; templates pending. |
