# raylib-mesh-viewer

WebAssembly (WebGL2) 3D mesh, point cloud, and Gaussian splat viewer powered by raylib, Assimp, and TinyUSDZ.

## Install

```bash
npm install raylib-mesh-viewer
# or from local repo:
npm install /path/to/mesh-viewer/npm
```

## Usage

```js
import { createMeshViewer } from 'raylib-mesh-viewer';

const canvas = document.getElementById('viewer-canvas');
const viewer = await createMeshViewer({
  canvas,
  initialUrl: '/models/robot.glb'
});

// Load from a <input type="file"> or drag-and-drop File:
fileInput.addEventListener('change', async (e) => {
  const file = e.target.files?.[0];
  if (file) await viewer.loadFile(file);
});

// Or load from an ArrayBuffer / Uint8Array:
viewer.loadBuffer('scan.spz', arrayBuffer);
```
