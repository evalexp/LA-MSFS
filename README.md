# LA-MSFS

LA-MSFS is an in-sim landing monitor for **Microsoft Flight Simulator 2024 on Windows**. It shows live approach data, measures touchdown and keeps a local landing history. Everything runs inside the simulator. No external app, replay or flight recording is required or included.

## Install from GitHub Releases

1. Close MSFS 2024. On this repository's GitHub page, open **Releases** and select the **Latest** release. Under **Assets**, download **`LA-MSFS-vX.Y.Z.zip`** (for example, `LA-MSFS-v0.1.1.zip`), not either **Source code** archive. You do not need the SDK, Node.js or a build script to install the add-on.
2. Extract the ZIP. It contains a folder named `LA-MSFS`.
3. Find your simulator's `Community2024` folder. The default locations are listed below. If you use a custom packages location, use the `Community2024` folder there instead.
4. Copy the extracted **`LA-MSFS` folder** into `Community2024`. When updating, replace the old `LA-MSFS` folder rather than merging files. Keep only one copy across `Community` and `Community2024`.
5. Start MSFS 2024 and load a flight. Open **Landing Analysis** from the in-flight toolbar. If the icon is hidden, enable it in the toolbar settings. The panel title is **LA-MSFS**.

| Edition | Default folder |
| --- | --- |
| Microsoft Store / Xbox app | `%LOCALAPPDATA%\Packages\Microsoft.Limitless_8wekyb3d8bbwe\LocalCache\Packages\Community2024` |
| Steam | `%APPDATA%\Microsoft Flight Simulator 2024\Packages\Community2024` |

Check that `manifest.json` is directly inside `Community2024\LA-MSFS`, not inside a second `LA-MSFS` or versioned folder:

```text
Community2024\LA-MSFS\
  manifest.json
  layout.json
  InGamePanels\
  html_ui\
  modules\la-core.wasm
```

To uninstall, close the simulator and remove `Community2024\LA-MSFS`. History and configuration are stored separately in the simulator's WASM sandbox.

## Using the panel

- **Landing** shows live readings on approach and updates in place at touchdown. You can open the panel after landing: it restores this flight's provisional or final result even if the panel was closed at touchdown. Opening the panel never selects an entry from a previous flight, switches tabs or expands history automatically.
- **History** keeps up to 500 landings, loaded 10 at a time. Select a row to expand its details. To delete one landing, expand it and confirm deletion in that row.
- **Settings** controls monitoring, approach height, rating thresholds, language (English / 简体中文), units (aviation / metric) and diagnostics. You can export history as CSV or clear it. Previously exported files are independent copies.

Drag the title bar to move the panel. Drag either side, the bottom edge or the lower-right corner to resize it. Long pages scroll inside the window.

### Approach and touchdown

Monitoring is enabled by default and runs even with the panel closed. Disabling it stops the frame subscription and cancels an unfinished landing without deleting saved results.

The detector arms after three continuous seconds airborne and reaching at least 50 ft AGL. Live readings start when descending at more than 30 kt indicated airspeed at or below **1,500 ft above local terrain** by default (457.2 m, adjustable from 50 to 10,000 ft). This setting controls the display, not touchdown detection. An armed detector can capture a landing even without a prior approach indication.

The Landing tab receives up to four updates per second of simulation time. It shows vertical speed, current G, height AGL, true heading and ground track. IAS/GS, wind, sideslip, crab angle, bank and pitch stay in the same rows through touchdown.

- **Wind:** On approach, the top of the dial is the ground track. The arrow points from the incoming wind direction toward the aircraft. Headwind and crosswind are relative to that track. At touchdown, runway matching begins. The result uses the matched runway heading for wind components and omits them if no runway is matched.
- **Sideslip and crab:** Sideslip is the signed `INCIDENCE BETA` angle converted to degrees by SimConnect. Crab is true heading minus true track, wrapped to ±180°, positive to the right. Older records without sideslip show a dash. In CSV exports `crabDeg` and `sideslipDeg` are separate columns.
- **Touchdown:** The detector uses `PLANE TOUCHDOWN NORMAL VELOCITY` with a vertical-speed fallback. The provisional result updates as runway data arrives and the one-second peak-G window closes. Bounces are listed separately with their rate, peak G and centreline offset when available.
- **Rating:** The worse of the first contact's descent-rate and peak-G ratings determines the overall rating. Default upper limits are Smooth (120 ft/min, 1.25 G), Stable (300 ft/min, 1.50 G) and Firm (600 ft/min, 2.00 G). Exceeding either Firm limit gives Hard. Changing the limits does not re-rate saved landings.
- **Runway position:** The diagram shows distance past the threshold and signed centreline offset at the aircraft reference datum (`PLANE LATITUDE` / `PLANE LONGITUDE`). Positive offset is right of centre. On a single-wheel touchdown the datum and tyre contact point can differ. No estimated wheel correction is applied.

## Data and diagnostics

The WASM module writes to its own `\work` directory. On a standard Microsoft Store installation, look under `%LOCALAPPDATA%\Packages\Microsoft.Limitless_8wekyb3d8bbwe\LocalState\WASM\MSFS2020\la-msfs\work\`. MSFS 2024 can use the `MSFS2020` sandbox name; also check `WASM\MSFS2024`.

| File | Contents |
| --- | --- |
| `landings.jsonl` | Landing history, one JSON record per line |
| `la-config.json` | Monitoring, approach height, rating thresholds and diagnostic switch |
| `la-export-<UTC>.csv` | Exported landing data (UTF-8 with BOM) |
| `la-diagnostics.log` | Optional diagnostic log, **off by default** |

Enable diagnostics in Settings before reproducing an issue. Disabling diagnostics stops logging and preserves existing files. Logs over 512 KB rotate to `.old` on the next open. Logs and exports can contain aircraft details, coordinates and landing records. Review them before sharing.

Language and units are stored via the simulator's `GetStoredData` / `SetStoredData` under `la.prefs.v1`, with `localStorage` as a fallback.

## Development

The release package targets MSFS 2024. The core and protocol are designed to remain portable to MSFS 2020, but this is not an MSFS 2020 distribution.

| Part | Path | Purpose |
| --- | --- | --- |
| C++17 core | `core/` | Detection, rating, runway matching, JSON and local storage |
| Standalone WASM module | `sim/src/module.cpp` | SimConnect data, facility lookup, CommBus and persistence |
| Panel | `ui/` | Preact and TypeScript bundled for Coherent GT (ES2015) |
| Package | `package/` | Panel HTML, toolbar icon, SPB project, prebuilt SPB and manifest |
| Tooling | `scripts/` | WASM build, packaging, local install and diagnostic collection |

### Build and test from source

Use Windows, PowerShell 7, Node.js 24, CMake, Ninja and LLVM/Clang with the Windows C++ build tools. Only the WASM build requires the MSFS 2024 Core SDK (tested with 1.8.0). Run these commands from the repository root:

```powershell
cmake -S . -B build/native -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release
cmake --build build/native --parallel
ctest --test-dir build/native --output-on-failure
.\build\native\la_detector_bench.exe

npm --prefix ui ci
npm --prefix ui run check

# Set this to the SDK directory containing WASM and SimConnect SDK.
$env:MSFS2024_SDK = 'D:\msfs-sdk\MSFS 2024 SDK'
# The UI was already bundled by npm run check. Compile WASM and package both.
./scripts/package.ps1 -SkipUi
```

The outputs are `dist\LA-MSFS` and `dist\LA-MSFS-vX.Y.Z.zip`. For subsequent full builds, `./scripts/package.ps1` builds both UI and WASM.

**Panel SPB:** Normal builds and CI use `package/prebuilt/InGamePanels/la-msfs-panel.spb`. The [official asset compilers are built into the simulator](https://docs.flightsimulator.com/msfs2024/retail/introduction/using-the-sdk/#developer-tools), not the standalone SDK. If you change the panel XML, regenerate the SPB on a machine with MSFS 2024 and commit both files together. `./scripts/package.ps1 -RebuildSpb` launches the simulator. Do not use it for routine builds or on GitHub-hosted runners. The UI tests check the shipped panel's resize direction and window dimensions against the XML.

For browser preview after the UI build, run `python -m http.server 8765 --bind 127.0.0.1 --directory build/ui-preview` and open `http://127.0.0.1:8765/?lang=zh-CN&units=metric`. **Simulate landing** uses sample data, not the simulator.

From a source checkout, `./scripts/collect-logs.ps1` searches both sandbox names and creates a diagnostics ZIP on the Desktop. This script is not included in the installable package.

### Tagged releases

Pushing a tag such as `v0.1.1` triggers [the release workflow](.github/workflows/release.yml). The tag must match the package, UI and core versions. GitHub Actions tests the tagged source on Windows, downloads the pinned MSFS 2024 Core SDK from Microsoft, verifies its SHA-256 and extracts it into runner temporary storage. It compiles WASM, assembles and checks the ZIP, then publishes a GitHub Release with the installable ZIP. The SDK is not committed or distributed. No separate release token is required.

### Performance and protocol

- The per-frame detector and throttled telemetry path use fixed-size storage and perform no per-frame file I/O. Native tests check for zero C++ heap allocations in the detector and across 10,000 grounded and 10,000 approach frames in the module.
- `LandingResult` holds up to 16 contacts. Runway facility lookups start only at first contact, reject stale responses and time out after 10 seconds. Finalized results waiting for runway data use a single pending slot.
- The history index holds up to 500 summaries. Record bodies are read on demand. JSONL reads are limited to 16 MB and lines to 32 KB. The UI reacts to CommBus events without polling.

On connection and panel restore, the UI requests `la.landing.current.get` and refreshes history. WASM replies on `la.landing.current` with `{status, record}`. The record is the current provisional or final landing, or `null` before touchdown. This in-memory snapshot does not replay a landing event or write history. It is cleared on a new armed flight, flight/aircraft reload, discard, deletion of the current result or module shutdown. Saved history is not used to initialize it.

WASM → UI: `la.status`, `la.landing.current`, `la.landing.live`, `la.landing.final`, `la.landing.discard`, `la.history.page`, `la.landing.detail`, `la.history.deleted`, `la.history.cleared`, `la.export.done`, `la.error`, `la.config`, `la.pong`.

UI → WASM: `la.ping`, `la.history.get`, `la.landing.get`, `la.landing.current.get`, `la.history.delete`, `la.history.clear`, `la.export.csv`, `la.config.get`, `la.config.set`, `la.diag`.

## License

Licensed under the [MIT + NO CLAUDE License (MITNC-1.0)](LICENSE), copyright `evalexp`.

MITNC is a source-available license, not an OSI-approved open-source license. See [LICENSE](LICENSE) for the full terms.
