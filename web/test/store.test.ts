import { afterEach, describe, expect, it, vi } from 'vitest';
import { minuteCount, setLang } from '../src/lib/i18n';
import { getState, loadBle, loadEntries, lockNow, pollNow, setState, trackRequest } from '../src/lib/store';

// For the whole file, not per test: a lock polls once more without waiting for it, so a poll can outlive its test.
Object.assign(globalThis, { document: { hidden: true } });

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
    vi.stubGlobal('fetch', async (url: string) => {
      asked.push(new URL(url, 'http://keyra').searchParams.get('requestId'));
      return answer({ unlocked: false, session: false, initialized: true, host: {}, device: {} })();
    });
    // A poll that is still running asks again when it ends, so wait for the question, not for a time.
    const lastAsked = (id: string | null) => vi.waitFor(() => expect(asked.at(-1)).toBe(id));
    const releaseOld = trackRequest('old');
    const releaseNew = trackRequest('new');
    await lastAsked('new');
    releaseNew();
    void pollNow();
    await lastAsked('old'); // the account behind the editor learns that it was replaced
    releaseOld();
    void pollNow();
    await lastAsked(null);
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
