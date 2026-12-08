# Floating Memory Scanner — Android self-test

An Android app that demonstrates the bundled native **ScanEngine** behind a
draggable floating menu. It searches *its own process memory* for known test
values, shows the results, and can edit them in place. Built for learning and
testing only.

> The engine reads `/proc/self/mem` and `/proc/self/maps`, so it only sees the
> process it is loaded into. The floating overlay runs in this same app, which
> is what makes the demo work. Use it on apps you own or have permission to test.

## Features

- **Floating bubble** (`SCAN`) built with `WindowManager` +
  `TYPE_APPLICATION_OVERLAY`. Drag it anywhere; tap it to open the panel.
- **Floating panel** with live test values, value/type/offset/range controls,
  search progress, and a results list.
  - `New Search` — always a fresh full scan (clears previous results first)
  - `Refine` — narrows the current list (`MemorySearch` on existing hits);
    only valid under the same type that produced the list
  - `Filter @Offset` — keeps results whose `address + offset` holds the value
  - `Write Selected` — edits one result (`WriteValues`)
  - `Write All @Offset` — writes every result (`MemoryWrite`)
  - `Apply Compare / Range` — `Between/Greater/Less` criteria, plus
    `Changed/Unchanged/Increased/Decreased/Increased by/Decreased by`
    against the value each hit held when found (`MemoryCompare`)
  - `Freeze/Unfreeze` — a dedicated thread keeps rewriting a result's value
  - `Clear` — cancels and clears results
- Scan stats under the result count (regions read/skipped, MB read/scanned,
  matches, elapsed, worker threads). Scans run on a small worker pool, the
  UI follows a native progress callback, and results are exposed as a
  snapshot array (`GetResults`/`GetResultAt`) in addition to the legacy list.
- Dark theme throughout (dim blue-grey surfaces so results stay readable
  without glare).
- **Deterministic native test block** in the app's own heap
  (`ScanEngineJni.cpp`): every field starts at `100` — Coins (DWORD),
  Health (FLOAT), Score (QWORD), Ratio (DOUBLE), Level (WORD), Lives (BYTE).
  The main screen shows the block address so you can confirm you picked the
  right result, and its −/+ buttons adjust each value by 1 with no clamping
  (values can go below zero or arbitrarily high; only the underlying type
  width limits them). Displayed values are selectable text. Every result row
  shows the region its address belongs to (from `/proc/self/maps`), and the
  main screen/panel label the test block with its region too. The block is a
  `malloc` allocation, so on Android it lands in the allocator heap region
  (`C_ALLOC`) — picking the `ANONYMOUS` range alone will not find it, while
  `ALL` does.
- The floating panel is compact: at most 320dp wide (84% of the screen) with
  a 340dp-tall scroll area.
- Types: `BYTE`, `WORD`, `DWORD`, `FLOAT`, `QWORD`, `DOUBLE`.
- Ranges: `ALL`, `JAVA_HEAP`, `C_HEAP`, `C_ALLOC`, `C_DATA`, `C_BSS`,
  `ANONYMOUS`, `JAVA`, `STACK`, `ASHMEM`, `CODE_APP`, `CODE_SYS`, and more.
- Background scanning with `IsBusy()` / `GetProgress()` polling, a 200-row
  display cap, and a JUnit unit test for the label/address formatting.

## Try it

1. Install the debug APK from the GitHub Actions artifact (see below).
2. Open the app: every number starts at `100` (adjust any of them freely with
   the −/+ buttons). Note the **Coins** value and the **test block address**.
3. Tap **START FLOATING MENU** and grant “Display over other apps” if asked.
4. Tap the **SCAN** bubble, enter the coins value, keep type `DWORD`,
   range `ALL memory`, and tap **New Search**. (To narrow that list later —
   e.g. after changing a value in the main UI — use **Refine** with the same
   type; switching type requires a **New Search**.)
5. Tap the result whose address matches the test block address. Change the
   value and tap **Write Selected**.
6. Go back to the app and tap **Refresh** — Coins has changed.

## Project layout

```text
app/src/main/java/com/example/floatingmemorytest/
  MainActivity.kt      launcher screen: live values + start/stop overlay
  FloatingService.kt   bubble + draggable panel, polling, results UI
  NativeBridge.java    JNI surface (keep class/method names in sync with the .cpp)
  ScanFormats.kt       address/type/region labels mirroring ScanEngine.hpp
app/src/main/cpp/
  ScanEngine.hpp/.cpp  the native scanner engine (kFox API)
  ScanEngineJni.cpp    JNI bridge + heap test block
  CMakeLists.txt       builds libscanengine.so (arm64-v8a, x86_64)
.github/workflows/android.yml   CI: JDK 17 + Android SDK 35 + NDK 26.1
```

## Build

Builds run on GitHub Actions — push to `main` (or run the workflow manually
from the Actions tab) and download `app-debug-apk` from the build artifacts.
No local JDK/Gradle is required to produce an APK.

If you do build locally, you need JDK 17, Android SDK platform 35,
build-tools 35.0.0, NDK 26.1.10909125 and CMake 3.22.1, then:

```bash
./gradlew :app:assembleDebug
```

## Notes

- Min SDK 26, target/compile SDK 35, Java 17, Kotlin 2.0.21, AGP 8.7.3,
  Gradle 8.9. No AndroidX dependencies — the UI uses platform views.
- Search is exact-value and type-aligned. Every test field starts at the
  common value `100`, so a first scan can return many incidental matches.
  Narrow it down the usual way: change a value in the main UI (or write one
  result), then search again — `MemorySearch` filters the previous results.
  Tapping the known test-block address also identifies the real result.
- Engine attribution is preserved in `ScanEngine.hpp`
  (“Memory Tools Internal by foxcheatsid@gmail.com”, 2023).
