import { build } from 'esbuild';
import { cpSync, mkdirSync, rmSync } from 'node:fs';
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = dirname(fileURLToPath(import.meta.url));
const repo = resolve(root, '..');
const outUi = resolve(repo, 'build/ui');
const outPreview = resolve(repo, 'build/ui-preview');

rmSync(outUi, { recursive: true, force: true });
rmSync(outPreview, { recursive: true, force: true });
mkdirSync(outUi, { recursive: true });
mkdirSync(outPreview, { recursive: true });

const common = {
  absWorkingDir: root,
  bundle: true,
  format: 'iife',
  // Coherent GT's JS engine is older than ES2019: it rejects optional catch
  // binding (`catch {`) and other post-ES2015 syntax.
  target: ['es2015'],
  minify: true,
  sourcemap: false,
  legalComments: 'none',
  jsx: 'automatic',
  jsxImportSource: 'preact',
  logLevel: 'warning',
};

await build({
  ...common,
  entryPoints: ['src/panel/main.tsx'],
  outfile: resolve(outUi, 'panel.js'),
});

cpSync(resolve(root, 'preview/index.html'), resolve(outPreview, 'index.html'));
cpSync(resolve(root, 'preview/preview.css'), resolve(outPreview, 'preview.css'));
for (const file of ['panel.js', 'panel.css']) {
  cpSync(resolve(outUi, file), resolve(outPreview, file));
}

console.log('UI built: build/ui/panel.js, panel.css (+ build/ui-preview)');
