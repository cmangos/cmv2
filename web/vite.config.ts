import { existsSync, readFileSync, readdirSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { svelte } from '@sveltejs/vite-plugin-svelte';
import { defineConfig, type Plugin } from 'vite';

// licenses.txt: the notice of every library that ends up in the page, fonts included.
function notices(): Plugin {
  return {
    name: 'notices',
    generateBundle() {
      const found = new Map<string, string>();
      // The fonts are files that the style sheet names: no module.
      const fonts = Object.keys(JSON.parse(readFileSync('package.json', 'utf8')).dependencies).map((name) => resolve('node_modules', name, 'package.json'));
      for (const id of [...this.getModuleIds(), ...fonts]) {
        const file = id.replace(/^\0/, '').split('?')[0] ?? '';
        if (!file.includes('/node_modules/')) continue;
        let dir = dirname(file);
        while (!(existsSync(join(dir, 'package.json')) && JSON.parse(readFileSync(join(dir, 'package.json'), 'utf8')).version)) dir = dirname(dir);
        const about = JSON.parse(readFileSync(join(dir, 'package.json'), 'utf8'));
        const notice = readdirSync(dir).find((name) => /^licen[cs]e/i.test(name));
        if (!notice) this.error(`${about.name} has no licence file`);
        found.set(about.name, `${about.name} ${about.version} (${about.license})\n\n${readFileSync(join(dir, notice), 'utf8').trim()}\n`);
      }
      const source = [...found.keys()].sort().map((name) => found.get(name)).join(`\n${'-'.repeat(80)}\n\n`);
      this.emitFile({ type: 'asset', fileName: 'licenses.txt', source });
    },
  };
}

export default defineConfig({
  plugins: [svelte(), notices()],
  // `npm run dev`: the page from here, the rest from a `cm` that runs on this machine.
  server: {
    port: 5173,
    proxy: { '/api': 'http://127.0.0.1:8090', '/ws': { target: 'ws://127.0.0.1:8090', ws: true } },
  },
  // Nothing inside the page itself: its rules (Content-Security-Policy) take files only.
  build: { outDir: 'dist', emptyOutDir: true, assetsInlineLimit: 0, modulePreload: { polyfill: false } },
});
