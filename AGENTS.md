# AGENTS.md — DXX-Raytracer (working baseline)

This document is the onboarding reference for developers and their AI agents.
It captures the current repository layout, the toolchain, the two alternative
backend builds (DirectX 12 raytracing vs. classic OpenGL), how to assemble a
runnable **shipment folder** for each backend, the optional DMRP asset vaults,
and the hardware-specific findings that affect Debug/Raytracing on AMD GPUs.

The repo is in a stable, playable state on two selectable renderers:

- **DirectX 12 raytracing (`RT_DX12`)** — the main renderer, using dispatch-mode
  `DispatchRays` raytracing with recursive portal retrace. Requires a GPU with
  DXR Tier 1.0 support.
- **Classic OpenGL (`OGL`)** — the original DXX-Rebirth fixed-function renderer,
  used for machines without raytracing-capable hardware. It does not need
  `Renderer.dll` / D3D12.

Both backends support the optional, user-provided **Descent Material
Replacement Project (DMRP)** asset vaults (see §9): DirectX 12 consumes the
full PBR material set (`RT/Core/Vault.cpp`, `RT/RTmaterials.c`), while OpenGL
uses a lighter basecolor + emissive loader (`d1/arch/ogl/dmrp.c`). DMRP is only
a nice-to-have addition: without it either backend falls back to the original
Descent textures.

> **DMRP is NEVER bundled or distributed with this project.** DMRP's own license
> prohibits any form of distribution. Never commit, copy, or include DMRP files
> (`vaults`, `*.sgv`, textures, materials, or archives) in the repository,
> builds, or shipment folders. Users obtain and install DMRP separately and
> locally, at their own choice (see §9).

A fresh developer should be able to pick up exactly where we are from this
document.

---

## 1. Repository layout

Top-level CMake project built with `cmake_minimum_required(VERSION 3.13)` and a
C++17 standard. The build is driven by CMake presets.

> **GAME DATA WARNING — NEVER COPY OR SHIP `DESCENT.HOG` / `DESCENT.PIG`.**
> The game data files (`descent.hog` / `descent.pig`, including full-version
> and shareware variants) are **NOT in the repository** and are **NEVER copied
> by the build or shipment scripts**. Do not commit them, do not copy them into
> build outputs, and never include them in a ship/release folder or archive.
> Even though the shareware license allows distribution under specific
> conditions, this project's policy is stricter: **only the developer/user may
> manually place their own local copies in a private run folder for testing or
> playing.** Do not redistribute them with this project.

| Path | Purpose |
|------|---------|
| `RT/` | The raytracing engine, isolated from the classic Descent code. This is where the new rendering work lives. |
| `RT/Core/` | Renderer-agnostic infrastructure: arena allocators (`Arena.c`), config (`Config.cpp`), file I/O (`FileIO.cpp`), string/math/logging helpers, `Vault`, `VirtualMemory`, `SlotMap`, `MemoryScope`. |
| `RT/Game/` | Game-side bridge that feeds level geometry and lights into the renderer: `Level.c`, `Lights.c` (+ headers). |
| `RT/Core/Vault.cpp`, `RT/RTmaterials.c` | Optional DMRP SGV vault/material support for the DirectX 12 raytracing backend (full PBR material/texture set). DMRP files are user-provided only — never bundle/redistribute them. |
| `RT/Renderer/` | Rendering backends. Contains a `Common/` shared-header interface library and the actual backends. |
| `RT/Renderer/Backend/DX12/` | **The DirectX 12 renderer** (the backend we use). All shaders, the DX12 state, and the render pipeline. |
| `RT/Renderer/Backend/DX12/src/` | The DX12 implementation: `RenderBackend.cpp/.h` (device, pipeline, frame), `GlobalDX.h` (global D3D12 state + feature/validation switches), `CommandList/CommandQueue`, `Resource`, `ShaderTable`, `RingBuffer`, `GPUProfiler`, `FSR2`, `DescriptorArena`, `Renderer.cpp`, etc. |
| `RT/Renderer/Backend/DX12/assets/shaders/` | HLSL source (compiled at runtime via DXC): `primary_ray`, `direct_lighting`, `indirect_lighting`, `occlusion`, `portal_retrace_ray`, `denoiser/` (SVGF/ReSTIR), `include/`, `include_shared/` (shared C/HLSL headers). |
| `RT/Renderer/Backend/DX12/DXC/DirectXTK12/FSR2/cimgui/implot/...` | Vendored third-party libs (DXC headers/lib, D3DX helpers, FidelityFX FSR2, ImGui/ImPlot, CGLTF, STB). |
| `RT/Renderer/Backend/Common/` | Interface-only library of shared renderer headers (`include/`). |
| `d1/` | The classic Descent 1 engine (`descent1.exe`). Built either with the DX12 raytracing renderer (`RT_DX12`) or the classic OpenGL renderer (`OGL`), selected by the CMake preset. |
| `d1/main/` | Game logic: `inferno.c` (entry), `menu.c`, `gameseq.c`, `game.c`, `config.c`, plus AI/physics/weapons/etc. |
| `d1/2d/ 3d/ maths/ mem/ misc/ texmap/ ui/ ...` | Classic Descent subsystems (software renderer, math, sound, UI). |
| `d1/arch/` | Platform abstraction (SDL window/input/audio, `win32`, `ogl`). |
| `d1/arch/ogl/dmrp.c/.h` | Optional DMRP SGV vault reader + basecolor/emissive texture loader for the classic OpenGL backend (uses vendored `bcdec` and `stb_image`). DMRP files are user-provided only — never bundle/redistribute them. |
| `d1/assets/` | Custom game assets: `textures/`, `render_presets/` (e.g. `default.vars`, `gamer.vars`), `splash-logo/`, `cockpit_textures/`. |
| `sdl-master/`, `sdl-mixer-master/`, `physfs-main/`, `libfresample/`, `bcdec/`, `sgv-archiver/` | Vendored third-party dependencies (SDL 1.2, SDL_mixer 1.2, PhysFS, resampler, BCn texture decoder, save-game archiver). |
| `licenses/` | **Canonical licensing source**: NOTICE, LICENSES.txt, all full third-party license texts (including `bcdec-MIT.txt` / `stb_image-MIT.txt`), and the Descent shareware LICENCE.TXT / README.TXT. Copied automatically by both ship presets (`directx12-win-ship`, `openGL-x64-ship`); other presets need it copied manually (see §8). |
| `out/` | CMake build + install output (binary dir per preset is `out/build/<preset>`). Not committed. |
| Root scripts | `CMakePresets.json` (build matrix), `vcpkg.json` (package deps), `PNGToDDS.py`, `copy_shaders.bat`, `copy_textures.bat` (manual asset sync into build dirs). |
| `README.md` | End-user play/in-game controls. |

> Note on module coupling: `d1/CMakeLists.txt` pulls the RT engine files in
> through `$ENV{RT_EXT_CODE_DIR}` (set by `RT/CMakeLists.txt`), so the RT
> module must be configured ahead of the `d1` module in the build.

---

## 2. Prerequisites for building and debugging

The build is Windows + MSVC only for both backends (the `directx12-*` and
`openGL-x64-*` presets target the MSVC compiler, Ninja, x64).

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

- **Graphics Tools** (the Windows optional feature) — **DirectX 12 Debug builds
  only** (needed for the D3D12 debug layer / GPU-based validation / DRED; the
  OpenGL backend never uses it). Install via *Settings → Apps → Optional
  features → Add a feature → "Graphics Tools"*. Without it,
  `D3D12GetDebugInterface()` returns `DXGI_ERROR_SDK_COMPONENT_MISSING` (this is
  handled gracefully, see §7).

> The DirectX 12 backend additionally requires a GPU with D3D12 Raytracing Tier
> 1.0 (DXR) support at runtime. The classic OpenGL backend runs on non-DXR
> hardware and is the fallback option (see §3.2 / §3.5).

---

## 3. Build types (CMake presets)

The repository provides **two alternative versions of the game**, selected by
CMake's `GRAPHICS_API` setting and separate presets in `CMakePresets.json`. Both
produce `descent1.exe` in `out/build/<preset>/d1/`, but they are different
renderer builds:

- **DirectX 12 raytracing** (`GRAPHICS_API=DirectX12`, macro `RT_DX12`) — the
  main raytraced version. Requires a DXR Tier 1.0-capable GPU and uses
  `Renderer.dll`, DXC shaders, and the full DX12 asset tree.
- **Classic OpenGL** (`GRAPHICS_API=OpenGL`, macro `OGL`) — the alternative
  non-raytraced version for hardware without DXR support. It compiles the
  DXX-Rebirth fixed-function OpenGL renderer (`d1/arch/ogl/`) instead of using
  `Renderer.dll`; it needs no D3D12, DXC, or `D3DCOMPILER_47.dll`. It can
  optionally consume user-provided DMRP vault textures (never bundled; see §9).

### 3.1 Presets for DirectX 12 raytracing

| Preset | `CMAKE_BUILD_TYPE` | Notes |
|--------|--------------------|-------|
| `directx12-win-ship` | `Release` | **DirectX 12 shipping build.** Defines `SHIPPING_BUILD`, `_RELEASE`, `RELEASE`; sets `BUNDLE_LICENSES=ON`; builds `descent1` as a `WIN32` subsystem app (no console). Playable Release test build that automatically copies `licenses/` into the output, making it redistribution-ready (after assembling per §5.1). |
| `directx12-win-debug` | `Debug` | Normal raytracing Debug build (console). Defines `_DEBUG`, `DEBUG`. Most useful for development/debugging. |
| `directx12-win-release` | `RelWithDebInfo` | "Release-with-debug-info", no `SHIPPING_BUILD`, `BUNDLE_LICENSES` stays `OFF` (binaries only — not for redistribution). |

### 3.2 Presets for classic OpenGL

| Preset | `CMAKE_BUILD_TYPE` | Notes |
|--------|--------------------|-------|
| `openGL-x64-debug` | `Debug` | Classic OpenGL Debug build (console, debug CRT). For OpenGL development/debugging. |
| `openGL-x64-release` | `Release` | Classic OpenGL Release build (`WIN32` subsystem app, release CRT, defines `SHIPPING_BUILD`). `BUNDLE_LICENSES` stays `OFF` (binaries only — copy `licenses/` manually, see §8). |
| `openGL-x64-ship` | `Release` | **Classic OpenGL shipping build.** Inherits `openGL-x64-release` and sets `BUNDLE_LICENSES=ON`; automatically copies `licenses/` into the output alongside the OpenGL executable and splash assets, ready to assemble per §5.2. |

### 3.3 Common build-type macros and "release" vs. "ship"

`CMakeLists.txt` maps build types to preprocessor macros: `Debug` → `_DEBUG`,
`RelWithDebInfo` → `_RELEASE`/`RELEASE`, `Release` → `_RELEASE`/`RELEASE`/
`SHIPPING_BUILD`. `GRAPHICS_API` (`DirectX12` or `OpenGL`) drives the
`RT_DX12` / `OGL` macro.

- A **plain release** build (`BUNDLE_LICENSES=OFF`, default) produces
  **binaries only** — no license files are copied. `openGL-x64-release` is a
  plain release build; never redistribute it without adding the full
  `licenses/` folder yourself.
- A **ship** build (`BUNDLE_LICENSES=ON`) produces binaries **plus** a copy of
  `licenses/` in `<build>/d1/licenses/`. There is one ship preset per backend:
  `directx12-win-ship` (DirectX 12 raytracing) and `openGL-x64-ship` (classic
  OpenGL). Both are the redistribution-ready starting points for their backend.
- **DMRP files must never be bundled or redistributed.** DMRP is an optional,
  user-provided third-party mod whose own license prohibits any form of
  distribution. No build preset downloads, copies, or packages DMRP files, and
  none may be added to the repository, build outputs, releases, or shipment
  folders (`vaults`, `*.sgv`, extracted textures/materials, archives). Users
  obtain and install DMRP separately and locally if they want it; the game runs
  without it on the original Descent assets.

### 3.4 Build for DirectX 12 (raytracing)

Configure with a DirectX 12 preset, then build. `VCPKG_ROOT` must point at the
vcpkg checkout:

```bat
set VCPKG_ROOT=C:\path\to\vcpkg
cmake --preset directx12-win-debug
cmake --build out\build\directx12-win-debug
```

The `directx12-win-ship` preset is configured/built the same way with
`cmake --preset directx12-win-ship` / `cmake --build out\build\directx12-win-ship`.
The `copy_shaders.bat` / `copy_textures.bat` scripts manually sync the latest
DX12 shader/texture assets into the debug/release build dirs when hot-editing
(the CMake build also copies them automatically, see §5.1). Neither the build
nor these scripts copy DMRP files: DMRP is optional user-provided content and
must never be bundled into build outputs or releases (see §9).

### 3.5 Build for OpenGL (classic, non-raytraced)

Use the OpenGL presets for the alternative non-raytraced build. It compiles the
classic `d1/arch/ogl/` renderer and links `opengl32`, `glu32`, and the vendored
`bcdec` static library. No DXR-capable GPU, `Renderer.dll`, or DXC runtime is
needed:

```bat
set VCPKG_ROOT=C:\path\to\vcpkg

:: plain Release build (binaries only; add licenses/ manually for redistribution)
cmake --preset openGL-x64-release
cmake --build out\build\openGL-x64-release --target descent1

:: shipping build (same binaries + licenses/ copied automatically)
cmake --preset openGL-x64-ship
cmake --build out\build\openGL-x64-ship --target descent1
```

- Build the `descent1` target to avoid compiling the unused DX12 `Renderer.dll`
  (the default `ALL` target still builds the DX12 renderer target too).
- Outputs: `out\build\openGL-x64-release\d1\descent1.exe` (plain Release),
  `out\build\openGL-x64-ship\d1\descent1.exe` (ship, includes `licenses\`), and
  `out\build\openGL-x64-debug\d1\descent1.exe` (console Debug build).
- `openGL-x64-release` and `openGL-x64-ship` are `WIN32` subsystem apps using
  the release CRT; the debug preset uses the debug CRT (same runtime rules as
  §5.3). `openGL-x64-ship` inherits `openGL-x64-release` and turns on
  `BUNDLE_LICENSES=ON`, copying the full `licenses/` folder next to the binary.
- The OpenGL build copies only `assets\splash-logo\`, not the DX12
  `assets\shaders` / `assets\textures` trees.
- Optional, user-provided DMRP vaults placed locally in the run folder are
  picked up automatically; never bundle or redistribute DMRP files with the
  OpenGL build/shipment (see §9).

---

## 4. How to run the different builds

Both backends run their own `descent1.exe` **from inside the build output folder**
(or shipment folder), because the game resolves data/assets relative to the
current working directory. The `RT_AUTOSTART=1` shortcut (§6) and `-safelog`
troubleshooting flag work for both the DirectX 12 and OpenGL executables.

### 4.1 Run the DirectX 12 raytracing build

The build output lives under `out/build/<preset>/d1/`:

```bat
cd out\build\directx12-win-debug\d1
descent1.exe
```

For the ship build the same folder is `out\build\directx12-win-ship\d1\`. The
ship build's POST_BUILD step also copies the `licenses/` folder (NOTICE,
LICENSES.txt, all full license texts, Descent shareware LICENCE.TXT /
README.TXT) into this output directory. **`descent.hog` / `descent.pig` are
never copied by the build** (the old POST_BUILD copy was intentionally removed
from `d1/CMakeLists.txt`). A developer testing locally must manually place
their own private copies next to `descent1.exe`; never commit them or include
them in a build/shipment you distribute (see §5.1 and §8). `descent.cfg` is
generated on first run from engine defaults (it is **not** in the repo and
**not** created until the game writes it).

**Recommended DirectX 12 ship work-flow:** because the *ship* output is what we
ship/verify, always test with the ship build. Use the `RT_AUTOSTART` shortcut
(see §6) for headless-ish automated verification:

```bat
cd out\build\directx12-win-ship\d1
set RT_AUTOSTART=1
descent1.exe
```

The program starts, a window opens, level 1 loads, and the process should stay
alive rather than crashing.

Optional DMRP vaults are user-provided only: if the user installs them locally
next to `descent1.exe`, the DirectX 12 backend picks them up, but **never add
DMRP files to a build or shipment you distribute** — DMRP's license prohibits
redistribution (see §9).

### 4.2 Run the OpenGL build

Run the classic OpenGL executable from its own output folder:

```bat
cd out\build\openGL-x64-ship\d1
descent1.exe
```

(Use `out\build\openGL-x64-release\d1\` for the plain Release build without
bundled licenses, or `out\build\openGL-x64-debug\d1\` for the console Debug
build.)
It does not load `Renderer.dll`, `dxcompiler.dll`, `dxil.dll`,
`D3DCOMPILER_47.dll`, or `assets\shaders` / `assets\textures`. The same
`RT_AUTOSTART=1` and `-safelog` flags apply. A user may locally place the
optional, user-provided DMRP files (`vaults` + `DMRP-*.sgv`) next to their own
`descent1.exe` to use high-resolution textures/materials; without them the
classic Descent textures are used automatically. **Never bundle or redistribute
DMRP files with the OpenGL build or shipment** — DMRP's license prohibits any
form of distribution (§9). Likewise, `descent.hog` / `descent.pig` are never
copied by the build: for local testing a developer manually places private
copies beside `descent1.exe`, but they must never be included in an OpenGL
build/shipment either (see §8).

---

## 5. Shipment folder structure (per backend)

A self-contained **run/shipment folder** is a flat directory holding everything
needed to run `descent1.exe` outside the build tree. The contents differ by
backend. The essential rule is: **assemble a fresh folder from the build output
of that exact preset, and never mix Debug and Release runtimes.** The game reads
from the current working directory, so run `descent1.exe` from inside the
shipment folder.

> **Licensing warning for both backends:** never put DMRP files (`vaults`,
> `DMRP-*.sgv`, extracted textures/materials, or archives) into a shipment
> folder, release archive, or build output you distribute. DMRP is an optional
> user-provided mod whose license prohibits any form of distribution; users
> install it locally themselves if they choose to (see §9).
>
> **Never copy `DESCENT.HOG` or `DESCENT.PIG` into a build or shipment.** Game
> data is not part of this project and is not redistributed with it, regardless
> of shareware/full-version licensing. Only the developer/user may manually place
> their own local copies in a private run folder for testing/playing (see §8).

### 5.1 DirectX 12 raytracing shipment folder

| Item | Source | Notes |
|------|--------|-------|
| `descent1.exe` | `out/build/<preset>/d1/descent1.exe` | The game executable for that config. |
| `Renderer.dll` | `out/build/<preset>/d1/Renderer.dll` | The DX12 raytracing renderer DLL. |
| `dxcompiler.dll`, `dxil.dll` | `out/build/<preset>/d1/` | DXC shader compiler (copied there by the Renderer POST_BUILD step). |
| `FLAC.dll`, `ogg.dll`, `vorbis.dll`, `vorbisfile.dll`, `mpg123.dll` | `out/build/<preset>/d1/` | Audio codecs (vcpkg), copied into the build output during the build. |
| `D3DCOMPILER_47.dll` | Windows SDK `bin/<ver>/x64/` (or `C:\Windows\System32`) | Legacy D3D compiler for older shader path. |
| `assets\` (full tree) | `out/build/<preset>/d1/assets/` | Shaders + textures + presets + cockpit/splash. Copied by the CMake asset copy targets. |
| ~~`descent.hog`, `descent.pig`~~ | **(NOT PART OF SHIPMENT)** | **NEVER copy into a shipment/build.** Not in the repo and never copied by the build. Only the developer/user may manually place private local copies in their own testing run folder; do not redistribute them (see §8). |
| `licenses\` (whole folder) | `out/build/<preset>/d1/licenses/` | **Ship builds only** (`BUNDLE_LICENSES=ON`). NOTICE, LICENSES.txt, all full license texts, Descent shareware LICENCE.TXT / README.TXT. This is what makes the ship folder licensing-compliant. |
| VC runtime DLLs | see §5.3 | Release CRT for ship/release; debug CRT for Debug builds. |

> `descent.cfg` is **not** copied — it is generated at runtime with engine
> defaults. No `render_settings.vars` override is present; we use engine
> defaults (do not add one unless intentionally tweaking rendering).
>
> **Do NOT add `descent.hog` / `descent.pig` to a DirectX 12 shipment either.**
> They are user/developer-supplied game data, never copied by the build, and
> must not be redistributed with this project regardless of shareware/full
> licensing. A developer testing locally may manually place private copies in
> their own run folder only.
>
> **Do NOT add DMRP files to a DirectX 12 shipment.** DMRP vaults are optional
> user-provided mod data and may never be redistributed; users install them
> locally themselves if desired (see §9).

### 5.2 OpenGL shipment folder (classic backend)

An OpenGL shipment is much smaller than a DirectX 12 shipment. Build
`openGL-x64-ship` for a redistribution-ready set; `openGL-x64-release` is the
same binary without automatic license bundling.

| Item | Source | Notes |
|------|--------|-------|
| `descent1.exe` | `out/build/<preset>/d1/descent1.exe` | OpenGL build executable (`openGL-x64-ship` / `openGL-x64-release` / `openGL-x64-debug`). |
| `FLAC.dll`, `ogg.dll`, `vorbis.dll`, `vorbisfile.dll`, `mpg123.dll` | `out/build/<preset>/d1/` | Audio codecs (vcpkg), copied into the build output during the build. |
| `assets\splash-logo\` | `out/build/<preset>/d1/assets/splash-logo/` | The only asset tree the OpenGL build copies. |
| ~~`descent.hog`, `descent.pig`~~ | **(NOT PART OF SHIPMENT)** | **NEVER copy into a shipment/build.** Not in the repo and never copied by the build. Only the developer/user may manually place private local copies in their own testing run folder; do not redistribute them (see §8). |
| `licenses\` (whole folder) | `out/build/<preset>/d1/licenses/` | **Auto-copied by `openGL-x64-ship`** (`BUNDLE_LICENSES=ON`). For `openGL-x64-release` / `-debug` (`BUNDLE_LICENSES=OFF`), copy it manually from the repo `licenses/`. Include the `bcdec-MIT.txt` and `stb_image-MIT.txt` texts used by the OpenGL build. |
| VC runtime DLLs | see §5.3 | Release CRT for `openGL-x64-ship` / `openGL-x64-release`; debug CRT for `openGL-x64-debug`. |
| *(optional, local user install only)* `vaults` + `DMRP-*.sgv` | user-provided DMRP | Optional nice-to-have DMRP textures (see §9); game runs without them on default Descent graphics. **Never bundle or redistribute DMRP files — DMRP's license prohibits any distribution.** |

**Do not copy** `Renderer.dll`, `dxcompiler.dll`, `dxil.dll`,
`D3DCOMPILER_47.dll`, or the DX12 `assets\shaders` / `assets\textures` trees —
the OpenGL executable does not use them. **Never copy or bundle `descent.hog` /
`descent.pig` or DMRP files** (`vaults`, `*.sgv`, textures/materials,
archives) into an OpenGL shipment. Game data is supplied only by the
developer/user manually placing private local copies for testing; DMRP is an
optional user-installed mod whose license prohibits any form of distribution
(see §8 and §9).

### 5.3 VC runtime DLLs (both backends)

- **Debug** (`directx12-win-debug` or `openGL-x64-debug`): must bundle the
  **debug CRT** from
  `$(VS)\VC\Redist\MSVC\<ver>\debug_nonredist\x64\Microsoft.VC145.DebugCRT\`
  (these are the `*d.dll` files: `vcruntime140d.dll`, `msvcp140d.dll`,
  `concrt140d.dll`, `vccorlib140d.dll`, etc.). Debug builds are dynamically
  linked to the debug CRT, which is **not** redistributed via the normal
  vc_redist.
- **Release / ship** (`directx12-win-ship`, `openGL-x64-ship`, or plain
  `openGL-x64-release`): bundle the **release CRT** from
  `$(VS)\VC\Redist\MSVC\<ver>\x64\Microsoft.VC145.CRT\` (`vcruntime140.dll`,
  `msvcp140.dll`, `msvcp140_1.dll`, `concrt140.dll`, `vccorlib140.dll`, ...),
  so the game runs on machines without vc_redist installed.
- **RelWithDebInfo** (`directx12-win-release`): same as Release (dynamic CRT,
  release redistributables) — bundle the release CRT.

### 5.4 DirectX 12 reference shipment folders and procedure

We recreated fresh DirectX 12 run folders for verification:

- `DXX-Raytracer-debug` → assembled from `out/build/directx12-win-debug/d1` +
  debug CRT + `D3DCOMPILER_47.dll` (missing the debug CRT is exactly what used
  to make the Debug build fail to start).
- `DXX-Raytracer-release` → assembled from `out/build/directx12-win-ship/d1` +
  release CRT + `D3DCOMPILER_47.dll`.

Procedure when recreating a DirectX 12 shipment folder:
1. Delete/create the folder fresh (never carry files over from another config).
2. Copy `descent1.exe`, `Renderer.dll`, and the codec/DXC DLLs from that
   config's build output.
3. Copy the release *or* debug CRT bundle (matching the build type, §5.3).
4. Copy `D3DCOMPILER_47.dll` and the full `assets\` tree.
5. **Copy the `licenses\` folder** (`out/build/<preset>/d1/licenses/`). For the
   ship build this is already present from the POST_BUILD step; for any other
   config assemble it manually (see §8).
6. **Do NOT add `descent.hog` / `descent.pig` to the shipment.** For local
   verification only, the developer manually places their own private copies in
   a separate local test copy; distributed shipment folders must never contain
   them.
7. Run `descent1.exe` from inside the folder.

For an **OpenGL shipment**, use the smaller file list in §5.2 instead (no
`Renderer.dll`, DXC DLLs, `D3DCOMPILER_47.dll`, or DX12 shader/texture assets).
**Never add `descent.hog` / `descent.pig` or DMRP vault files to either shipment
type:** game data is user/developer-supplied only and DMRP is optional
user-provided content whose license prohibits any form of distribution; users
who want either must obtain/install them separately and locally (see §8/§9).

---

## 6. `RT_AUTOSTART` developer shortcut

> **Note:** this is added to ease automated verification (drops into level 1
> without navigating menus/briefings). It is not the focus of this document.

This shortcut works for **both the DirectX 12 and OpenGL** executables. Set the
`RT_AUTOSTART` environment variable before launching to start a new single-player
game at level 1 immediately (skips titles, the main menu, and the briefing/2D
intro). Implemented in `d1/main/inferno.c`, `d1/main/menu.c`
(`do_new_game_menu` → `new_player_config()`, `Difficulty_level`,
`StartNewGame(1)`), and `d1/main/gameseq.c` (skip briefings). `new_player_config()`
is called here so `PlayerCfg.maxFps` is initialized (avoids a divide-by-zero).

```bat
:: DirectX 12 raytracing build (or use an OpenGL build folder)
cd out\build\directx12-win-ship\d1
set RT_AUTOSTART=1
descent1.exe
set RT_AUTOSTART=
```

If it is set, the program starts, level 1 loads, and the process keeps running —
used to confirm the build boots and renders.

---

## 7. Findings: D3D12 debug layer and raytracing on AMD GPUs

> **Scope:** DirectX 12 raytracing backend only. The classic OpenGL backend does
> not use D3D12, DXR, the debug layer, or `Renderer.dll`; none of the issues in
> this section apply to `openGL-x64-*` builds.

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

> **DMRP is NOT part of any compliant release or source distribution.** The
> DMRP project's own license prohibits any form of distribution. Never include
> DMRP files (`vaults`, `*.sgv`, extracted textures/materials, or archives) in
> the repository, a ship folder, or any release; DMRP is only an optional
> user-installed extra (see §9).

### 8.1 The canonical license source: `licenses/` folder

All compliance documentation lives in a single folder in the repo:
**`licenses/`**. It contains:

| File | Governs / is | License |
|------|--------------|---------|
| `LICENSES.txt` | Project summary of every component + redistributor checklist | — |
| `NOTICE` | Copyright attributions for all third-party software + data | — |
| `COPYING-D1X.txt` | `descent1.exe` (D1X-Rebirth / original Parallax source) | D1X-Rebirth (non-commercial) |
| `LICENCE.TXT`, `README.TXT` | Descent 1.4 shareware **terms documentation** (not the game data itself) | Shareware (non-commercial, unmodified) |
| ~~`DESCENT.HOG`, `DESCENT.PIG`~~ | **User-provided game data — NEVER included in the repo, builds, or shipments** | Not redistributed by this project; user/developer places private local copies only |
| `COPYING-SDL-1.2.txt` | SDL 1.2.15 (compiled into `descent1.exe`) | **LGPL-2.1** |
| `SDL_mixer-1.2-zlib.txt` | SDL_mixer 1.2.13 | zlib |
| `PhysicsFS-zlib.txt` | PhysicsFS 3.2.0 | zlib |
| `libfresample-BSD-3.txt` | resampler | BSD-3 |
| `bcdec-MIT.txt` | bcdec v0.985 (compiled into the OpenGL `descent1.exe` via `d1/arch/ogl/dmrp.c`) | MIT (dual MIT / Unlicense, used under MIT) |
| `stb_image-MIT.txt` | stb_image v2.27 (compiled into the OpenGL `descent1.exe` via `dmrp.c`, also used by `Renderer.dll`) | MIT (dual MIT / Unlicense, used under MIT) |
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

### 8.2 "Release" vs. "ship" build distinction (per backend)

| Backend / preset | `BUNDLE_LICENSES` | Output | Redistribution-ready? |
|------------------|-------------------|--------|------------------------|
| DirectX 12: `directx12-win-ship` | `ON` | binaries **+** `licenses/` folder | ✅ yes (after assembling shipment per §5.1) |
| DirectX 12: all other `directx12-*` presets | `OFF` | binaries only | ❌ no — add the full `licenses/` folder manually |
| OpenGL: `openGL-x64-ship` | `ON` | OpenGL binaries **+** `licenses/` folder | ✅ yes (after assembling shipment per §5.2) |
| OpenGL: `openGL-x64-release` / `openGL-x64-debug` | `OFF` | OpenGL binaries only | ❌ no — add the full `licenses/` folder manually (§5.2) |

- `BUNDLE_LICENSES` is an `OFF`-by-default option (`CMakeLists.txt`). The two
  ship presets, `directx12-win-ship` and `openGL-x64-ship`, turn it `ON`.
- When `ON`, `d1/CMakeLists.txt` POST_BUILD copies the repo `licenses/` folder
  into `<build>/d1/licenses/` and installs it.
- A **plain release** (any non-ship preset, including `openGL-x64-release`)
  produces binaries only — never redistribute it without adding `licenses/`.
- A **ship** build (`directx12-win-ship` or `openGL-x64-ship`) produces binaries
  plus the compliant `licenses/` folder automatically.
- **`DESCENT.HOG` / `DESCENT.PIG` must never be distributed with this project.**
  The build and shipment scripts never copy them. They are not part of the
  repository or either ship bundle; only the developer/user may manually place
  private local copies in their own run/testing folder. Do not add them to any
  build output, release archive, or shipment folder — even shareware versions,
  despite their conditional distribution terms.
- **DMRP files must never be distributed.** DMRP's license prohibits any form
  of distribution. DMRP vaults (`vaults`, `*.sgv`), extracted textures/materials,
  and archives are user-provided optional mod data, are not part of the
  repository or either ship bundle, and must never be included in source
  archives, builds, releases, or shipment folders. Users install DMRP separately
  and locally if they want it.

### 8.3 How to build a cleanly compliant release (checklist per backend)

**DirectX 12 raytracing ship build:**
1. Configure/build the ship preset:
   ```bat
   set VCPKG_ROOT=C:\path\to\vcpkg
   cmake --preset directx12-win-ship
   cmake --build out\build\directx12-win-ship
   ```
2. The output folder `out\build\directx12-win-ship\d1\` contains the binaries,
   `assets\`, and the `licenses\` folder (auto-copied).
3. Assemble the shipment folder per §5.1 (fresh folder; copy exe, DLLs, CRT
   matching build type, `D3DCOMPILER_47.dll`, `assets\`, **`licenses\`**).
4. **Do NOT include `descent.hog` / `descent.pig` in the shipment.** The
   shareware `LICENCE.TXT` / `README.TXT` docs are already part of `licenses/`.
   For local testing only, a developer may manually place their own private
   game-data copies in a separate local test folder.
5. Verify the `licenses\` folder is byte-for-byte the repo's `licenses/`.

**Classic OpenGL ship build:**
1. Configure/build the OpenGL ship preset:
   ```bat
   set VCPKG_ROOT=C:\path\to\vcpkg
   cmake --preset openGL-x64-ship
   cmake --build out\build\openGL-x64-ship --target descent1
   ```
2. The output folder `out\build\openGL-x64-ship\d1\` now contains the OpenGL
   `descent1.exe`, audio DLLs, `assets\splash-logo\`, and the auto-copied
   `licenses\` folder (including `bcdec-MIT.txt` and `stb_image-MIT.txt`).
3. Assemble the smaller shipment folder per §5.2 (fresh folder; copy exe, audio
   DLLs, `assets\splash-logo\`, CRT matching build type, **`licenses\`**).
   **Do NOT include `descent.hog` / `descent.pig`** — a developer testing
   locally may manually place private copies in a separate local test folder.
4. Verify `licenses\` is byte-for-byte the repo's `licenses/`.

If using the plain `openGL-x64-release` preset instead (`BUNDLE_LICENSES=OFF`),
copy the complete repo `licenses/` folder into the shipment manually; never
redistribute a non-ship build without it.

**Requirements that make it compliant (do not break):**
- **Free and non-commercial only.** No fees, no bundling with a commercial
  product/service. Cannot distribute for revenue.
- **NEVER include `DESCENT.HOG` / `DESCENT.PIG` in the repo, build outputs,
  releases, or shipments.** They are user/developer-supplied game data only:
  keep any local copies unmodified, do not commit them, and never copy them via
  build/shipment scripts or manually include them in a distributed folder — even
  shareware versions, regardless of conditional shareware terms. Only a
  developer/user may manually place private copies in their own local
  test/play folder.
- **Keep the `LICENCE.TXT` + `README.TXT`** (the shareware terms) intact —
  only their *content* matters legally; renaming is fine, altering content is not.
- **`LICENSES.txt` / `NOTICE` must accompany** the distribution so recipients get
  the copyright notices and license pointers (this is what zlib/BSD/LGPL NCSA
  require).
- **LGPL components need their license text + a source offer, in the same
  distribution**: `COPYING-SDL-1.2.txt` (SDL), `mpg123-LGPL-2.1.txt` + source
  offer (mpg123). Both are present in the `NOTICE`/`licenses/` folder.
- **Permissive OpenGL-build dependencies**: keep `bcdec-MIT.txt` (bcdec,
  MIT/Unlicense, used under MIT) and `stb_image-MIT.txt` (stb_image v2.27,
  MIT/Unlicense, used under MIT) alongside the other license texts whenever
  distributing the OpenGL `descent1.exe`.
- **NEVER distribute DMRP files.** DMRP's own license prohibits any form of
  distribution. Do not include `vaults`, `DMRP-*.sgv`, extracted DMRP
  textures/materials, or DMRP archives in the repository, a ship/release
  archive, or a shipment folder. DMRP is an optional user-installed extra only;
  the game is complete and playable without it on original Descent graphics.

---

## 9. Optional DMRP asset vaults (OpenGL backend support)

> **LICENSING WARNING — DO NOT DISTRIBUTE DMRP FILES.** The DMRP project's
> license prohibits any form of distribution. DMRP is an optional nice-to-have
> fan mod that users may obtain and install locally at their own choice. Never
> commit, bundle, copy, or redistribute DMRP files — including the `vaults`
> manifest, `*.sgv` archives, extracted textures/materials, or DMRP archives —
> in the repository, build outputs, release archives, or shipment folders. The
> game is complete and playable without DMRP using original Descent assets.

### 9.1 What DMRP is and how each backend uses it

The Descent Material Replacement Project (DMRP, e.g. v0.30) is an optional,
separately distributed fan-made asset pack providing high-resolution PBR
textures and `.material` definitions. It is **not** in the repo, is **not**
bundled with the game or source distribution, and its own license prohibits
any form of redistribution.

DMRP support differs by backend:

- **DirectX 12 raytracing:** already consumes the full DMRP PBR material set
  through `RT/Core/Vault.cpp` and `RT/RTmaterials.c` (basecolor, normal,
  metalness, roughness, emissive, height, material flags).
- **Classic OpenGL:** supports the same vaults via the added
  `d1/arch/ogl/dmrp.c/.h` loader, limited to basecolor + folded emissive maps
  because it has no PBR shader pipeline (details below).

For **both backends**, a user who has separately obtained DMRP may **locally**
place these **three files** in their own run folder next to `descent1.exe`:

- `vaults` — text manifest listing SGV archives to search, one filename per
  line; `#` starts a comment; missing archive files are ignored.
- `DMRP-v0.30_0.sgv`, `DMRP-v0.30_1.sgv` — SGV v1.0 asset vaults.

**These files are a local user install only — never include them in anything
you build, ship, publish, or redistribute.** When present locally, the OpenGL
renderer automatically prefers DMRP textures over the original user-provided
`.hog` / `.pig` bitmaps (which are also never bundled; see §8). **All DMRP files are optional and fallback is per texture:** if
`vaults` is absent, an SGV is missing/unreadable, or a material/texture is not
found/unsupported, the loader returns failure and `ogl_loadbmtexture_f()`
continues with the classic Descent texture path. Missing emissive files are
also non-fatal (the DMRP basecolor is still used). Without any DMRP files, both
backends run normally on the original Descent assets.

### 9.2 OpenGL DMRP implementation

- `d1/arch/ogl/dmrp.c` / `dmrp.h` — self-contained SGV reader and texture
  loader for the classic backend. It parses the SGV header/index (19-byte
  header, 264-byte index entries, hash function 1), reads material and texture
  files from the vaults in manifest order, with a fallback to loose files under
  `assets/textures/` on disk.
- Asset paths mirror the raytracer (`RT/RTmaterials.c`):
  - bitmap names are lowercased and `#` becomes `_` (e.g. `door04#0` →
    `door04_0`);
  - defaults are `assets/textures/<name>_basecolor` and
    `assets/textures/<name>_emissive`;
  - `assets/textures/<name>.material` may override `albedo_texture`,
    `emissive_texture`, `emissive_strength`, and `emissive_color`;
  - `.dds` is tried first, then `.png`.
- DDS BC1/BC2/BC3/BC7 basecolor/emissive maps are decoded with the vendored
  `bcdec/` library (built as a static CMake target; `bcdec/bcdec_impl.c` holds
  `BCDEC_IMPLEMENTATION`). PNG maps are decoded with the in-tree `stb_image.h`;
  `dmrp.c` defines `STB_IMAGE_IMPLEMENTATION` / `STBI_ONLY_PNG` for the OpenGL
  build.
- `d1/arch/ogl/ogl.c`:
  - `ogl_loadbmtexture_f()` tries `dmrp_load_basecolor()` before the original
    bitmap upload path.
  - On success it uploads RGBA directly; `ogl_loadtexture()` has a fast path for
    power-of-two RGBA data (`data_format > 0`) that bypasses the small
    screen-sized `texbuf`.
  - With DMRP active and `-safelog`, each replacement logs
    `DMRP: loaded assets/textures/... (WxH) for bitmap ...`.
- The classic OpenGL renderer is fixed-function, so it only consumes:
  - **basecolor/albedo** as the texture, and
  - **emissive**: the emissive map is premultiplied by alpha, multiplied by
    the material's `emissive_color` and `emissive_strength`, and added/clamped
    into the basecolor pixels. This keeps ceiling lights, enemy eyes/lights, and
    monitor panels bright instead of black.
- **Not supported in the OpenGL build:** normal, metalness, roughness, and
  height maps, PBR shading, parallax/raytraced effects, and material
  `blackbody` / `is_light` behavior beyond the folded emissive contribution.
  The raytraced DX12 backend still uses the full PBR material set.
- DMRP basecolor maps are mostly 512/1024/2048 px BC7; expect a noticeable
  one-time decode/upload hitch when level textures first load (and high VRAM
  usage), then normal frame rates once loaded.

### 9.3 Validation checklist

- DMRP present (`vaults` + both SGV files): the log reports 199 loaded DMRP
  textures in level 1 and high-resolution graphics/emissive lights are shown.
- No DMRP files: 0 `DMRP:` log lines, the game starts and renders the original
  Descent graphics normally.
- `vaults` present but SGV files missing: 0 `DMRP:` log lines, normal fallback
  to original graphics and the process stays alive.

### 9.4 Licensing

`bcdec` v0.985 (Sergii "iOrange" Kudlai) is dual-licensed MIT / Unlicense and
used under MIT (`licenses/bcdec-MIT.txt`). `stb_image` v2.27 (Sean Barrett) is
dual-licensed MIT / Unlicense and used under MIT
(`licenses/stb_image-MIT.txt`). Both are included in `licenses/NOTICE` and
`licenses/LICENSES.txt`.

**DMRP assets are NOT licensed for redistribution by this project.** DMRP's own
license prohibits any form of distribution. They are user-provided optional
content only: do not commit, bundle, extract, or redistribute `vaults`,
`*.sgv`, DMRP textures/materials, or DMRP archives with the game, source,
builds, or shipments. The code in `dmrp.c` only reads files the user supplies
locally; `licenses/NOTICE` and `licenses/LICENSES.txt` repeat this warning.

---

## 10. Quick reference

- **Vendored engine deps** live in-repo (SDL 1.2, SDL_mixer, PhysFS, fresample,
  bcdec, sgv-archiver); **audio codecs** come from vcpkg (`vcpkg.json`).
- `RT_DX12` vs `OGL` macro selects the backend. `Release` builds define
  `SHIPPING_BUILD`; `BUNDLE_LICENSES=ON` in `directx12-win-ship` and
  `openGL-x64-ship` also copies `licenses/` into the output. Raytracing shaders
  are compiled at runtime by DXC (DirectX 12 only).
- DX12 build needs a DXR Tier 1.0 GPU and `Renderer.dll`; the classic OpenGL
  presets (`openGL-x64-ship`, `openGL-x64-release`, `openGL-x64-debug`) run
  without either.
- **Game data (`descent.hog` / `descent.pig`) is never copied by the build or
  included in a shipment.** Only the developer/user may manually place private
  local copies in their own run/test folder; never redistribute them with this
  project (see §8).
- Optional DMRP support is a local user-installed extra only: a user may put
  `vaults` + `DMRP-*.sgv` in their own run folder; absent files silently fall
  back to original textures. **Never bundle or redistribute DMRP files**
  (DMRP's license prohibits any form of distribution; see §9).
- Assets are copied into the build output automatically; the `.bat` scripts are
  only for manual hot-sync while iterating on shaders/textures.
- Debug = dynamic **debug CRT** in the shipment folder; Release/ship = dynamic
  **release CRT**.
