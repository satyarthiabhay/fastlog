# Contributing

## Workflow

1. Keep the library header-only and dependency-free.
2. Preserve the hot-path rule: no locks, syscalls, allocation, formatting, virtual calls or exceptions.
3. Write a focused test for behavior changes.
4. Run Release tests and the benchmark before and after performance changes.
5. Run TSan, ASan and UBSan where the platform provides them.

## Commits and releases

Use Conventional Commits, for example `perf: cache ring tail index`.
Releases use Semantic Versioning and annotated tags such as `v1.0.0`.
Update `CHANGELOG.md` for user-visible changes.

## Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```
