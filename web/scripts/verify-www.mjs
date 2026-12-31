// Checks that the committed firmware/components/keyra_api/www is what this source builds. Run it after
// `npm run build`, which overwrites that folder. It compares contents, not bytes: zlib picks different
// (equally valid) gzip output on x86 and ARM, so a byte diff fails on CI for a correct commit made on a Mac.
import { execFileSync } from 'node:child_process';
import { readFileSync, readdirSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { gunzipSync } from 'node:zlib';

const DIR = 'firmware/components/keyra_api/www';
const root = fileURLToPath(new URL('../../', import.meta.url));
const git = (...args) => execFileSync('git', args, { cwd: root, maxBuffer: 64 * 1024 * 1024 });

// path → decoded body, from the layout postbuild.mjs writes.
function unpack(pack) {
  if (pack.toString('latin1', 0, 4) !== 'KYA1') throw new Error('assets.pack: bad magic');
  const out = new Map();
  for (let o = 4; o < pack.length; ) {
    const text = () => {
      const n = pack.readUInt16LE(o);
      o += 2 + n;
      return pack.toString('utf8', o - n, o);
    };
    const path = text();
    const type = text();
    const gzip = pack[o] === 1;
    const size = pack.readUInt32LE(o + 1);
    o += 5 + size;
    const body = pack.subarray(o - size, o);
    out.set(`${path} (${type.replace('\0', '')})`, gzip ? gunzipSync(body) : body);
  }
  return out;
}

function contents(names, read) {
  const all = new Map();
  for (const name of names) {
    const bytes = read(name);
    if (name === 'assets.pack') for (const [path, body] of unpack(bytes)) all.set(path, body);
    else all.set(name, name.endsWith('.gz') ? gunzipSync(bytes) : bytes);
  }
  return all;
}

const committed = contents(git('ls-tree', '--name-only', `HEAD:${DIR}`).toString().trim().split('\n'), (f) => git('show', `HEAD:${DIR}/${f}`));
const built = contents(readdirSync(`${root}${DIR}`), (f) => readFileSync(`${root}${DIR}/${f}`));

const stale = [...new Set([...committed.keys(), ...built.keys()])].filter(
  (k) => !committed.has(k) || !built.has(k) || !committed.get(k).equals(built.get(k)),
);
if (stale.length) {
  console.error(`${DIR} is out of date: commit the rebuilt assets`);
  for (const k of stale) console.error(`  ${!built.has(k) ? 'only committed' : !committed.has(k) ? 'only built' : 'differs'}: ${k}`);
  process.exit(1);
}
console.log(`${DIR}: ${built.size} files match the source`);
