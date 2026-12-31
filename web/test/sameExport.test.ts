// @vitest-environment node
import { expect, it } from 'vitest';
import { sameExport } from '../src/lib/sameExport';

it('compares the whole export, including the last short block', async () => {
  const prefix = new Uint8Array(65536);
  const source = new Blob([prefix, 'x']);
  expect(await sameExport(source, new Blob([prefix, 'x']))).toBe(true);
  expect(await sameExport(source, new Blob([prefix, 'y']))).toBe(false);
  expect(await sameExport(source, new Blob([prefix]))).toBe(false);
  expect(await sameExport(new Blob(), new Blob())).toBe(false);
});
