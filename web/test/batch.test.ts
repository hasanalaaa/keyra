import { describe, expect, it } from 'vitest';
import { batches } from '../src/lib/batch';

describe('import batches', () => {
  it('splits by count', () => {
    const b = batches(Array.from({ length: 120 }, (_, i) => ({ i })), 50, 1e9);
    expect(b.map((x) => x.length)).toEqual([50, 50, 20]);
  });
  it('splits by bytes so long notes stay under the device limit', () => {
    const big = { notes: 'ن'.repeat(1000) }; // 2000 UTF-8 bytes
    const b = batches(Array.from({ length: 50 }, () => big), 50, 48 * 1024);
    expect(b.length).toBeGreaterThan(1);
    for (const x of b) expect(new TextEncoder().encode(JSON.stringify({ entries: x })).length).toBeLessThan(64 * 1024);
  });
  it('keeps look-alike accounts in one request, so the device can count them', () => {
    const rows = Array.from({ length: 60 }, (_, i) => ({ key: i === 10 || i === 55 ? 'same' : `k${i}`, i }));
    const b = batches(rows, 50, 1e9, (r) => r.key);
    expect(b.map((x) => x.length)).toEqual([50, 10]);
    expect(b[0].filter((r) => r.key === 'same').map((r) => r.i)).toEqual([10, 55]);
    // A pair that does not fit what is left of a request goes to the next one whole.
    const late = batches(rows.map((r) => ({ ...r, key: r.i === 49 || r.i === 55 ? 'same' : `k${r.i}` })), 50, 1e9, (r) => r.key);
    expect(late.map((x) => x.filter((r) => r.key === 'same').length)).toEqual([0, 2]);
    expect(late.flat().map((r) => r.i).sort((a, z) => a - z)).toEqual(rows.map((r) => r.i));
    // More than one request can hold is split, never dropped.
    expect(batches(rows, 50, 1e9, () => 'same').map((x) => x.length)).toEqual([50, 10]);
  });
  it('keeps order and loses nothing', () => {
    const items = Array.from({ length: 7 }, (_, i) => i);
    expect(batches(items, 3, 1e9).flat()).toEqual(items);
    expect(batches([], 3, 1e9)).toEqual([]);
  });
});
