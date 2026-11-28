# Raylib Mesh & Gaussian Splat Viewer

A fast, lightweight 3D mesh and Gaussian splat viewer built with C++17 and **raylib**.

## Features

- **3D Mesh & CAD Formats**:
  - `OBJ`, `FBX`, `GLB` / `GLTF`, `STL`, `PLY`, `DAE` (Collada), `3DS`, `3MF`, `WRL` / `VRML` (VRML97), `VOX` (MagicaVoxel)
  - `USD`, `USDA`, `USDC`, `USDZ` (via `lightusd`)
  - `STEP` / `STP`, `IGES` / `IGS` (via OpenCASCADE)
  - Additional Assimp-supported formats (`X3D`, `X`, `DXF`, `IFC`, `OFF`, `AC`, `ASE`, `AMF`, `B3D`, `BVH`, `IQM`, `LWO`, `LWS`, `MD2`, `MD3`, `MD5`, `MMD`, `SMD`, etc.)
- **Point Cloud Formats** (OpenGL `GL_POINTS` renderer with adjustable **Point Size**):
  - `PCD` (ASCII & binary), `XYZ`, `PTS`, `ASC`, `LAS` (uncompressed), and point-cloud `PLY`
- **Gaussian Splat Formats** (OpenGL 3.3 instanced 2D Gaussian splatting with back-to-front depth sorting):
  - `SPZ` (v1–v3), `SPLAT`, `KSPLAT` (compression levels 0–2), `SOG` (ZIP + `meta.json` + WebP), 3DGS `PLY`, and PlayCanvas `.compressed.ply`
- **Animation Selector & Timeline**:
  - Automatic detection of skeletal and node animations
  - Clip selector (`<` / `>` and dropdown list), Play/Pause, interactive timeline scrubber, loop toggle, and playback speed (`0.25x`, `0.5x`, `1x`, `2x`)
- **Viewport Overlays & Tools**:
  - **Grid**, **Wireframe** (meshes), **Bounds** with optional **Sizes** (8 corner vertices + X/Y/Z dimensions), and **Splat Size** slider
  - **Bottom-right Scale Bar**: Displays `cm`/`m`/`km` when the file specifies metric units (`GLB`/`GLTF`, `USD*`, `FBX` with `UnitScaleFactor`) and `units` for unitless formats
  - **Bottom-left Flip View**: **Flip H** (horizontal) and **Flip V** (vertical) toggles
  - **Drag & Drop**: Drop any supported file onto the window to load it

## Controls

| Input | Action |
|---|---|
| `Left Mouse Drag` / `Arrow Keys` | Rotate camera |
| `Mouse Wheel` / `-` `+` (or `=`) | Zoom in / out |
| `W` `A` `S` `D` | Move horizontally |
| `Q` / `E` | Climb / Descend |
| `Right` / `Middle Mouse Drag` | Pan |
| `Shift` | Move faster |
| `R` / `Home` | Reset camera to fit model |
| `Space` | Play / Pause animation |
| `H` | Toggle HUD |
| `F1` | Toggle Controls Help |

## Building

### Prerequisites

- CMake `>= 3.20`
- C++17 compiler (`g++` or `clang++`)
- Ninja (or Make)
- System libraries:
  - `zlib`
  - `libzip`
  - `libwebp`
  - `nlohmann_json`
  - `OpenGL` + X11/Wayland development headers (for raylib/GLFW)

`raylib` (`5.5`), `assimp` (`v5.4.3`), and `tinyusdz`/`lightusd` (`v1.0.0`) are fetched and built automatically via CMake `FetchContent`.

### Build Commands

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc) --target mesh-viewer
```

### Arch / CachyOS Package (`makepkg`)

```bash
makepkg -si
```

### Web / WASM Build (Emscripten)

Requires Emscripten (`emcmake`).

```bash
/usr/lib/emscripten/emcmake cmake -B build-web -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-web -j$(nproc) --target mesh-viewer
python3 -m http.server -d build-web 8080
```

Open `http://localhost:8080/mesh-viewer.html` in your browser and use **Open File** or drag & drop any supported file. *(Note: OpenCASCADE STEP/IGES and `.sog` are desktop-only.)*

### Using as an npm Package (`raylib-mesh-viewer`)

The `npm/` directory contains a ready-to-use ESM + TypeScript npm package (`raylib-mesh-viewer`) with modularized WASM output in `npm/dist/`.

To rebuild the npm WASM artifacts:

```bash
cmake --build build-web -j$(nproc) --target mesh-viewer-npm
```

Install from another project:

```bash
npm install /path/to/mesh-viewer/npm
```

Usage in JavaScript / TypeScript:

```js
import { createMeshViewer } from 'raylib-mesh-viewer';

const canvas = document.getElementById('viewer-canvas');
const viewer = await createMeshViewer({
  canvas,
  initialUrl: '/models/robot.glb'
});

// Load a browser File (from <input type="file"> or drag-and-drop):
await viewer.loadFile(file);

// Or load raw bytes (filename extension selects the loader):
viewer.loadBuffer('scan.spz', arrayBuffer);
```

*(If your bundler serves `.wasm` from a custom path, pass `wasmUrl: '/assets/mesh-viewer.wasm'` to `createMeshViewer`.)*

## Usage

Pass the model or splat filename on the command line:

```bash
./build/mesh-viewer path/to/model.glb
```

Show CLI help:

```bash
./build/mesh-viewer --help
```

### Sample Test Files

Sample files are included in `test/`:

```bash
./build/mesh-viewer test/cube.obj
./build/mesh-viewer test/cube.usda
./build/mesh-viewer test/anim.gltf
./build/mesh-viewer test/test.splat
./build/mesh-viewer test/test.spz
```
