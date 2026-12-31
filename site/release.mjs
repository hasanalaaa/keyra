// First-install contract from firmware/partitions.csv and tools/release.sh.
// Never let release metadata change the destination of a flash write.
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';

const layout = [
  { file: 'bootloader.bin', offset: 0, max: 0x8000 },
  { file: 'partition-table.bin', offset: 0x8000, max: 0x1000 },
  { file: 'ota_data_initial.bin', offset: 0xf000, max: 0x2000 },
  { file: 'keyra-firmware.bin', offset: 0x20000, max: 0x300000 },
];

export function readRelease(dir) {
  const offsets = readFileSync(join(dir, 'flash-offsets.txt'), 'utf8')
    .split(/\r?\n/).map((line) => line.trim()).filter((line) => /^0x/i.test(line));
  if (offsets.length !== layout.length || !layout.every(({ file, offset }, i) => {
    const match = /^(0x[0-9a-f]+)\s+(\S+)$/i.exec(offsets[i]);
    return match && Number(match[1]) === offset && match[2] === file;
  })) throw new Error('flash-offsets.txt does not match the Keyra partition layout');

  const manifest = readFileSync(join(dir, 'SHA256SUMS'), 'utf8');
  const hashes = new Map();
  for (const line of manifest.trim().split(/\r?\n/)) {
    const match = /^([a-f0-9]{64})\s+(?:\.\/)?([a-z0-9_-]+\.bin)$/.exec(line);
    if (!match || hashes.has(match[2])) throw new Error('Invalid or duplicate SHA256SUMS entry');
    hashes.set(match[2], match[1]);
  }
  function read(file) {
    const part = layout.find((p) => p.file === file) ??
      (/^keyra-firmware-[a-z0-9-]+\.bin$/.test(file) && layout.at(-1));
    if (!part || !hashes.has(file)) throw new Error(`SHA256SUMS has no approved entry for ${file}`);
    const data = readFileSync(join(dir, file));
    if (!data.length || data.length > part.max) throw new Error(`Invalid image size for ${file}`);
    if (createHash('sha256').update(data).digest('hex') !== hashes.get(file)) {
      throw new Error(`${file} does not match SHA256SUMS`);
    }
    return data;
  }
  return { parts: layout, manifest, hashes, read };
}

const digest = (data) => createHash('sha256').update(data).digest('hex');
const bootstrap = {
  // Published before the provenance format. Pin the entire original release inventory.
  'SHA256SUMS': '28ddbb19ac14d6257385ff9f6584fa50987c15bf85271ec032fd57266bffe376',
  'boards.json': 'de4218644d3b5df15dfacb0391b31aa1c497215b7cf11443a328aefaf80fbd4a',
  'flash-offsets.txt': '2e25d0673a35a3c51fa9cec1cf23a4955056baa75d5d768c05144cf3cbb88dfc',
};

// Provenance is a reproducibility record. It does not replace OTA signature verification.
export function inventory(dir, tag, boards, commit) {
  if (!/^[0-9a-f]{40}$/.test(commit)) throw new Error('Missing source commit');
  const { hashes, read, parts } = readRelease(dir);
  const expected = new Map(parts.slice(0, 3).map(({ file }) => [file, null]));
  for (const b of boards) {
    const file = b.default ? 'keyra-firmware.bin' : 'keyra-firmware-' + b.id + '.bin';
    if (expected.has(file)) throw new Error('Duplicate board file');
    expected.set(file, b.id);
  }
  if (expected.size !== hashes.size) throw new Error('Incomplete release inventory');
  const files = {};
  for (const [file, board] of expected) {
    const data = read(file);
    const item = files[file] = { sha256: digest(data), bytes: data.length, board };
    if (!board) continue;
    // ESP-IDF esp_app_desc_t follows the 24-byte image and 8-byte first segment headers.
    const field = (offset) => data.toString('ascii', offset, offset + 32).split('\0')[0];
    if (data.length < 288 || data[0] !== 0xe9 || data.readUInt16LE(12) !== 9 ||
        data.readUInt32LE(32) !== 0xabcd5432 || field(80) !== 'keyra' || 'v' + field(48) !== tag) {
      throw new Error('Wrong application, target or version for ' + file);
    }
    item.idf = field(144);
    if (tag !== 'v0.4.7' && item.idf !== 'v6.0.2') throw new Error('Unexpected SDK for ' + file);
  }
  for (const file of Object.keys(bootstrap)) {
    const data = readFileSync(join(dir, file));
    files[file] = { sha256: digest(data), bytes: data.length };
  }
  return { format: 1, tag, commit, files };
}

export function validatedRelease(dir, tag, boards) {
  const published = JSON.parse(readFileSync(join(dir, 'boards.json'), 'utf8'));
  if (!Array.isArray(published) || published.length !== boards.length || boards.some((b) =>
    !published.some((p) => ['id', 'default', 'button', 'led', 'flash_mb', 'psram', 'usb']
      .every((key) => p[key] === b[key])))) throw new Error('Release board configuration mismatch');
  if (tag === 'v0.4.7') {
    const { files } = inventory(dir, tag, boards, '49ed5871c11208d4194336e596477e43c70c3538');
    for (const [file, hash] of Object.entries(bootstrap)) {
      if (files[file].sha256 !== hash) throw new Error('Unexpected original release metadata');
    }
  } else {
    const saved = JSON.parse(readFileSync(join(dir, 'provenance.json'), 'utf8'));
    if (JSON.stringify(saved) !== JSON.stringify(inventory(dir, tag, boards, saved.commit))) {
      throw new Error('Release provenance mismatch');
    }
  }
  return readRelease(dir);
}
