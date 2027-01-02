import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import test from 'node:test';
import { runInNewContext } from 'node:vm';
import { inventory, validatedRelease, readRelease } from './release.mjs';

const offsets = `0x0 bootloader.bin
0x8000 partition-table.bin
0xf000 ota_data_initial.bin
0x20000 keyra-firmware.bin`;
const image = 'keyra-firmware-yd-esp32-s3.bin';
const sum = (bytes) => createHash('sha256').update(bytes).digest('hex') + '  ./' + image + '\n';
function fixture(t) {
  const dir = mkdtempSync(join(tmpdir(), 'keyra-release-'));
  t.after(() => rmSync(dir, { recursive: true, force: true }));
  const write = (file, value) => writeFileSync(join(dir, file), value);
  write('flash-offsets.txt', offsets);
  return { dir, write, open: () => readRelease(dir) };
}

test('a valid YD file can be copied only with its recorded checksum', (t) => {
  const { write, open } = fixture(t);
  write(image, 'demo');
  assert.throws(open, /SHA256SUMS/);
  write('SHA256SUMS', sum('demo'));
  assert.equal(open().read(image).toString(), 'demo');
  assert.throws(() => open().read('bootloader.bin'), /no approved entry/);
  write(image, 'different');
  assert.throws(() => open().read(image), /does not match/);
});

test('malformed or ambiguous checksums stop the installer build', (t) => {
  const { write, open } = fixture(t);
  for (const text of ['', 'bad checksum', sum('a') + sum('b')]) {
    write('SHA256SUMS', text);
    assert.throws(open, /Invalid or duplicate/);
  }
});

test('all four files must match the fixed first-install locations', (t) => {
  const { write, open } = fixture(t);
  write('SHA256SUMS', sum('demo'));
  for (const text of [offsets.slice(offsets.indexOf('\n')), offsets.replace('0xf000', '0x9000'),
    offsets.replace('bootloader.bin', 'other.bin'), offsets + '\n0x0 bootloader.bin']) {
    write('flash-offsets.txt', text);
    assert.throws(open, /partition layout/);
  }
});

test('a matching digest cannot make an empty or oversized app fit', (t) => {
  const { write, open } = fixture(t);
  for (const bytes of [Buffer.alloc(0), Buffer.alloc(0x300001)]) {
    write(image, bytes);
    write('SHA256SUMS', sum(bytes));
    assert.throws(() => open().read(image), /Invalid image size/);
  }
});

function bundle(t) {
  const { dir, write } = fixture(t);
  const boards = [{ id: 'devkitc1', default: true }, { id: 'yd-esp32-s3', default: false }];
  const app = Buffer.alloc(4096);
  app[0] = 0xe9;
  app.writeUInt16LE(9, 12);
  app.writeUInt32LE(0xabcd5432, 32);
  app.write('0.4.8', 48);
  app.write('keyra', 80);
  app.write('v6.0.2', 144);
  const contents = { 'bootloader.bin': 'a', 'partition-table.bin': 'b', 'ota_data_initial.bin': 'c',
    'keyra-firmware.bin': app, [image]: Buffer.from(app) };
  const refresh = () => write('SHA256SUMS', Object.entries(contents).map(([file, data]) => {
    write(file, data);
    return createHash('sha256').update(data).digest('hex') + '  ./' + file;
  }).join('\n'));
  write('boards.json', JSON.stringify(boards));
  refresh();
  const record = inventory(dir, 'v0.4.8', boards, 'a'.repeat(40));
  write('provenance.json', JSON.stringify(record));
  return { check: () => validatedRelease(dir, 'v0.4.8', boards), contents, refresh, write, boards };
}

test('inventory binds each board, version and file to a complete set', (t) => {
  const { check, contents, refresh } = bundle(t);
  assert.equal(check().hashes.size, 5);
  delete contents[image];
  refresh();
  assert.throws(check, /Incomplete/);
});

test('mixed image families are refused even with freshly computed sums', (t) => {
  const { check, contents, refresh } = bundle(t);
  contents[image].write('keyra_tls', 80);
  refresh();
  assert.throws(check, /Wrong application/);
});

test('board mismatches and provenance drift stop publishing', (t) => {
  const { check, contents, refresh, write, boards } = bundle(t);
  write('boards.json', JSON.stringify(boards.slice(0, 1)));
  assert.throws(check, /board configuration/);
  write('boards.json', JSON.stringify(boards));
  contents[image][350] = 1;
  refresh();
  assert.throws(check, /provenance/);
});

test('the command line names the file of other boards, in both languages', () => {
  for (const page of ['index.html', 'ar/index.html']) {
    const cli = /<details class="cli">[\s\S]*?<\/details>/.exec(readFileSync(new URL(page, import.meta.url), 'utf8'))[0];
    assert.match(cli, /keyra-firmware-&lt;id&gt;\.bin/, page);
  }
});

test('the looping demo speaks only after the visitor presses', (t) => {
  t.mock.timers.enable({ apis: ['setTimeout'] });
  const spoken = [];
  const status = { dataset: { wait: 'Waiting', done: 'Typed' }, set textContent(text) { if (text) spoken.push(text); } };
  let click;
  let show;
  const button = { addEventListener: (_, run) => { click = run; } };
  const demo = { dataset: {}, querySelector: (s) => (s === '[data-press-btn]' ? button : status) };
  runInNewContext(readFileSync(new URL('assets/site.js', import.meta.url), 'utf8'), {
    setTimeout, clearTimeout,
    document: { querySelector: (s) => (s === '[data-press]' ? demo : null) },
    matchMedia: () => ({ matches: false }),
    IntersectionObserver: class { constructor(run) { show = run; } observe() {} },
  });
  show([{ isIntersecting: true }]);
  t.mock.timers.tick(6000);
  assert.equal(demo.dataset.mode, 'done'); // the loop ran by itself, silently
  t.mock.timers.tick(3200);
  assert.deepEqual(spoken, []);
  click();
  assert.deepEqual(spoken, ['Typed']);
});
