// Checks that the committed firmware/components/keyra_api/www is what this source builds. Run it after
// `npm run build`, which overwrites that folder. It compares contents, not bytes: zlib picks different
// (equally valid) gzip output on x86 and ARM, so a byte diff fails on CI for a correct commit made on a Mac.
import { execFileSync } from 'node:child_process';
import { readFileSync, readdirSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { gunzipSync } from 'node:zlib';

const DIR = 'firmware/components/keyra_api/www';

// The whole gzip member and nothing after it: a browser and Node may treat trailing bytes differently.
function gunzip(name, bytes) {
  const { buffer, engine } = gunzipSync(bytes, { info: true });
  if (engine.bytesWritten !== bytes.length) throw new Error(`${name}: data after the gzip stream`);
  return buffer;
}

// Every entry in pack order, with all the fields asset_pack.cpp reads. The firmware serves the first entry
// with a matching path, so a repeated path could hide one from a by-name comparison: refused.
export function unpack(pack) {
  if (pack.toString('latin1', 0, 4) !== 'KYA1') throw new Error('assets.pack: bad magic');
  let o = 4;
  const take = (n) => {
    if (o + n > pack.length) throw new Error('assets.pack: truncated');
    return pack.subarray(o, (o += n));
  };
  const entries = [];
  const seen = new Set();
  while (o < pack.length) {
    const path = take(take(2).readUInt16LE()).toString('latin1');
    const type = take(take(2).readUInt16LE()).toString('latin1');
    const flags = take(1)[0];
    const body = take(take(4).readUInt32LE());
    if (seen.has(path)) throw new Error(`assets.pack: ${path} appears twice`);
    if (flags > 1) throw new Error(`assets.pack: ${path} has unknown flags ${flags}`);
    seen.add(path);
    entries.push({ name: path, meta: JSON.stringify([type, flags]), body: flags ? gunzip(path, body) : body });
  }
  return entries;
}

export function contents(names, read) {
  return [...names].sort().flatMap((name) => {
    const bytes = read(name);
    if (name === 'assets.pack') return unpack(bytes);
    return [{ name, meta: '', body: name.endsWith('.gz') ? gunzip(name, bytes) : bytes }];
  });
}

// Names of the entries that differ, in content, metadata or order.
export function differences(a, b) {
  const out = [];
  for (let i = 0; i < Math.max(a.length, b.length); ++i) {
    const [x, y] = [a[i], b[i]];
    if (!x || !y || x.name !== y.name || x.meta !== y.meta || !x.body.equals(y.body)) out.push(`${x?.name ?? '(none)'} | ${y?.name ?? '(none)'}`);
  }
  return out;
}

if (process.argv[1] === fileURLToPath(import.meta.url)) {
  const root = fileURLToPath(new URL('../../', import.meta.url));
  const git = (...args) => execFileSync('git', args, { cwd: root, maxBuffer: 64 * 1024 * 1024 });
  const committed = contents(git('ls-tree', '--name-only', `HEAD:${DIR}`).toString().trim().split('\n'), (f) => git('show', `HEAD:${DIR}/${f}`));
  const built = contents(readdirSync(`${root}${DIR}`), (f) => readFileSync(`${root}${DIR}/${f}`));
  const stale = differences(committed, built);
  if (stale.length) {
    console.error(`${DIR} is out of date: commit the rebuilt assets\n  committed | built`);
    for (const line of stale) console.error(`  ${line}`);
    process.exit(1);
  }
  console.log(`${DIR}: ${built.length} files match the source`);
}
