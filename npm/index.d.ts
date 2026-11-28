export interface MeshViewerOptions {
  /** Target HTMLCanvasElement (WebGL2). */
  canvas: HTMLCanvasElement;
  /** Optional custom URL for mesh-viewer.wasm (useful for custom bundler asset paths). */
  wasmUrl?: string;
  /** Optional URL of a 3D model, point cloud, or Gaussian splat to load right after initialization. */
  initialUrl?: string;
}

export interface MeshViewerInstance {
  /** Underlying Emscripten WASM module. */
  module: Record<string, unknown>;
  /** Load a model/splat from an ArrayBuffer or Uint8Array. Filename extension determines the loader. */
  loadBuffer(filename: string, data: ArrayBuffer | Uint8Array): void;
  /** Load a browser File object (e.g. from <input type="file"> or drag-and-drop). */
  loadFile(file: File): Promise<void>;
  /** Fetch and load a model/splat from a URL. */
  loadUrl(url: string, filename?: string): Promise<void>;
}

export function createMeshViewer(options: MeshViewerOptions): Promise<MeshViewerInstance>;
