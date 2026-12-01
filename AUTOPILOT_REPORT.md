# Autopilot report — 2026-12-01 14:51 → 16:51

Goal: dig through RetroHub and make it better (serious bugs first, then performance, features, UX, tests, cleanup).
Branch: `autopilot/2026-12-01-1451` (from 53d54dec84). Run on macOS (arm64): Windows-only code paths could only be read, not built or run.

## Built
- None

## Fixed
- (low, macOS) The invite socket is now owner-only before it starts accepting connections, not just after (src/hub/invite.cpp).
- (low) qa_gamepack printed hard-coded zeros instead of real values when an install failed.

## Improved
- "Add your game folders" card now names every supported console, not just 6 (Library home).
- Saves page: the cloud checkbox hints wrap inside the panel instead of being cut off at the right edge.
- Clean clang build of our own code: fixed bad escape sequences in test literals and a missing wizard step title (Cloud).
- `hub_qm_e2e` is only registered when PowerShell exists, so `ctest` on macOS no longer reports a bogus failure.

## Performance
- Library rescan no longer rewrites the whole `library_cache.json` when nothing changed: warm scan of 3,019 games ~70 ms → ~52 ms (scan_bench), and no 2.6 MB disk write per scan.
- Measured, no change needed: hub UI costs 0.2-1.8 ms/frame with 3,000 games (home, grid, list, search, desk; HUB_FPS_REPORT with HUB_IDLE_SIM=noraster).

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
- `gui` tests are excluded (`hub_qm_e2e` needs PowerShell; it is now only registered when PowerShell exists).
- UI check: headless screenshot run, `HOME=<scratch> SDL_AUDIODRIVER=dummy HUB_SCREENSHOT=<file>.bmp build/bin/RetroHub`.

## Rejected or abandoned ideas
- AddressSanitizer/UBSan run of the offline tests on macOS: abandoned. The test executables link through `swiftc` on macOS, which rejects
  clang's `-fsanitize` link flags, and passing the clang_rt dylibs via `-Xlinker` still left `___asan_*` symbols undefined. Worth doing on
  Windows CI (MSVC `/fsanitize=address`) or by making the C++-only tests link with clang++.

## Needs your decision
- None yet
