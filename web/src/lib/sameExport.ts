// Compare only the encrypted export. Never parse it, decrypt it, or send it to the device.
export async function sameExport(source: Blob, saved: Blob): Promise<boolean> {
  if (!source.size || saved.size !== source.size) return false;
  const chunk = 64 * 1024;
  for (let i = 0; i < source.size; i += chunk) {
    const a = new Uint8Array(await source.slice(i, i + chunk).arrayBuffer());
    const b = new Uint8Array(await saved.slice(i, i + chunk).arrayBuffer());
    if (a.length !== b.length || a.some((byte, j) => byte !== b[j])) return false;
  }
  return true;
}
