// Builds the main process, the preload script and the window's page into dist/.

import { cpSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { basename, join } from 'node:path';

const root = import.meta.dirname;
const dist = join(root, 'dist');
const dev = process.argv.includes('--dev');

async function bundle(options: Parameters<typeof Bun.build>[0]) {
  const result = await Bun.build({ sourcemap: dev ? 'linked' : 'none', ...options });
  if (!result.success) {
    for (const log of result.logs) console.error(log);
    process.exit(1);
  }
  return result.outputs.map((output) => output.path);
}

rmSync(dist, { recursive: true, force: true });
mkdirSync(join(dist, 'ui'), { recursive: true });

// `boot` loads `main.cjs` by a path it makes while running, so the two stay apart.
for (const [folder, name] of [['main', 'boot'], ['main', 'main'], ['preload', 'preload']] as const) {
  await bundle({
    entrypoints: [join(root, 'src', folder, `${name}.ts`)], outdir: dist, target: 'node', format: 'cjs', external: ['electron'],
    naming: '[name].cjs',
  });
}

const files = await bundle({
  entrypoints: [join(root, 'src/ui/main.tsx')], outdir: join(dist, 'ui'), target: 'browser', format: 'esm', minify: !dev,
  naming: { entry: '[name]-[hash].[ext]', asset: '[name]-[hash].[ext]', chunk: '[name]-[hash].[ext]' },
  define: { 'process.env.NODE_ENV': JSON.stringify(dev ? 'development' : 'production') },
});
const named = (end: string) => basename(files.find((path) => path.endsWith(end)) ?? '');
const page = readFileSync(join(root, 'src/ui/index.html'), 'utf8')
  .replace('main.css', named('.css')).replace('main.js', named('.js'));
writeFileSync(join(dist, 'ui/index.html'), page);
const icon = join(root, '../web/icon.svg');
if (existsSync(icon)) cpSync(icon, join(dist, 'ui/icon.svg'));
console.log(JSON.stringify({ ui: files.map((path) => basename(path)) }));
