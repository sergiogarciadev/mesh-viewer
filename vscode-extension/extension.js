const path = require('path');
const vscode = require('vscode');

class MeshViewerEditorProvider {
  constructor(context) {
    this.context = context;
  }

  openCustomDocument(uri) {
    return { uri, dispose() {} };
  }

  async resolveCustomEditor(document, webviewPanel) {
    const webview = webviewPanel.webview;
    const mediaRoot = vscode.Uri.joinPath(this.context.extensionUri, 'media', 'viewer');

    webview.options = {
      enableScripts: true,
      localResourceRoots: [mediaRoot]
    };

    const indexUri = webview.asWebviewUri(vscode.Uri.joinPath(mediaRoot, 'index.js'));
    const wasmUri = webview.asWebviewUri(vscode.Uri.joinPath(mediaRoot, 'dist', 'mesh-viewer.wasm'));

    webview.html = this.getHtmlForWebview(webview, indexUri, wasmUri);

    webview.onDidReceiveMessage(async (msg) => {
      if (msg && msg.type === 'ready') {
        try {
          const bytes = await vscode.workspace.fs.readFile(document.uri);
          const filename = path.basename(document.uri.fsPath || document.uri.path);
          const base64 = Buffer.from(bytes.buffer, bytes.byteOffset, bytes.byteLength).toString('base64');
          webview.postMessage({
            type: 'loadFile',
            filename,
            base64
          });
        } catch (err) {
          vscode.window.showErrorMessage(`Failed to read 3D file: ${err.message || err}`);
        }
      }
    });
  }

  getHtmlForWebview(webview, indexUri, wasmUri) {
    const csp = [
      `default-src 'none'`,
      `script-src ${webview.cspSource} 'unsafe-inline' 'wasm-unsafe-eval'`,
      `style-src ${webview.cspSource} 'unsafe-inline'`,
      `connect-src ${webview.cspSource} blob: data:`
    ].join('; ');

    return `<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8" />
  <meta http-equiv="Content-Security-Policy" content="${csp}" />
  <meta name="viewport" content="width=device-width, initial-scale=1.0" />
  <title>3D Mesh &amp; Splat Viewer</title>
  <style>
    html, body {
      margin: 0;
      padding: 0;
      width: 100%;
      height: 100%;
      overflow: hidden;
      background: #1a1d24;
    }
    #canvas {
      display: block;
      width: 100%;
      height: 100%;
      border: 0 none;
      outline: none;
    }
    #loading {
      position: fixed;
      inset: 0;
      display: flex;
      align-items: center;
      justify-content: center;
      color: #dce4f2;
      font-family: system-ui, sans-serif;
      font-size: 14px;
      background: #1a1d24;
      z-index: 10;
    }
  </style>
</head>
<body>
  <div id="loading">Initializing 3D Viewer...</div>
  <canvas id="canvas" tabindex="-1"></canvas>
  <script type="module">
    import { createMeshViewer } from '${indexUri}';

    const vscode = acquireVsCodeApi();
    const canvas = document.getElementById('canvas');
    const loading = document.getElementById('loading');

    let viewerPromise = createMeshViewer({
      canvas,
      wasmUrl: '${wasmUri}'
    }).then((viewer) => {
      loading.style.display = 'none';
      vscode.postMessage({ type: 'ready' });
      return viewer;
    }).catch((err) => {
      loading.textContent = 'Failed to initialize WASM viewer: ' + (err?.message || err);
      throw err;
    });

    window.addEventListener('message', async (event) => {
      const msg = event.data;
      if (msg && msg.type === 'loadFile' && msg.base64) {
        const viewer = await viewerPromise;
        const binStr = atob(msg.base64);
        const bytes = new Uint8Array(binStr.length);
        for (let i = 0; i < binStr.length; i++) {
          bytes[i] = binStr.charCodeAt(i);
        }
        viewer.loadBuffer(msg.filename, bytes);
      }
    });
  </script>
</body>
</html>`;
  }
}

function activate(context) {
  const provider = new MeshViewerEditorProvider(context);
  context.subscriptions.push(
    vscode.window.registerCustomEditorProvider('vscode-mesh-splat-viewer.preview', provider, {
      webviewOptions: { retainContextWhenHidden: true },
      supportsMultipleEditorsPerDocument: false
    })
  );

  context.subscriptions.push(
    vscode.commands.registerCommand('vscode-mesh-splat-viewer.openWith', (uri) => {
      if (uri) {
        vscode.commands.executeCommand('vscode.openWith', uri, 'vscode-mesh-splat-viewer.preview');
      }
    })
  );
}

function deactivate() {}

module.exports = { activate, deactivate };
