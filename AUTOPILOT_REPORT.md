# Autopilot report — 2026-12-01 14:51 → 16:51

Goal: dig through RetroHub and make it better (serious bugs first, then performance, features, UX, tests, cleanup).
Branch: `autopilot/2026-12-01-1451` (from 53d54dec84). Run on macOS (arm64): Windows-only code paths could only be read, not built or run.

## Built
- None

## Fixed
- None

## Improved
- None

## Performance
- None

## Fell short
- None

## Needs your review
- None

## Next ideas
- None

## How to build and test (macOS)

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release   # plus FETCHCONTENT_SOURCE_DIR_<DEP>=... to reuse already-downloaded deps
cmake --build build -j 12
ctest --test-dir build -LE "online|gui" -j 10 --timeout 300 --output-on-failure
```

## Checks
- Build + offline tests (the command above). Baseline at the start: build OK in 1m18s (clean, 12 jobs), **182/182 offline tests pass** in 42 s.
- `gui` tests are excluded: `hub_qm_e2e` needs `powershell`, which macOS doesn't have.

## Rejected or abandoned ideas
- None yet

## Needs your decision
- None yet
