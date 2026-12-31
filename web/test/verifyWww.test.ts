// @vitest-environment node
import { gzipSync } from 'node:zlib';
import { describe, expect, it } from 'vitest';
// @ts-expect-error a plain script without types
import { contents, differences, unpack } from '../scripts/verify-www.mjs';

const u16 = (n: number) => Buffer.from([n & 255, n >> 8]);
const u32 = (n: number) => Buffer.from([n & 255, (n >> 8) & 255, (n >> 16) & 255, n >>> 24]);
function entry(path: string, body: Buffer, flags = 1, type = 'text/javascript\0') {
  return Buffer.concat([u16(path.length), Buffer.from(path), u16(type.length), Buffer.from(type), Buffer.from([flags]), u32(body.length), body]);
}
const pack = (...entries: Buffer[]) => Buffer.concat([Buffer.from('KYA1'), ...entries]);
const good = pack(entry('/assets/a.js', gzipSync('good', { level: 9 })));
const diff = (committed: Buffer) => differences(contents(['assets.pack'], () => committed), contents(['assets.pack'], () => good));

describe('embedded asset check', () => {
  it('accepts the same content compressed differently', () => {
    const other = gzipSync('good', { level: 1 });
    other[9] ^= 1; // the gzip header's OS byte
    expect(diff(pack(entry('/assets/a.js', other)))).toEqual([]);
  });

  it('refuses a second entry for a path: the firmware would serve the first', () => {
    const evil = entry('/assets/a.js', gzipSync('evil'));
    expect(() => unpack(pack(evil, good.subarray(4)))).toThrow(/appears twice/);
    expect(() => unpack(pack(good.subarray(4), evil))).toThrow(/appears twice/);
  });

  it('reports changed content, type, encoding, extra files and order', () => {
    const body = gzipSync('good');
    expect(diff(pack(entry('/assets/a.js', gzipSync('evil'))))).toHaveLength(1);
    expect(diff(pack(entry('/assets/a.js', body, 1, 'text/html\0')))).toHaveLength(1);
    expect(diff(pack(entry('/assets/a.js', Buffer.from('good'), 0)))).toHaveLength(1);
    expect(diff(pack(entry('/assets/a.js', body), entry('/assets/b.js', body)))).toHaveLength(1);
    const [a, b] = [entry('/assets/a.js', body), entry('/assets/b.js', body)];
    expect(differences(unpack(pack(a, b)), unpack(pack(b, a)))).toHaveLength(2);
  });

  it('refuses malformed packs', () => {
    expect(() => unpack(good.subarray(0, good.length - 1))).toThrow(/truncated/);
    expect(() => unpack(Buffer.from('NOPE'))).toThrow(/magic/);
    expect(() => unpack(pack(entry('/assets/a.js', gzipSync('good'), 3)))).toThrow(/flags/);
    // zlib itself refuses other bytes there, but skips zero padding.
    const trailing = (tail: Buffer) => () => unpack(pack(entry('/assets/a.js', Buffer.concat([gzipSync('good'), tail]))));
    expect(trailing(Buffer.from('tail'))).toThrow();
    expect(trailing(Buffer.alloc(8))).toThrow(/single plain gzip/);
    // Several members: Node reads them all, a browser may stop after "go".
    expect(() => unpack(pack(entry('/assets/a.js', Buffer.concat([gzipSync('go'), gzipSync('od')]))))).toThrow(/single plain gzip/);
    expect(trailing(gzipSync(''))).toThrow(/single plain gzip/);
  });
});
