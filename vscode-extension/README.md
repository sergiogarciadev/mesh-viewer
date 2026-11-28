# 3D Mesh & Gaussian Splat Viewer (VS Code Extension)

Custom editor for VS Code powered by `raylib-mesh-viewer` (WebAssembly / WebGL2).

## Setup & Local Development

1. Install dependencies (syncs `raylib-mesh-viewer` into `media/viewer/`):
   ```bash
   cd vscode-extension
   npm install
   ```
2. Open `vscode-extension/` in VS Code and press `F5` to launch an Extension Development Host, or package with `vsce package` / symlink into `~/.vscode/extensions/`.
3. Click any supported 3D file (`.glb`, `.gltf`, `.obj`, `.fbx`, `.stl`, `.ply`, `.usd*`, `.wrl`, `.vox`, `.pcd`, `.xyz`, `.las`, `.spz`, `.splat`, `.ksplat`, etc.) or right-click → **Open in 3D Mesh & Splat Viewer**.
