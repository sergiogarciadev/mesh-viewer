import createMeshViewerModule from './dist/mesh-viewer.mjs';

/**
 * Initialize a Mesh & Gaussian Splat Viewer instance bound to a <canvas> element.
 *
 * @param {object} options
 * @param {HTMLCanvasElement} options.canvas Target WebGL2 canvas element.
 * @param {string} [options.wasmUrl] Optional custom URL to mesh-viewer.wasm.
 * @param {string} [options.initialUrl] Optional URL of a 3D file to load immediately.
 */
export async function createMeshViewer(options) {
  if (!options || !options.canvas) {
    throw new Error('createMeshViewer requires a { canvas } option.');
  }

  const canvas = options.canvas;
  if (!canvas.id) {
    canvas.id = 'canvas';
  }
  canvas.addEventListener('contextmenu', (e) => e.preventDefault());

  const module = await createMeshViewerModule({
    canvas,
    locateFile: (path, scriptDirectory) => {
      if (path.endsWith('.wasm') && options.wasmUrl) {
        return options.wasmUrl;
      }
      return scriptDirectory + path;
    }
  });

  const loadBuffer = (filename, arrayBuffer) => {
    try {
      module.FS.mkdir('/tmp');
    } catch {
      // /tmp already exists
    }
    const safeName = String(filename || 'model.glb').replace(/[^a-zA-Z0-9._-]/g, '_');
    const vpath = '/tmp/' + safeName;
    const bytes = arrayBuffer instanceof Uint8Array ? arrayBuffer : new Uint8Array(arrayBuffer);
    module.FS.writeFile(vpath, bytes);
    module.ccall('load_file_from_js', null, ['string'], [vpath]);
  };

  const loadFile = async (file) => {
    const buf = await file.arrayBuffer();
    loadBuffer(file.name, buf);
  };

  const loadUrl = async (url, filename) => {
    const resp = await fetch(url);
    if (!resp.ok) {
      throw new Error(`Failed to fetch ${url}: ${resp.status} ${resp.statusText}`);
    }
    const buf = await resp.arrayBuffer();
    const inferred = filename || url.split('?')[0].split('/').pop() || 'model.glb';
    loadBuffer(inferred, buf);
  };

  if (options.initialUrl) {
    await loadUrl(options.initialUrl);
  }

  return {
    module,
    loadBuffer,
    loadFile,
    loadUrl
  };
}
