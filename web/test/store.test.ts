import { afterEach, describe, expect, it, vi } from 'vitest';
import { minuteCount, setLang } from '../src/lib/i18n';
import { getState, loadBle, loadEntries, lockNow, pollNow, setState, trackRequest } from '../src/lib/store';

const answer = (body: unknown, status = 200) => async () => new Response(JSON.stringify(body), { status });

describe('locking', () => {
  afterEach(() => {
    vi.unstubAllGlobals();
    setState({ authed: false, lockReason: null, entries: null, ble: null });
  });

  it('drops a list that arrives after the vault locked', async () => {
    setState({ authed: true });
    vi.stubGlobal('fetch', answer({ entries: [{ id: 1, title: 'Bank' }] }));
    const loading = [loadEntries(), loadBle()];
    setState({ authed: false, entries: null, ble: null }); // what a lock does
    await Promise.all(loading);
    expect(getState().entries).toBeNull();
    expect(getState().ble).toBeNull();
  });

  it('never claims Keyra is locked when it did not answer', async () => {
    vi.stubGlobal('document', { hidden: true });
    vi.stubGlobal('fetch', async () => {
      throw new TypeError('Failed to fetch');
    });
    setState({ authed: true, entries: [] });
    await lockNow();
    expect(getState()).toMatchObject({ authed: false, entries: null, lockReason: 'unreached' });

    vi.stubGlobal('fetch', answer({ error: 'locked', message: 'Vault is locked' }, 401)); // it had locked already
    setState({ authed: true });
    await lockNow();
    expect(getState().lockReason).not.toBe('unreached');
  });
});

describe('polling', () => {
  afterEach(() => vi.unstubAllGlobals());
  it('goes back to an older waiting request once the newer one is done', async () => {
    const asked: (string | null)[] = [];
    vi.stubGlobal('document', { hidden: true });
    vi.stubGlobal('fetch', async (url: string) => {
      asked.push(new URL(url, 'http://keyra').searchParams.get('requestId'));
      return answer({ unlocked: false, session: false, initialized: true, host: {}, device: {} })();
    });
    const settle = () => new Promise((r) => setTimeout(r, 20));
    const releaseOld = trackRequest('old');
    const releaseNew = trackRequest('new');
    await settle();
    expect(asked.at(-1)).toBe('new');
    releaseNew();
    await pollNow();
    expect(asked.at(-1)).toBe('old'); // the account behind the editor learns that it was replaced
    releaseOld();
    await pollNow();
    expect(asked.at(-1)).toBeNull();
  });
});

describe('minuteCount', () => {
  afterEach(() => setLang('en'));
  it('uses the right plural', () => {
    setLang('en');
    expect([1, 5].map(minuteCount)).toEqual(['1 minute', '5 minutes']);
    setLang('ar');
    expect([1, 2, 5, 10, 15].map(minuteCount)).toEqual(['دقيقة واحدة', 'دقيقتين', '5 دقائق', '10 دقائق', '15 دقيقة']);
  });
});
