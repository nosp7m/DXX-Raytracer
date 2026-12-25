# AGENTS.md — DXX-Raytracer (working baseline)

This document is the onboarding reference for developers and their AI agents.
It captures the current repository layout, the toolchain, the build/run matrix,
how to assemble a runnable **shipment folder** for each build type, and the
hardware-specific findings that affect Debug/Raytracing on AMD GPUs.

The repo is in a stable, playable state on a release-quality raytracing pipeline
(dispatch-mode `DispatchRays` raytracing with recursive portal retrace). A fresh
developer should be able to pick up exactly where we are from this document.

---

## 1. Repository layout

Top-level CMake project built with `cmake_minimum_required(VERSION 3.13)` and a
C++17 standard. The build is driven by CMake presets. **The game data
(`descent.hog`, `descent.pig`) is NOT in the repository** — it must be supplied
by the person running the game (shareware assets or the purchased original).

| Path | Purpose |
|------|---------|
| `RT/` | The raytracing engine, isolated from the classic Descent code. This is where the new rendering work lives. |
| `RT/Core/` | Renderer-agnostic infrastructure: arena allocators (`Arena.c`), config (`Config.cpp`), file I/O (`FileIO.cpp`), string/math/logging helpers, `Vault`, `VirtualMemory`, `SlotMap`, `MemoryScope`. |
| `RT/Game/` | Game-side bridge that feeds level geometry and lights into the renderer: `Level.c`, `Lights.c` (+ headers). |
| `RT/Renderer/` | Rendering backends. Contains a `Common/` shared-header interface library and the actual backends. |
| `RT/Renderer/Backend/DX12/` | **The DirectX 12 renderer** (the backend we use). All shaders, the DX12 state, and the render pipeline. |
| `RT/Renderer/Backend/DX12/src/` | The DX12 implementation: `RenderBackend.cpp/.h` (device, pipeline, frame), `GlobalDX.h` (global D3D12 state + feature/validation switches), `CommandList/CommandQueue`, `Resource`, `ShaderTable`, `RingBuffer`, `GPUProfiler`, `FSR2`, `DescriptorArena`, `Renderer.cpp`, etc. |
| `RT/Renderer/Backend/DX12/assets/shaders/` | HLSL source (compiled at runtime via DXC): `primary_ray`, `direct_lighting`, `indirect_lighting`, `occlusion`, `portal_retrace_ray`, `denoiser/` (SVGF/ReSTIR), `include/`, `include_shared/` (shared C/HLSL headers). |
| `RT/Renderer/Backend/DX12/DXC/DirectXTK12/FSR2/cimgui/implot/...` | Vendored third-party libs (DXC headers/lib, D3DX helpers, FidelityFX FSR2, ImGui/ImPlot, CGLTF, STB). |
| `RT/Renderer/Backend/Common/` | Interface-only library of shared renderer headers (`include/`). |
| `d1/` | The classic Descent 1 engine (`descent1.exe`) integrated with the RT engine. |
| `d1/main/` | Game logic: `inferno.c` (entry), `menu.c`, `gameseq.c`, `game.c`, `config.c`, plus AI/physics/weapons/etc. |
| `d1/2d/ 3d/ maths/ mem/ misc/ texmap/ ui/ ...` | Classic Descent subsystems (software renderer, math, sound, UI). |
| `d1/arch/` | Platform abstraction (SDL window/input/audio, `win32`, `ogl`). |
| `d1/assets/` | Custom game assets: `textures/`, `render_presets/` (e.g. `default.vars`, `gamer.vars`), `splash-logo/`, `cockpit_textures/`. |
| `sdl-master/`, `sdl-mixer-master/`, `physfs-main/`, `libfresample/`, `sgv-archiver/` | Vendored third-party dependencies (SDL 1.2, SDL_mixer 1.2, PhysFS, resampler, save-game archiver). |
| `licenses/` | **Canonical licensing source**: NOTICE, LICENSES.txt, all full third-party license texts, and the Descent shareware LICENCE.TXT / README.TXT. Copied into ship builds (see §8). |
| `out/` | CMake build + install output (binary dir per preset is `out/build/<preset>`). Not committed. |
| Root scripts | `CMakePresets.json` (build matrix), `vcpkg.json` (package deps), `PNGToDDS.py`, `copy_shaders.bat`, `copy_textures.bat` (manual asset sync into build dirs). |
| `README.md` | End-user play/in-game controls. |

> Note on module coupling: `d1/CMakeLists.txt` pulls the RT engine files in
> through `$ENV{RT_EXT_CODE_DIR}` (set by `RT/CMakeLists.txt`), so the RT
> module must be configured ahead of the `d1` module in the build.

---

## 2. Prerequisites for building and debugging

The build is Windows + MSVC only (the `directx12-*` presets target the MSVC
compiler, Ninja, x64).

### Required tools

- **Visual Studio 2026 Build Tools** (or full VS) with the "Desktop development
  with C++" workload and **MSBuild** (currently `18.x`, e.g. `18.13.2`). Used
  purely for the MSVC toolchain (`cl.exe`, `link.exe`); the actual build driver
  is CMake + Ninja.
- **Windows SDK** (currently `10.0.26100.0`). Needed for `d3d12.h`, `dxgi.h`,
  `d3dcompiler.h`, and the standard Windows headers/libs.
- **CMake ≥ 3.21** (presets require it; code itself needs ≥ 3.13).
- **Ninja** build backend.
- **vcpkg** for the audio dependencies (`libflac`, `libmikmod`, `libogg`,
  `libvorbis`, `mpg123` — see `vcpkg.json`). The vcpkg toolchain file is wired
  in via `$env{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake` in the CMake
  presets, so **`VCPKG_ROOT` must be set** to the vcpkg checkout before
  configuring (this is an environment variable the developer points at their
  own local vcpkg clone).
- **Git** for the vendored subprojects/vcpkg baseline.

### Recommended: set up the dev shell

CMake/Ninja/MSVC are not necessarily on `PATH`. The standard approach is to open
a **Visual Studio Developer Command Prompt for x64** (which sets up the MSVC
toolchain, CMake, and Ninja), then run CMake from there. Equivalent one-liner
used for building:

```bat
call "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
```

> The path above is the **default** install location for VS 2026 Build Tools.
> It can differ on other systems (different drive/edition/version), so adjust it
> to the actual install; the same `.bat` should exist below
> `...\BuildTools\Common7\Tools\VsDevCmd.bat`.

### Debugging-specific prerequisite

- **Graphics Tools** (the Windows optional feature) — **required only if you want
  the D3D12 debug layer / GPU-based validation / DRED in a Debug build.**
  Install via *Settings → Apps → Optional features → Add a feature* →
  *"Graphics Tools"*. Without it, `D3D12GetDebugInterface()` returns
  `DXGI_ERROR_SDK_COMPONENT_MISSING` (this is handled gracefully, see §7).

---

## 3. Build types (CMake presets)

All relevant presets are defined in `CMakePresets.json`. Each produces binaries
in `out/build/<preset>/d1/`. The standard ones we use:

| Preset | `CMAKE_BUILD_TYPE` | Notes |
|--------|--------------------|-------|
| `directx12-win-ship` | `Release` | **Shipping build.** Defines `SHIPPING_BUILD`, `_RELEASE`, `RELEASE`; sets `BUNDLE_LICENSES=ON`; builds `descent1` as a `WIN32` subsystem app (no console). This is the playable Release test build. **This is the only preset that is licensing-compliant for redistribution** — it also copies the `licenses/` folder into the output. |
| `directx12-win-debug` | `Debug` | Normal raytracing Debug build (console). Defines `_DEBUG`, `DEBUG`. Most useful for development/debugging. |
| `directx12-win-release` | `RelWithDebInfo` | "Release-with-debug-info", no `SHIPPING_BUILD`, `BUNDLE_LICENSES` stays `OFF` (binaries only — not for redistribution). |
| `directx12-win-debug-quick` | `Debug` (+ `QUICK_START`) | Debug build that skips straight to the menu. |
| `directx12-win-release-quick` | `RelWithDebInfo` (+ `QUICK_START`) | Release-with-debug-info that skips straight to the menu. |
| `openGL-x64-debug` / `openGL-x64-release` | `Debug` / `Release` | OpenGL backend (x64 only). The current raytracing work is DX12; these exist for parity. |

`CMakeLists.txt` maps build types to preprocessor macros: `Debug` → `_DEBUG`,
`RelWithDebInfo` → `_RELEASE`/`RELEASE`, `Release` → `_RELEASE`/`RELEASE`/
`SHIPPING_BUILD`. The graphics API is chosen by `GRAPHICS_API`
(`DirectX12` or `OpenGL`), which drives the `RT_DX12` / `OGL` macro.

**Build distinction — "release" vs. "ship":**
- A **release** build (`BUNDLE_LICENSES` default `OFF`) produces **binaries only**
  — no license files are copied. Intended for internal testing, never for
  redistribution.
- A **ship** build (`BUNDLE_LICENSES=ON`, set by the `directx12-win-ship`
  preset) produces binaries **plus** a copy of the `licenses/` folder in the
  output (`<build>/d1/licenses/`). This is the redistribution-ready, cleanly
  licensing-compliant result.

### Configure

```bat
set VCPKG_ROOT=C:\path\to\vcpkg
cmake --preset directx12-win-debug
```

### Build

```bat
cmake --build out\build\directx12-win-debug
```

or equivalently, once configured, from any dev shell:

```bat
:: first time (configure), then:
cmake --preset directx12-win-debug
cmake --build out\build\directx12-win-debug
```

The `copy_shaders.bat` / `copy_textures.bat` scripts manually sync the latest
shader/texture assets from source into the *debug* and *release* build dirs
when hot-editing (the CMake build also copies assets, see below).

---

## 4. How to run the different build types

### Directly from the build output

Run the produced executable **from the build output folder** so the runtime
files (assets, DLLs) are found. The build places everything under
`out/build/<preset>/d1/`:

```bat
cd out\build\directx12-win-debug\d1
descent1.exe
```

For the ship build the same folder is `out\build\directx12-win-ship\d1\`. The
ship build's POST_BUILD step also copies the `licenses/` folder (NOTICE,
LICENSES.txt, all full license texts, Descent shareware LICENCE.TXT /
README.TXT) into this output directory. Note that `descent.hog` / `descent.pig`
are **copied automatically into the build folder** at build time **only if**
`descent.hog`/`descent.pig` exist at the repo root (`d1/CMakeLists.txt` POST_BUILD
copy). Otherwise you must drop them in manually (see §5). `descent.cfg` is
generated on first run from engine defaults (it is **not** in the repo and
**not** created until the game writes it).

### Recommended release work-flow

Because the *ship* output is what we ship/verify, always test with the ship
build. Use the RT_AUTOSTART convenience shortcut (see §6) for headless-ish
automated verification:

```bat
cd out\build\directx12-win-ship\d1
set RT_AUTOSTART=1
descent1.exe
```

Window title `D1X Raytracer 1.3.0-ar6`, level 1 loads, and the process should
stay alive (running) rather than crashing.

---

## 5. Shipment folder structure (per build type)

A self-contained **run/shipment folder** is a flat directory holding everything
needed to run `descent1.exe` outside the build tree. We assemble these manually
per build type. The essential rule: **assemble a fresh folder from the build
output of that exact config, and never mix Debug and Release runtimes.**

The game reads from the current working directory, so run `descent1.exe` from
inside the shipment folder.

### Files to copy (all build types)

| Item | Source | Notes |
|------|--------|-------|
| `descent1.exe` | `out/build/<preset>/d1/descent1.exe` | The game executable for that config. |
| `Renderer.dll` | `out/build/<preset>/d1/Renderer.dll` | The DX12 raytracing renderer DLL. |
| `dxcompiler.dll`, `dxil.dll` | `out/build/<preset>/d1/` | DXC shader compiler (copied there by the Renderer POST_BUILD step). |
| `FLAC.dll`, `ogg.dll`, `vorbis.dll`, `vorbisfile.dll`, `mpg123.dll` | `out/build/<preset>/d1/` | Audio codecs (vcpkg), copied into the build output during the build. |
| `D3DCOMPILER_47.dll` | Windows SDK `bin/<ver>/x64/` (or `C:\Windows\System32`) | Legacy D3D compiler for older shader path. |
| `assets\` (full tree) | `out/build/<preset>/d1/assets/` | Shaders + textures + presets + cockpit/splash. Copied by the CMake asset copy targets. |
| `descent.hog`, `descent.pig` | **(provided by user)** | Not in the repo. Auto-copied from repo root only if present at build time; otherwise place manually. |
| `licenses\` (whole folder) | `out/build/<preset>/d1/licenses/` | **Ship builds only** (`BUNDLE_LICENSES=ON`). NOTICE, LICENSES.txt, all full license texts, Descent shareware LICENCE.TXT / README.TXT. This is what makes the ship folder licensing-compliant. |
| VC runtime DLLs | see below | Depends on build type. |

> `descent.cfg` is **not** copied — it is generated at runtime with engine
> defaults. No `render_settings.vars` override is present; we use engine
> defaults (do not add one unless intentionally tweaking rendering).

### The one critical difference: VC runtime DLLs

- **Debug** (`directx12-win-debug`): must bundle the **debug CRT** from
  `$(VS)\VC\Redist\MSVC\<ver>\debug_nonredist\x64\Microsoft.VC145.DebugCRT\`
  (these are the `*d.dll` files: `vcruntime140d.dll`, `msvcp140d.dll`,
  `concrt140d.dll`, `vccorlib140d.dll`, etc.). Debug builds are dynamically
  linked to the debug CRT, which is **not** redistributed via the normal
  vc_redist.
- **Release / ship** (`directx12-win-ship`): bundle the **release CRT** from
  `$(VS)\VC\Redist\MSVC\<ver>\x64\Microsoft.VC145.CRT\` (`vcruntime140.dll`,
  `msvcp140.dll`, `msvcp140_1.dll`, `concrt140.dll`, `vccorlib140.dll`, ...),
  so the game runs on machines without vc_redist installed.
- **RelWithDebInfo** (`directx12-win-release`): same as Release (dynamic CRT,
  release redistributables) — bundle the release CRT.

### Reference shipment folders used during verification

We recreated fresh run folders for exactly this purpose:

- `DXX-Raytracer-debug` → assembled from `out/build/directx12-win-debug/d1` +
  debug CRT + `D3DCOMPILER_47.dll` (missing the debug CRT is exactly what used
  to make the Debug build fail to start).
- `DXX-Raytracer-release` → assembled from `out/build/directx12-win-ship/d1` +
  release CRT + `D3DCOMPILER_47.dll`.

Procedure when recreating a shipment folder:
1. Delete/create the folder fresh (never carry files over from another config).
2. Copy `descent1.exe`, `Renderer.dll`, and the codec/DXC DLLs from that
   config's build output.
3. Copy the release *or* debug CRT bundle (matching the build type).
4. Copy `D3DCOMPILER_47.dll` and the full `assets\` tree.
5. **Copy the `licenses\` folder** (`out/build/<preset>/d1/licenses/`). For a
   ship build this is already present from the POST_BUILD step; for any other
   config you would need to assemble it manually (see the licensing section §8).
6. Drop in `descent.hog` + `descent.pig` (user-provided).
7. Run `descent1.exe` from inside the folder.

---

## 6. `RT_AUTOSTART` developer shortcut

> **Note:** this is added to ease automated verification (drops into level 1
> without navigating menus/briefings). It is not the focus of this document.

Set the `RT_AUTOSTART` environment variable before launching to start a new
single-player game at level 1 immediately (skips titles, the main menu, and the
briefing/2D intro). Implemented in `d1/main/inferno.c`, `d1/main/menu.c`
(`do_new_game_menu` → `new_player_config()`, `Difficulty_level`,
`StartNewGame(1)`), and `d1/main/gameseq.c` (skip briefings). `new_player_config()`
is called here so `PlayerCfg.maxFps` is initialized (avoids a divide-by-zero).

```bat
set RT_AUTOSTART=1
descent1.exe
set RT_AUTOSTART=
```

If it is set, the program starts, level 1 loads, andthe process keeps running —
used to confirm the build boots and renders.

---

## 7. Findings: D3D12 debug layer and raytracing on AMD GPUs

We investigated reproducible failures that turned out to be **Debug-only** and
AMD-specific. This is now handled in code (`RT/Renderer/Backend/DX12/src/
RenderBackend.cpp`, `CreateDevice()` / `EnableDebugLayer()` /
`DisableDebugLayer()`), but the underlying facts matter for future development.

### 7.1 The Debug build failed device creation on the AMD integrated GPU

- Symptom: The Debug build crashed at `D3D12CreateDevice()` (RenderBackend init,
  ~line 651) with `0x80070057 E_INVALIDARG` ("Falscher Parameter"), before any
  gameplay. The **identical Release build worked fine** on the same machine.
- The issue was reproduced on an **AMD Radeon 890M integrated GPU** (a D3D12/
  raytracing-capable part). The same code path is used on any adapter, and the
  fix is generic, but this is the hardware where the failure manifested.
- Root cause (confirmed empirically by isolating each piece):
  - The trigger is **`debug0->EnableDebugLayer()` itself** — enabling the D3D12
    debug layer makes the AMD driver return `E_INVALIDARG` from
    `D3D12CreateDevice`.
  - It affected **both** the adapter-selection capability probe
    (`D3D12CreateDevice(adapter, ..., nullptr)` inside the adapter loop,
    ~line 671) **and** the final device creation, so with the layer on, *no
    adapter is ever selected* and the device never gets created.
  - **DRED** (auto-breadcrumbs / page-fault capture) and the **DXGI debug
    factory** were tested and are *not* the cause — only `EnableDebugLayer()`
    is.
- Why Release was unaffected: the debug layer (and `DXGI_CREATE_FACTORY_DEBUG`,
  plus the DRED/validation setup) is only compiled/enabled under `_DEBUG`.

### 7.2 The fix: disable the layer and retry device creation

Because the debug layer is a global, one-way, process-wide toggle that must be
enabled *before* the device is created, there is no clean per-call undo. The fix
uses **`ID3D12Debug4::DisableDebugLayer()`** and wraps the whole
factory + adapter-select + device-create sequence in a retry path:

- If no adapter passes selection, **or** `D3D12CreateDevice()` fails while the
  debug layer is active, it calls `DisableDebugLayer()` and retries the entire
  create once.
- A debug DXGI factory on the retry is harmless (the factory alone is not the
  problem), so validation is preserved on GPUs where it works, and a Debug
  build still starts on the AMD 890M that rejects it.
- This preserves **D3D12 validation / DRED where the GPU allows it**, and only
  falls back to running without the D3D12 debug-layer validation on hardware
  where the driver rejects device creation under it. (GPU-based validation is
  additionally gated by `GPU_VALIDATION_ENABLED` in `GlobalDX.h`, currently
  `false`, so it is not asserted even with the layer present.)

`GlobalDX.h` also documents the **TLAS instance budget**: `MAX_INSTANCES = 6000`
(and `MAX_BOTTOM_LEVELS = 6000`). Busy Descent levels can exceed an assumed
1000 instances (1000 objects + submodels/billboards), which used to silently
drop the last instances and, in Debug, crash the `ALWAYS()` assert in
`RaytraceMesh` / `Raytrace`. The current budget comfortably fits a full level
and is what the current baseline relies on.

### 7.3 Raytracing on AMD GPUs

- The renderer runs in **dispatch-ray mode**: `shared_common.hlsl.h` sets
  `RT_DISPATCH_RAYS 1` (`DispatchRays` + shader tables + `TraceRay()`); the
  older/inline `RayQuery` path is compiled out (`RT_INLINE_RAYTRACING`). The
  current feature work is the dispatch-mode pipeline plus **recursive portal
  retrace** (`portal_retrace_ray.hlsl`).
- There is **no hardware DXR (acceleration-structure) issue on AMD** in the
  fixed state — DeviceRemoved/DRED events are not expected; the only real
  AMD gotcha we hit was the debug-layer/E_INVALIDARG device-init issue above.

### 7.4 Debugging the debug layer (for future dev)

If a Debug build fails to start with a `Fatal DirectX Error` at
`RenderBackend.cpp:<line>` showing `0x80070057`, the odds are this exact
AMD/debug-layer interaction. Check, in order:
1. Confirm the built `Renderer.dll`/`descent1.exe` in the run folder are the
   current Debug build (timestamps match `out/build/directx12-win-debug/d1/`).
2. Confirm the debug CRT is bundled (Debug fails without `vcruntime140d.dll`).
3. Confirm the adapter is raytracing-capable (`OPTIONS5` tier check).
4. Confirm the machine actually has the D3D12 debug layer (Graphics Tools); the
   code handles its absence gracefully, but if the layer is partially installed
   the interaction can still appear.

---

## 8. Licensing and redistribution (the "cleanly compliant ship")

This project is a **free, non-commercial** fan project. When distributing a ship
folder (e.g. a GitHub release), it must be **cleanly licensing-compliant**. This
section is the source of truth for which licenses govern each bundled component
and how to produce a compliant ship.

### 8.1 The canonical license source: `licenses/` folder

All compliance documentation lives in a single folder in the repo:
**`licenses/`**. It contains:

| File | Governs / is | License |
|------|--------------|---------|
| `LICENSES.txt` | Project summary of every component + redistributor checklist | — |
| `NOTICE` | Copyright attributions for all third-party software + data | — |
| `COPYING-D1X.txt` | `descent1.exe` (D1X-Rebirth / original Parallax source) | D1X-Rebirth (non-commercial) |
| `LICENCE.TXT`, `README.TXT` | Descent 1.4 shareware **game data** (user-provided `.hog`/`.pig`) | Shareware (non-commercial, unmodified) |
| `COPYING-SDL-1.2.txt` | SDL 1.2.15 (compiled into `descent1.exe`) | **LGPL-2.1** |
| `SDL_mixer-1.2-zlib.txt` | SDL_mixer 1.2.13 | zlib |
| `PhysicsFS-zlib.txt` | PhysicsFS 3.2.0 | zlib |
| `libfresample-BSD-3.txt` | resampler | BSD-3 |
| `libFLAC-BSD-3.txt`, `libogg-BSD-3.txt`, `libvorbis-BSD-3.txt` | audio codec DLLs | BSD-3 |
| `mpg123-LGPL-2.1.txt` | `mpg123.dll` (audio codec) | **LGPL-2.1** |
| `DirectXShaderCompiler-NCSA.txt` | `dxcompiler.dll` / `dxil.dll` | NCSA |
| (in-source / not packaged) | D3DCOMPILER_47.dll, VC runtime DLLs | Microsoft redistributables |

> **Critical:** SDL 1.2 is **LGPL-2.1**, NOT zlib (verified from the official
> `SDL-1.2.15` tarball). It is **statically linked** into `descent1.exe`.
> SDL_mixer 1.2 is genuinely zlib. Do not "fix" SDL_mixer's SDL dependency in a
> direction that assumes SDL is permissive. Because the whole engine + vendored
> SDL source is public, the LGPL relinking obligation is satisfied by pointing to
> the source (the `NOTICE` carries the SDL source offer).

### 8.2 "Release" vs. "ship" build distinction

| Build | `BUNDLE_LICENSES` | Output | For redistribution? |
|-------|--------|--------|---------------------|
| `directx12-win-ship` | `ON` | binaries **+** `licenses/` folder | ✅ yes |
| all other presets | `OFF` | binaries only | ❌ no |

- `BUNDLE_LICENSES` is an `OFF`-by-default option (`CMakeLists.txt`). Only the
  `directx12-win-ship` preset turns it `ON`.
- When `ON`, `d1/CMakeLists.txt` POST_BUILD copies the repo `licenses/` folder
  into `<build>/d1/licenses/` and installs it.
- A **plain "release" build gives binaries only** — never ship it.
- A **ship build gives binaries + the compliant `licenses/` folder** — this is
  what gets redistributed.

### 8.3 How to build a cleanly compliant ship/release (checklist)

1. Build the ship preset:
   ```bat
   set VCPKG_ROOT=C:\path\to\vcpkg
   cmake --preset directx12-win-ship
   cmake --build out\build\directx12-win-ship
   ```
2. The output folder `out\build\directx12-win-ship\d1\` now contains the
   binaries, `assets\`, and the `licenses\` folder (auto-copied).
3. Assemble the shipment folder per §5 (fresh folder; copy exe, DLLs, CRT
   matching build type, `D3DCOMPILER_47.dll`, `assets\`, **`licenses\`**).
4. Drop in the user-provided `descent.hog` + `descent.pig` alongside
   `LICENCE.TXT` + `README.TXT` in the licenses folder docs.
5. Verify the `licenses\` folder is byte-for-byte the repo's `licenses/`.

**Requirements that make it compliant (do not break):**
- **Free and non-commercial only.** No fees, no bundling with a commercial
  product/service. Cannot distribute for revenue.
- **Game data `.hog`/`.pig` must remain unmodified** and stay out of the repo;
  they are user-provided and distributed under the shareware terms.
- **Keep the `LICENCE.TXT` + `README.TXT`** (the shareware terms) intact —
  only their *content* matters legally; renaming is fine, altering content is not.
- **`LICENSES.txt` / `NOTICE` must accompany** the distribution so recipients get
  the copyright notices and license pointers (this is what zlib/BSD/LGPL NCSA
  require).
- **LGPL components need their license text + a source offer, in the same
  distribution**: `COPYING-SDL-1.2.txt` (SDL), `mpg123-LGPL-2.1.txt` + source
  offer (mpg123). Both are present in the `NOTICE`/`licenses/` folder.

---

## 9. Quick reference

- **Vendored engine deps** live in-repo (SDL 1.2, SDL_mixer, PhysFS, fresample,
  sgv-archiver); **audio codecs** come from vcpkg (`vcpkg.json`).
- `RT_DX12` vs `OGL` macro selects the backend; `SHIPPING_BUILD` only in
  `Release` (ship). Raytracing shaders are compiled at runtime by DXC.
- Assets are copied into the build output automatically; the `.bat` scripts are
  only for manual hot-sync while iterating on shaders/textures.
- Debug = dynamic **debug CRT** in the shipment folder; Release/ship = dynamic
  **release CRT**.
