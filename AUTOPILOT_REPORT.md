# Autopilot report — 2026-12-01 14:51 → 16:51

Goal: dig through RetroHub and make it better (serious bugs first, then performance, features, UX, tests, cleanup).
Branch: `autopilot/2026-12-01-1451` (from 53d54dec84). Run on macOS (arm64): Windows-only code paths could only be read, not built or run.

## Built
- None

## Fixed
- (low, macOS) The invite socket is now owner-only before it starts accepting connections, not just after (src/hub/invite.cpp).
- (low) qa_gamepack printed hard-coded zeros instead of real values when an install failed.
- (low) WebSocket client: a single reassembled message is capped at 32 MB and the text queue at 8,192 messages (binary already was), so a broken server can't grow memory without limit (src/net/ws.cpp).
- (low) Save vault: temp files are now named `<file>.<device>.hubtmp`, so two PCs writing the same file in a live shared folder (NAS/USB) never share a temp file (src/saves/savestore.cpp, with a new no-leftover-temp check in test_saves).
- (low, macOS/Linux) Save vault on a case-sensitive volume: a second file whose name differs only in case (Save.sav / save.sav) is now reported as a skip in the sync log instead of silently replacing the first in the scan. Not testable on this Mac (its volume is case-insensitive).

## Improved
- "Add your game folders" card now names every supported console, not just 6 (Library home).
- Controllers page: the 14-console tab strip was wider than the window at 1280 px, so the Switch tab was cut off and Switch 2 couldn't be clicked; it now scrolls sideways (pad/keyboard navigation unchanged). Screenshot: ctl_after.png in the run's scratchpad.
- Saves page: the cloud checkbox hints wrap inside the panel instead of being cut off at the right edge.
- Clean clang build of our own code: fixed bad escape sequences in test literals and a missing wizard step title (Cloud).
- `hub_qm_e2e` is only registered when PowerShell exists, so `ctest` on macOS no longer reports a bogus failure.

## Performance
- Library rescan no longer rewrites the whole `library_cache.json` when nothing changed: warm scan of 3,019 games ~70 ms → ~52 ms (scan_bench), and no 2.6 MB disk write per scan.
- Measured, no change needed: hub UI costs 0.2-1.8 ms/frame with 3,000 games (home, grid, list, search, desk; HUB_FPS_REPORT with HUB_IDLE_SIM=noraster).

## Fell short
- AddressSanitizer/UBSan run of the tests on macOS: the tests link through `swiftc`, which I couldn't get to accept the sanitizer runtime in the time box (details under "Rejected or abandoned ideas").
- Two flaky tests seen by workers (hub_party_test, scancancel_test) under heavy load; I could not reproduce them (4 full parallel runs, 40 repeats idle and 25 repeats with the CPU saturated all passed). Left on the backlog.

## Needs your review
- `src/net/ws.cpp` and `src/saves/savestore.cpp`: their Windows branches were changed but could only be read, not compiled, on this Mac. Run Windows CI before merging.
- Controllers page tab strip: check by hand that a controller's D-pad still moves through the console tabs and on to the mapping panel (the strip is now inside a scrolling child).
- `src/common/library.cpp` scan cache: a scan that changes nothing no longer writes `library_cache.json`. Covered by a new test in hublibrary_test; worth one real rescan of your own library.
- Audits that found nothing serious: `retrohub://` URL handling (every URL field is whitelisted, nothing reaches a shell or a path), the JSON parser and UDP/STUN parsing (depth-limited, bounds-checked), the save vault sync (conflicts and suspicious overwrites are backed up to `_conflicts`), and the runners' save writing (temp file + atomic rename; the exit write is flushed and retried). Suspicions from those audits are on the backlog.

## Next ideas
- Decide on the 3 "needs decision" items below (truncated save backup threshold, prompt before link joins, Windows URL argv handling).
- Profile the remaining ~52 ms of a no-change library rescan (likely the 2.6 MB cache JSON parse) before optimising.
- Get a sanitizer build working (Windows `/fsanitize=address` in CI, or link the C++ tests with clang++ on macOS).
- Chase the load-dependent flakes in hub_party_test / scancancel_test.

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
- **Save sync, truncated file wins without backup** (medium): a smaller-but-newer file from the sync folder (e.g. a half-synced cloud copy) replaces the vault save with no `_conflicts` copy. Adding "smaller than before" to the backup rule is easy, but save states change size all the time, so it needs a threshold you choose (e.g. only battery saves, or only a >50% shrink). Not changed.
- **retrohub://join/<code> from any web page joins without a prompt** (low): one-click join may be intentional. Option: a confirm toast for link-originated joins. Not changed.
- **Windows URL handler scans every argv for --play/--join** (low): only exploitable if a browser passes an unescaped quote. Option: register `--url "%1"` and ignore other flags with it. Not changed (needs Windows testing).
