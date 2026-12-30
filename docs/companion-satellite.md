# Companion Satellite (X4 Pro)

Home → Tools → Companion opens a foreground, text-only Companion surface. Choose **2 columns × 3 rows** (six controls), **4 × 3** (twelve), **4 × 4** (sixteen), or **4 × 5** (twenty). Tap Layout to cycle through these choices. It does not replace the BLE remote, book reader, or upload server.

## Setup

1. In Companion, enable the Satellite TCP listener (normally port **16622**).
2. On the reader, open **Home → Tools → Companion**. Enter the Companion host's IPv4 address or hostname and Satellite port. Choose the layout and first column, then **Connect**. The normal saved Wi-Fi selection flow connects the reader.
3. In Companion's Surfaces settings, locate **CrossHatch**. Enable its **Page buttons** checkbox to allow the reader's previous/next controls. Companion defaults that permission to off, and acknowledges page requests even when it ignores them.
4. Select the starting page in Companion's surface/group settings. The reader observes page numbers from button feedback. It does not need a remote-control TCP listener, HTTP API, API key, or bitmap rendering.

The layout defaults to rows 0–2 and columns 1–2, following CYDellite's convention of omitting Companion's navigation column. The four-column layouts use columns 1–4 and rows 0–2, 0–3, or 0–4 respectively. Set First column to 0 to include column zero. Empty source locations retain their positions. Companion's own surface offsets and rotation remain server-controlled; use zero offsets and rotation for the documented mapping.

Host, port, columns, rows, and first-column choice use the existing reader settings JSON. Older saved settings retain their three-row layout. The Companion surface identity uses the reader's Wi-Fi MAC address and is stable across reconnects and grid changes. Companion owns and retains the surface/group's page selection. Page 0 on the reader means the server has not supplied a page location yet; blank pages may not supply one.

## Controls and lifecycle

- Touch-down sends one key-down. Releasing anywhere, including after sliding off the key, sends the matching key-up. Holding a finger preserves Companion's hold behavior. Sliding does not trigger neighboring controls.
- The on-screen Prev page / Next page controls and physical page buttons navigate the Companion surface. Settings (or physical Confirm) disconnects and returns to setup; Back exits. Global Home/power exits use normal activity cleanup.
- Page changes, layout changes, locks, and intentional exits release a held control before tearing down the session. A lost connection discards it. Offline input is never queued or replayed. An abrupt network loss cannot deliver a release; Companion is responsible for clearing held controls when its socket closes.
- TCP retries every three seconds; lost Wi-Fi retries every fifteen seconds. Keepalives run every two seconds, with a seven-second missing-PONG timeout. A ten-second registration/feedback timeout reconnects to recover incomplete registration, empty pages, or ignored navigation. Protocol/version errors stop retries until Settings → Connect.
- Opening a settings editor closes the session first. Wi-Fi started by this activity is stopped on exit without erasing credentials. A connection already active on entry remains owned by its previous user.
- The foreground session prevents automatic sleep, including during reconnect attempts. Exit to return to normal reader sleep behavior. Power remains available.

## E-ink and resource behavior

Registration uses Satellite API **1.10 or newer**, an advanced `LAYOUT_MANIFEST`, and `text: true`. No bitmap/color/text-style streaming is requested, no image decoding is added, and remote brightness control is disabled. Labels are monochrome, up to 96 UTF-8 bytes; newlines become spaces, long text is bounded, and incomplete trailing UTF-8 characters are removed. The shared renderer wraps/clips text to each cell.

Press/release and identical label feedback do not refresh the screen. Label, page, lock, and connection changes are coalesced to at most one request every 500 ms using the existing fast e-ink refresh. A key is accepted only after current feedback has been painted; the visible label and transmitted control ID therefore match. Rapidly changing Companion labels should still be avoided on e-ink.

The protocol core uses fixed buffers (5,440 bytes on the native test host for up to twenty controls), plus a 4,096-byte bounded receive buffer and small UI/network state in the activity. The activity is allocated with the project's fallible allocator only while open; it adds no second framebuffer or permanent network task. Arduino's TCP/Wi-Fi internals still allocate their own buffers. Hardware heap/stack watermarks and power consumption have not been measured.

## Validation

Local firmware and simulator builds, native protocol tests, a disposable Companion 5.1.1 integration test, and reader simulator smoke tests were used. Measured on 2026-11-03 from `personal` at `23e18e61576cd2d954c3711a9aa70555b08b1fb6`, including the user's existing uncommitted checklist edits in both builds:

| X4 Pro build | Firmware `.bin` | OTA slot | Free space | Static RAM reported by PlatformIO |
| --- | ---: | ---: | ---: | ---: |
| Before Companion | 6,284,864 B | 6,553,600 B | 268,736 B | 107,804 B |
| With Companion | 6,296,960 B | 6,553,600 B | 256,640 B | 107,900 B |
| Change | +12,096 B | unchanged | −12,096 B | +96 B |
| After separately removing TheList integration | 6,295,200 B | 6,553,600 B | 258,400 B | 107,900 B |

These are actual image sizes, not the slightly smaller ELF flash-section totals. Both local X4 Pro builds passed the existing OTA size check. At the initial Companion measurement, BLE and TheList stayed enabled; generic upload, reading, partition layout, submodule pins, local PlatformIO overrides, and CI were unchanged. Existing NimBLE SDK macro-redefinition warnings remain in the build output.

Verified: sanitized native tests; live Companion 5.1.1 protocol tests; X4 Pro simulator build; six/twelve-cell setup/grid previews, saved layout toggle and Home return; existing reader smoke test (passed). Other device firmware profiles were not built. No hardware was flashed, no live Companion configuration was changed, and no commit or push was made.

Run the protocol tests independently of PlatformIO:

```sh
mkdir -p build
c++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -Isrc \
  src/companion/SatelliteSession.cpp test/companion/SessionTest.cpp -o build/companion-session-test
./build/companion-session-test
```

The same test is registered in the existing CMake/CTest suite. For the live compatibility test on macOS, using an installed Companion **5.1.1**:

```sh
c++ -std=c++17 -Wall -Wextra -Werror -Isrc \
  src/companion/SatelliteSession.cpp test/companion/Probe.cpp -o build/companion-probe
python3 test/companion/run_companion.py --resources /Applications/Companion.app/Contents/Resources
```

The harness creates temporary state and loopback listeners on 18000, 17622, 17623, and 16759; it refuses to proceed if those ports are occupied. It never uses the user's normal Companion database. It checks all four layouts and both origins, text-only feedback, native page changes, press/release acknowledgments, stable identity, and disconnect behavior. The production core is tested through a POSIX adapter; this does not verify the ESP32 socket driver or physical touch panel.

The bundled simulator TCP client lacks receiving methods, so Companion mode explicitly previews the grid without claiming a connection. For this Mac's existing x86 simulator override, build with Intel SDL first on PATH:

```sh
PATH=/usr/local/bin:$PATH pio run -e x4-pro-simulator
```

Hardware verification remains: enter host/port, exercise all four grids and both source origins, hold then drag off a button with release actions configured, navigate pages, interrupt Wi-Fi while holding, restore it and confirm no replay, leave via Back/Home/power, reopen BLE Remote, and resume a book. Check physical touch latency, glyph legibility, ghosting, Wi-Fi reconnection, internal heap/largest block, and task-stack watermark. No cache reset is required.

## Expanded layouts (4×4 and 4×5)

Layout now cycles **2×3 → 4×3 → 4×4 → 4×5 → 2×3**. The first number is columns. Rows are saved independently; older settings without a row count continue using three rows. Unsupported row counts fall back to three. The 16- and 20-button layouts retain the existing eight-pixel gaps and page/settings controls; wrapped labels are bounded by the available cell height.

Validated locally on 2026-11-03: AddressSanitizer/UndefinedBehaviorSanitizer native tests cover all controls in all four layouts, both origins, row bounds, page transitions and disconnect without replay. The isolated Companion 5.1.1 test passed registration, complete feedback, bottom-row press/release acknowledgments, page navigation, and stable identity for all layouts and origins. X4 Pro firmware and simulator builds passed. Simulator screenshots verified the 16/20-cell grids; scripted interactions checked all four choices, legacy settings, saving 4×5, reloading it after restart, and returning Home. The simulator previews geometry but cannot receive live Satellite labels.

The image is **6,295,536 bytes**, **336 bytes larger** than the TheList-removed image, leaving **258,064 bytes** in the existing OTA slot. PlatformIO reports **107,908 bytes** static RAM. Session lifetime storage grew by **784 bytes** on the native host for eight more labels/state entries; the activity's hit rectangles also grow from twelve to twenty. No second framebuffer or network task was added. This expanded-layout-only build was followed by the Layout Grid icon update and hardware verification below.

## Final build and hardware verification

Companion uses a Lucide Layout Grid Home icon at 24 and 32 pixels, with its own menu mapping; File Transfer retains its existing icon. The Home carousel cache version advances so cached frames are rebuilt automatically.

The final X4 Pro image is **6,296,384 bytes**, leaving **257,216 bytes** of OTA headroom. SHA-256: `5751d7a431ceb25f8e28c896ca4c73ceffc1c16d712de7fa47a4659fd6f31fd7`. Firmware and simulator builds passed, and the Home icon was visually checked in the simulator.

On 2026-11-03 this image was flashed to the identified X4 Pro's active app0 slot at `0x10000`. The write's checksum passed. A 25-second serial check confirmed boot, SDMMC mounting, display initialization and the Home-only USB status response, with stable free heap of 182,948 bytes. The host did not write other partitions or issue SD file modification commands. No fresh backup was taken for this final flash, as requested; the earlier full backup was retained.

The owner subsequently reported testing with their home Companion setup. Individual physical interaction and reconnect scenarios were not itemized, so the checklist above remains useful for targeted regression testing. Automated live Companion checks ran against disposable local state, not the owner's setup. The earlier hardware serial screenshot attempt was truncated and did not provide visual verification.

## Subsequent TheList removal

The owner requested removal after the Companion implementation. Its dedicated Home entry, fixed-path reader recovery, overwrite upload staging/backup handling, translation, documentation, and obsolete tests were removed. Ordinary Markdown/checklists and generic transfer remain. No note files were deleted, including any old `.upload.tmp` or `.upload.bak` files; those leftovers are no longer automatically recovered or cleaned up. Existing notes can be opened through Browse Files/Checklists. Duplicate HTTP upload filenames are rejected uniformly, including the old note destination.

This reduced the image by **1,760 bytes** from the 6,296,960-byte Companion build. X4 Pro firmware and simulator builds passed, as did **46 native checklist/Companion/BLE tests**, reader and checklist simulator smoke tests, and real HTTP upload regression checks against isolated simulator storage. The latter cover new Markdown/text uploads, folder creation, uploads over 64 KiB, duplicate rejection at the former fixed path, empty-request result reset, and preservation of note/temp/backup fixtures. Run `python3 scripts/run_simulator_upload_test.py` after building the X4 Pro simulator; it uses temporary files and loopback-only HTTP.

The broader `--markdown` smoke test fails on a 259-byte prose line because the existing checklist parser has a 256-byte line buffer and reports `LimitExceeded` before routing to the text reader. A standalone reproduction returned the same status with the pre-removal and post-removal reader dispatch. That unrelated parser code and the user's existing edits were preserved. Hardware behavior and non-X4-Pro firmware profiles remain untested.

## References

- [Official Satellite API](https://companion.free/for-developers/Satellite-API/) — advanced text manifests, `CONTROLID`, `CHANGE-PAGE`, labels, locks, and keepalives.
- [CYDellite](https://github.com/GreyBurkart/CYDellite), inspected at `3d5bfbbfab0af2553f8bfe08f501d61e249a4612` — column-one origin, stable serial identity, registration generations, paired touch events, and disposable Companion test harness. This implementation deliberately omits CYD bitmap decoding, LED output, HTTP metadata polling, and arbitrary-page remote TCP commands.
