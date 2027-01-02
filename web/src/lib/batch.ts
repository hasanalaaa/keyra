// Splits an import into request bodies the device accepts (SPEC §5: 64 KiB per
// body). Counting entries alone let long notes push a batch past the limit,
// and the device then closes the connection mid-upload.
const enc = new TextEncoder();

export const MAX_BATCH = 50;
export const MAX_BATCH_BYTES = 48 * 1024; // headroom under the device's 64 KiB

/**
 * Items with the same `keyOf` go in one batch whenever one can hold them: the device tells accounts
 * that look alike apart only within a request (SPEC §5).
 */
export function batches<T>(items: readonly T[], maxCount = MAX_BATCH, maxBytes = MAX_BATCH_BYTES, keyOf?: (item: T) => string): T[][] {
  const groups = new Map<string | number, { item: T; size: number }[]>();
  items.forEach((item, i) => {
    const key = keyOf ? keyOf(item) : i;
    const sized = { item, size: enc.encode(JSON.stringify(item)).length + 1 }; // + the comma
    const group = groups.get(key);
    if (group) group.push(sized);
    else groups.set(key, [sized]);
  });
  const out: T[][] = [];
  let cur: T[] = [];
  let bytes = 0;
  const makeRoom = (count: number, size: number) => {
    if (cur.length === 0 || (cur.length + count <= maxCount && bytes + size <= maxBytes)) return;
    out.push(cur);
    cur = [];
    bytes = 0;
  };
  for (const group of groups.values()) {
    makeRoom(group.length, group.reduce((sum, g) => sum + g.size, 0));
    for (const { item, size } of group) {
      makeRoom(1, size);
      cur.push(item);
      bytes += size;
    }
  }
  if (cur.length > 0) out.push(cur);
  return out;
}
