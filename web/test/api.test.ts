import { afterEach, describe, expect, it, vi } from 'vitest';
import { api } from '../src/lib/api';

// The firmware matches bond addresses with their colons (it also decodes %3A,
// but older builds did not): the client must send them as they are.
describe('api paths', () => {
  afterEach(() => vi.unstubAllGlobals());
  it('sends Bluetooth bond addresses unencoded', async () => {
    const urls: string[] = [];
    vi.stubGlobal('fetch', async (url: string) => {
      urls.push(url);
      return new Response(null, { status: 204 });
    });
    await api.bleSetOs('A4:C1:38:0B:7F:3A', 'mac');
    await api.bleForget('A4:C1:38:0B:7F:3A');
    expect(urls).toEqual(['/api/ble/bonds/A4:C1:38:0B:7F:3A', '/api/ble/bonds/A4:C1:38:0B:7F:3A']);
  });
});

describe('request time limit', () => {
  afterEach(() => {
    vi.unstubAllGlobals();
    vi.useRealTimers();
  });
  it('covers the body: an answer that stalls half way ends as a network error', async () => {
    vi.useFakeTimers();
    vi.stubGlobal('fetch', async (_url: string, init: RequestInit) => {
      const body = new ReadableStream({
        start: (c) => init.signal!.addEventListener('abort', () => c.error(new DOMException('aborted', 'AbortError'))),
      });
      return new Response(body, { status: 200 });
    });
    const outcome = api.state(null).then(
      () => 'answered',
      (e) => e.code,
    );
    await vi.advanceTimersByTimeAsync(16000);
    expect(await Promise.race([outcome, Promise.resolve('still waiting')])).toBe('network');
  });
  it('is for silence: a download that keeps coming may take longer', async () => {
    vi.useFakeTimers();
    const json = '{"initialized":true}';
    vi.stubGlobal('fetch', async (_url: string, init: RequestInit) => {
      let sent = 0;
      const body = new ReadableStream({
        start: (c) => init.signal!.addEventListener('abort', () => c.error(new DOMException('aborted', 'AbortError'))),
        pull: async (c) => {
          await new Promise((done) => setTimeout(done, 10000)); // 200 s in all, 10 s between pieces
          if (init.signal!.aborted) return;
          if (sent === json.length) c.close();
          else c.enqueue(new TextEncoder().encode(json[sent++]));
        },
      });
      return new Response(body, { status: 200, headers: { 'Content-Type': 'application/json' } });
    });
    const outcome = api.state(null);
    await vi.advanceTimersByTimeAsync(220000);
    expect(await outcome).toEqual({ initialized: true });
  });
});
