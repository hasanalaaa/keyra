// End-to-end run against the mock (built app, device CSP): the full first-run and daily flows,
// plus README screenshots in web/screenshots/. Run `npm run build` first, then `npm run e2e`.
//
// Screenshot names: <screen>[-desktop][-en][-dark].png — the bare name is phone (390×844), Arabic, light.
import { chromium } from 'playwright';
import { execFileSync, spawn } from 'node:child_process';
import { createCipheriv, pbkdf2Sync, randomBytes } from 'node:crypto';
import { existsSync, mkdirSync, readFileSync, readdirSync } from 'node:fs';
import { createServer as createNetServer } from 'node:net';
import { fileURLToPath } from 'node:url';
import { migrationUri, qrPng } from './fixtures.mjs';

const WEB = fileURLToPath(new URL('..', import.meta.url));
const SHOTS = fileURLToPath(new URL('../screenshots/', import.meta.url));
const PASS = 'keyra demo vault';
const NEW_PASS = 'my quiet blue key 2026';

if (!existsSync(`${WEB}dist/index.html`)) {
  console.error('dist/ is missing: run `npm run build` first');
  process.exit(1);
}
mkdirSync(SHOTS, { recursive: true });

// ---------- mock processes ----------

const mocks = [];

/** A port nobody is listening on, so parallel e2e runs on one machine never collide. */
function freePort() {
  return new Promise((resolve, reject) => {
    const srv = createNetServer();
    srv.on('error', reject);
    srv.listen(0, () => {
      const { port } = srv.address();
      srv.close(() => resolve(port));
    });
  });
}

async function startMock(env = {}) {
  const port = await freePort();
  const p = spawn(process.execPath, ['mock/server.mjs'], { cwd: WEB, env: { ...process.env, PORT: String(port), ...env }, stdio: ['ignore', 'pipe', 'inherit'] });
  mocks.push(p);
  await new Promise((resolve, reject) => {
    p.stdout.on('data', (d) => String(d).includes('Keyra mock on') && resolve());
    p.on('exit', (code) => reject(new Error(`mock exited (${code})`)));
  });
  return `http://localhost:${port}`;
}

async function button(base, press = 'short') {
  const r = await fetch(`${base}/__mock/button`, { method: 'POST', body: JSON.stringify({ press }) });
  return (await r.json()).result;
}

// ---------- browser helpers ----------

const PHONE = { viewport: { width: 390, height: 844 }, deviceScaleFactor: 2, isMobile: true, hasTouch: true };
const DESKTOP = { viewport: { width: 1280, height: 800 }, deviceScaleFactor: 1 };

let browser;
const errors = [];

async function open(base, { desktop = false, lang = 'ar', dark = false, a2hs = false } = {}) {
  const ctx = await browser.newContext({ ...(desktop ? DESKTOP : PHONE), colorScheme: dark ? 'dark' : 'light', locale: lang === 'ar' ? 'ar-IQ' : 'en-US', acceptDownloads: true });
  await ctx.addInitScript(
    ([l, t, hint]) => {
      localStorage.setItem('keyra.lang', l);
      localStorage.setItem('keyra.theme', t);
      if (!hint) localStorage.setItem('keyra.a2hs', 'never');
    },
    [lang, dark ? 'dark' : 'light', a2hs],
  );
  const page = await ctx.newPage();
  page.on('console', (m) => (m.type() === 'error' || m.type() === 'warning') && errors.push(`[console ${m.type()}] ${m.text()}`));
  page.on('pageerror', (e) => errors.push(`[pageerror] ${e.message}`));
  await page.goto(base + '/');
  await page.evaluate(() => document.fonts.ready);
  const tag = `${desktop ? '-desktop' : ''}${lang === 'en' ? '-en' : ''}${dark ? '-dark' : ''}`;
  return { ctx, page, tag };
}

async function shot(page, name, settle = 450) {
  await page.waitForTimeout(settle); // let springs/sheets finish; the ring drain keeps running on purpose
  await page.screenshot({ path: `${SHOTS}${name}.png` });
  console.log(`  ✓ ${name}.png`);
}

async function unlockUi(page, pass = PASS) {
  await page.locator('input[type=password]').fill(pass);
  await page.locator('button[type=submit]').click();
  await page.locator('.list-pane').waitFor();
  await page.locator('.acc-row, .empty').first().waitFor();
}

const row = (page, title) => page.locator('.acc-row', { hasText: title }).first();

/** GET with the browser's session cookie. */
async function authed(ctx, url) {
  return fetch(url, { headers: { cookie: (await ctx.cookies()).map((c) => `${c.name}=${c.value}`).join('; ') } });
}

async function presence(ctx, base) {
  return (await (await authed(ctx, `${base}/api/state`)).json()).presence;
}

async function waitFor(cond, msg, ms = 5000) {
  for (const end = Date.now() + ms; Date.now() < end; await new Promise((r) => setTimeout(r, 100))) if (await cond()) return;
  throw new Error(`timed out: ${msg}`);
}

function check(cond, msg) {
  if (!cond) throw new Error(`check failed: ${msg}`);
}

// ---------- flow 1: first run → daily use (phone, Arabic) ----------

async function firstRunFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`first run ${tag || '(phone, ar, light)'}`);
  await page.locator('.welcome').waitFor();
  await shot(page, `welcome${tag}`);
  await page.locator('.hero-foot .btn-primary').click();

  // Step 1: passphrase
  const pw = page.locator('input[type=password]');
  await pw.nth(0).fill(NEW_PASS);
  await pw.nth(1).fill(NEW_PASS);
  await shot(page, `setup-passphrase${tag}`, 300);
  await page.locator('.sticky-cta .btn-primary').click();

  // Step 2: Wi-Fi password (generated, revealed)
  const wifiInput = page.locator('.form input').first();
  await wifiInput.waitFor();
  const wifi = await wifiInput.inputValue();
  check(/^[A-Za-z0-9]{4}-[A-Za-z0-9]{4}-[A-Za-z0-9]{4}$/.test(wifi), `generated Wi-Fi password ${wifi}`);
  await shot(page, `setup-wifi${tag}`, 300);
  await page.locator('.sticky-cta .btn-primary').click();

  // Step 3: press the button
  await page.locator('.ready-ready').waitFor();
  await shot(page, `setup-button${tag}`, 1200);
  check((await button(base)) === 'approved setup', 'button approves setup');
  await page.locator('.ready-typed').waitFor({ timeout: 5000 });
  await shot(page, `setup-done${tag}`, 700);

  // The link never drops in the mock, so the app unlocks on its own after ~8 s.
  await page.locator('.list-pane').waitFor({ timeout: 15000 });
  await page.locator('.empty').waitFor();
  await shot(page, `vault-empty${tag}`);

  // Add an account
  await page.locator('.empty .btn-primary').click();
  const form = page.locator('.edit-form');
  await form.waitFor();
  const inputs = form.locator('input');
  await inputs.nth(0).fill('GitHub');
  await inputs.nth(1).fill('github.com');
  await inputs.nth(2).fill('hasanalaaa');
  await form.locator('input[type=password]').fill('Tigris-River-42!');
  await shot(page, `edit${tag}`);
  await page.locator('.save-btn').click();
  await row(page, 'GitHub').waitFor();
  await page.locator('.layer .sheet').waitFor({ state: 'detached' });

  // Account → Both → Ready → button → Typed ✓
  await row(page, 'GitHub').click();
  await page.locator('.act-both').waitFor();
  await page.locator('.act-both').click();
  await page.locator('.ready-ready').waitFor();
  check((await button(base)).startsWith('typing both'), 'button types');
  await page.locator('.ready-typed').waitFor({ timeout: 5000 });
  await page.locator('.actions').waitFor({ timeout: 5000 }); // collapses back after the dwell
  if (!opts.desktop) {
    await page.keyboard.press('Escape');
    await page.locator('.layer .sheet').waitFor({ state: 'detached' });
  }

  // Import a CSV (Chrome format)
  await goTo(page, '/import');
  await page.locator('.source-card').nth(1).click();
  await page.locator('input[type=file]').setInputFiles({
    name: 'Chrome Passwords.csv',
    mimeType: 'text/csv',
    buffer: Buffer.from(
      '﻿name,url,username,password,note\r\n' +
        'GitHub,github.com,hasanalaaa,Tigris-River-42!,\r\n' + // duplicate of the one added above
        'زين العراق,https://iq.zain.com,07801234567,Zain*Mobile88,\r\n' +
        'Netflix,https://netflix.com,family@hasan.iq,"Movie, Night",\r\n' +
        'Steam,https://store.steampowered.com,hasan_gamer,St3am!Valve,"two\nlines"\r\n',
    ),
  });
  await page.locator('.summary').waitFor();
  await page.locator('.import .btn-primary').click();
  await page.locator('.import .notice').waitFor();
  const imported = await page.locator('.import .t2').textContent();
  check(/3/.test(imported ?? ''), `imported 3 (got "${imported}")`);
  await page.locator('.import .btn-primary').click();
  await page.locator('.layer .sheet').waitFor({ state: 'detached' });
  check((await page.locator('.acc-row').count()) >= 4, 'list shows imported rows');

  // 2FA from a QR photo: a plain otpauth:// QR in the Edit form …
  await goTo(page, '/new');
  await page.locator('.edit-form').waitFor();
  await page.locator('.edit-form input[type=file]').setInputFiles({
    name: 'qr.png',
    mimeType: 'image/png',
    buffer: await qrPng('otpauth://totp/Acme%20Cloud:dev%40acme.io?secret=GEZDGNBVGY3TQOJQ&issuer=Acme%20Cloud&digits=8'),
  });
  await page.waitForFunction(() => document.querySelector('.mono-input')?.value.startsWith('otpauth://totp/Acme%20Cloud'));
  const formInputs = page.locator('.edit-form input');
  check((await formInputs.nth(0).inputValue()) === 'Acme Cloud', 'QR fills the empty name');
  check((await formInputs.nth(2).inputValue()) === 'dev@acme.io', 'QR fills the empty user name');
  check((await page.locator('.mono-input').inputValue()).includes('digits=8'), 'QR keeps 8 digits');
  await page.locator('.edit-form .file-btn').scrollIntoViewIfNeeded();
  await shot(page, `edit-qr${tag}`, 2800); // after the toast has gone
  await page.locator('.save-btn').click();
  await row(page, 'Acme Cloud').waitFor();
  await page.locator('.layer .sheet').waitFor({ state: 'detached' });

  // … and a Google Authenticator export QR (one existing account to attach to, one new, one HOTP that is skipped).
  await goTo(page, '/import');
  await page.locator('.source-wide').click();
  await page.locator('.import input[type=file]').setInputFiles({
    name: 'export.png',
    mimeType: 'image/png',
    buffer: await qrPng(
      migrationUri([
        { secret: Buffer.from('12345678901234567890'), name: 'GitHub:hasanalaaa', issuer: 'GitHub' },
        { secret: Buffer.from('linear-secret-key!'), name: 'Linear:dev@acme.io', issuer: 'Linear', algorithm: 2 },
        { secret: Buffer.from('counter-based-key'), name: 'Old:hotp', issuer: 'Old', type: 1 },
      ]),
    ),
  });
  await page.locator('.qr-list').waitFor();
  check((await page.locator('.qr-list li').count()) === 2, 'migration preview lists the 2 TOTP accounts');
  check(await page.locator('.seg').isVisible(), 'attach/new choice is offered when an account matches');
  await shot(page, `import-qr${tag}`);
  await page.locator('.import .btn-primary').click();
  await page.locator('.import .notice').waitFor();
  const qrDone = (await page.locator('.import .t2').allTextContents()).join(' | ');
  check(/1/.test(qrDone) && (qrDone.match(/\|/g) ?? []).length === 1, `QR import added 1 and attached 1 (got "${qrDone}")`);
  await page.locator('.import .btn-primary').click();
  await page.locator('.layer .sheet').waitFor({ state: 'detached' });
  await row(page, 'Linear').waitFor();
  await row(page, 'GitHub').click();
  await page.locator('.code-card .code').waitFor();
  await page.keyboard.press('Escape');
  await page.locator('.layer .sheet').waitFor({ state: 'detached' });

  // Backup download
  await goTo(page, '/backup');
  await page.locator('.backup input[type=password]').first().fill('backup passphrase 2026');
  // A backup is handed over only after a press on Keyra (SPEC §12.3).
  const [download] = await Promise.all([
    page.waitForEvent('download'),
    (async () => {
      await page.locator('.backup .btn-primary').first().click();
      await page.waitForTimeout(500);
      check((await button(base)) === 'approved backup', 'button approves the backup');
    })(),
  ]);
  check(/^keyra-backup-\d{8}\.json$/.test(download.suggestedFilename()), `backup filename ${download.suggestedFilename()}`);
  const file = JSON.parse(readFileSync(await download.path(), 'utf8'));
  check(file.format === 'keyra-backup' && file.v === 3, 'backup envelope');
  console.log(`  ✓ flow passed (backup ${download.suggestedFilename()})`);
  await ctx.close();
}

// ---------- flow 2: screenshots of the seeded vault ----------

async function vaultShots(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`vault ${tag || '(phone, ar, light)'}`);
  await page.locator('input[type=password]').waitFor();
  await shot(page, `unlock${tag}`);
  await unlockUi(page);
  await page.locator('.count').waitFor();
  await shot(page, `vault${tag}`);

  await row(page, 'GitHub').click();
  await page.locator('.code-card .code').filter({ hasText: /\d/ }).waitFor();
  await shot(page, `account${tag}`);

  await page.locator('.act-both').click();
  await page.locator('.ready-ready').waitFor();
  await shot(page, `ready${tag}`, 2200);
  await button(base);
  await page.locator('.ready-typed').waitFor({ timeout: 5000 });
  await shot(page, `typed${tag}`, 650);
  await page.locator('.actions').waitFor({ timeout: 5000 });

  if (!opts.desktop) {
    await page.keyboard.press('Escape');
    await page.locator('.layer .sheet').waitFor({ state: 'detached' });
  }
  await page.locator('.search input').fill('بنك');
  await shot(page, `search${tag}`, 300);
  await page.locator('.search input').fill('');

  // Search finds actions and settings too.
  await page.locator('.search input').fill(opts.lang === 'en' ? 'backup' : 'النسخ');
  await page.locator('.action-results .action-row').first().waitFor();
  check((await page.locator('.action-results .action-row').count()) >= 1, 'search offers actions');
  await shot(page, `search-actions${tag}`, 300);
  await page.locator('.action-results .action-row').first().click();
  await page.locator('.backup input[type=password]').waitFor();
  check(page.url().endsWith('#/backup'), `the Backup action opens #/backup (${page.url()})`);
  await page.keyboard.press('Escape');
  await page.locator('.layer .sheet').waitFor({ state: 'detached' });
  await page.locator('.search input').fill('');

  // "Typing to" chip → the target sheet.
  await page.locator('.target-chip').click();
  await page.locator('.target-row').first().waitFor();
  await shot(page, `target${tag}`, 450);
  await page.keyboard.press('Escape');
  await page.locator('.layer .sheet').waitFor({ state: 'detached' });

  // The tabs: the bar on phones, the rail on desktop, each a real route.
  for (const [tab, name] of [['typing', 'typing'], ['security', 'security'], ['device', 'settings']]) {
    await page.locator(`nav .tab[href="#/${tab}"]`).click();
    await page.locator(`.tab-page.${tab}[data-loaded]`).waitFor();
    check(page.url().endsWith(`#/${tab}`), `tab ${tab} is routed (${page.url()})`);
    check((await page.locator(`nav .tab[href="#/${tab}"]`).getAttribute('aria-current')) === 'page', `tab ${tab} is current`);
    if (tab === 'security') await page.locator('.stat-n', { hasText: /\d/ }).first().waitFor();
    await shot(page, `${name}${tag}`);
  }
  await page.locator('nav .tab[href="#/"]').click();
  await page.locator('.list-pane').waitFor();
  await goTo(page, '/import');
  await page.locator('.source-card').first().waitFor();
  await shot(page, `import${tag}`);
  await page.evaluate(() => (location.hash = '#/'));
  await page.locator('.layer .sheet').waitFor({ state: 'detached' });

  await page.locator('.top-bar .icon-btn').last().click(); // lock
  await page.locator('.locked-glyph').waitFor();
  await shot(page, `locked${tag}`);
  await ctx.close();
}

// ---------- flow 3: Bluetooth — pair a device, type into it, forget it ----------

async function bleFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`bluetooth ${tag || '(phone, ar, light)'}`);
  await page.locator('input[type=password]').waitFor();
  await unlockUi(page);
  await openTab(page, 'device');
  const section = page.locator('section.group:has(#bluetooth)');
  await section.locator('.bond-row').first().waitFor();
  await section.scrollIntoViewIfNeeded();
  await shot(page, `bluetooth${tag}`);

  // Pair: press the button, then the phone/computer picks Keyra from its list.
  await section.locator('.pair-row').click();
  await page.locator('.ready-ready').waitFor();
  check((await button(base)) === 'approved ble_pair', 'button opens the pairing window');
  await page.locator('.ready-ready .ready-title', { hasText: /[“«]Keyra[”»]/ }).waitFor({ timeout: 5000 });
  await shot(page, `ble-pair${tag}`, 900);
  const r = await fetch(`${base}/__mock/ble`, { method: 'POST', body: JSON.stringify({ pair: "Hasan's iPad" }) });
  check((await r.json()).paired === true, 'mock device pairs inside the window');
  await page.locator('.ready-typed').waitFor({ timeout: 5000 });
  await page.locator('.layer .sheet').waitFor({ state: 'detached', timeout: 6000 });
  await section.locator('.bond-row', { hasText: "Hasan's iPad" }).waitFor();

  // On demand: once the pairing link is let go, typing connects just for the action.
  const mock = (body) => fetch(`${base}/__mock/ble`, { method: 'POST', body: JSON.stringify(body) });
  await mock({ connected: false });
  await mock({ autoConnect: false }); // connect by hand below, so the "Connecting…" state can be seen
  await fetch(`${base}/__mock/usb`, { method: 'POST', body: JSON.stringify({ usb: false }) });
  // Unplugging the computer it was used from locks Keyra (SPEC §12.4) and says why.
  await page.locator('button', { hasText: /^(Unlock|فتح)$/ }).click({ timeout: 8000 });
  await page.evaluate(() => (location.hash = '#/'));
  await unlockUi(page);
  // USB is gone: the "Typing to" chip now names a paired Bluetooth device instead of USB.
  await page.locator('.target-chip .target-chip-v', { hasText: /\S/, hasNotText: /USB|Not connected|غير متصل/ }).waitFor({ timeout: 8000 });
  await row(page, 'GitHub').click();
  // Pick the iPad in the account sheet's "Type into" picker (remembered per browser).
  await page.locator('.target-picker button', { hasText: "Hasan's iPad" }).click();
  check((await page.evaluate(() => localStorage.getItem('keyra.target'))) !== null, 'target remembered');
  await page.locator('.act-both').click();
  await page.locator('.ready-ready .ready-title', { hasText: "Hasan's iPad" }).waitFor({ timeout: 5000 });
  await shot(page, `ready-connecting${tag}`, 1200);
  check((await button(base)) === 'connecting (blink)', 'a press before the host connects does nothing');
  await mock({ connected: true });
  await page.locator('.ready-ready .notice', { hasText: "Hasan's iPad" }).waitFor({ timeout: 5000 });
  await shot(page, `ready-ble${tag}`, 1200);
  check((await button(base)).startsWith('typing both'), 'button types over Bluetooth');
  await page.locator('.ready-typed').waitFor({ timeout: 5000 });
  await page.locator('.actions').waitFor({ timeout: 5000 });
  await page.keyboard.press('Escape');
  await page.locator('.layer .sheet').waitFor({ state: 'detached' });

  // The generator and Type text offer the same "Type into" choice, sharing the remembered pick.
  for (const hash of ['#/generate', '#/type']) {
    await goTo(page, hash.slice(1));
    const picker = page.locator('.layer .target-picker');
    await picker.waitFor({ timeout: 5000 });
    check((await picker.locator('button[aria-checked=true]').first().textContent())?.includes("Hasan's iPad") ?? false, `${hash}: the iPad is preselected`);
    await picker.locator('button', { hasText: 'USB' }).click();
    check((await page.evaluate(() => localStorage.getItem('keyra.target'))) === 'usb', `${hash}: picking USB is remembered`);
    await picker.locator('button', { hasText: "Hasan's iPad" }).click();
    await page.keyboard.press('Escape');
    await page.locator('.layer .sheet').waitFor({ state: 'detached' });
  }

  // Forget it again.
  await openTab(page, 'device');
  const ipad = section.locator('.bond-row', { hasText: "Hasan's iPad" });
  await ipad.waitFor();
  await page.waitForTimeout(400); // let the page transition finish before opening the alert
  await ipad.locator('.icon-btn').click();
  await page.locator('.alert-actions button').first().click();
  await section.locator('.bond-row', { hasText: "Hasan's iPad" }).waitFor({ state: 'detached' });
  console.log('  ✓ Bluetooth flow passed');
  await ctx.close();
}

// ---------- flow 3: home Wi‑Fi + trusted browser (SPEC §8.2), phone, English ----------

async function homeFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`home Wi‑Fi ${tag}`);
  // Through the home network an unknown browser must be trusted with the button first.
  await page.locator('input[type=password]').fill(PASS);
  await page.locator('button[type=submit]').click();
  await page.locator('.ready-ready').waitFor();
  check((await page.locator('.ready-title').textContent())?.includes('trust this browser'), 'trust prompt shown');
  await shot(page, `unlock-trust${tag}`, 1200);
  check((await button(base)) === 'approved trust_browser', 'button approves trust');
  await page.locator('.list-pane').waitFor({ timeout: 10000 }); // retried unlock succeeds

  await openTab(page, 'device');
  await page.locator('.nav-row', { hasText: /Home Wi.Fi/ }).click();
  await page.getByRole('switch', { name: /Use home Wi.Fi/ }).click(); // off → pick a network
  await page.locator('.net-row', { hasText: 'Al-Rashid Home' }).first().waitFor({ timeout: 8000 });
  check(await page.locator('.net-row', { hasText: 'Cafe Baghdad Free' }).isDisabled(), 'open network not joinable');
  await shot(page, `home-wifi-pick${tag}`);
  await page.locator('.net-row', { hasText: 'Al-Rashid Home' }).first().click();
  await page.locator('input[type=password]').fill('home-secret-42');
  await page.locator('form button[type=submit]').click();
  await page.locator('.ready-ready').waitFor();
  check((await button(base)) === 'approved home_wifi', 'button approves home_wifi');
  await page.locator('.home-status .chip-ok').waitFor({ timeout: 10000 });
  await page.locator('.home-hint').waitFor();
  await shot(page, `home-wifi${tag}`);
  await page.keyboard.press('Escape');

  await page.locator('.nav-row', { hasText: 'Trusted browsers' }).click();
  await page.locator('.trusted-row .chip-ink').waitFor();
  await shot(page, `trusted${tag}`);
  console.log('  ✓ flow passed');
  await ctx.close();
}

// ---------- flow 5: Settings → Passkeys (docs/FIDO.md): list and delete ----------

// ---------- Password health (SPEC §13): flags only, accounts open from the list ----------

async function healthFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`health ${tag || '(phone, ar, light)'}`);
  await page.locator('input[type=password]').waitFor();
  await unlockUi(page);
  await openTab(page, 'security');
  // The dashboard counts before the press: only "old" is known (Zain's), reused and weak wait.
  const stats = page.locator('.dash-health .stat-n');
  await stats.nth(2).filter({ hasText: '1' }).waitFor();
  check((await stats.nth(0).textContent()) === '–' && (await stats.nth(1).textContent()) === '–', 'reused and weak unknown before the press');
  await page.locator('.dash-health', { hasText: opts.lang === 'en' ? 'Password health' : 'صحة كلمات المرور' }).click();
  await page.locator('.health-summary').waitFor();
  // SPEC §13: with protectReveal, reused and weak wait for the reveal press; "old" does not.
  check(!(await page.locator('.health-summary').textContent()).match(/look good|بحالة جيدة/), 'before the press it does not say all is well');
  check((await page.locator('.health .acc-row').count()) === 1, 'only the old password is listed before the press');
  await page.locator('.health-summary .btn').click();
  await page.locator('.health .ready-ready').waitFor();
  check((await button(base)) === 'approved reveal', 'checking reused and weak passwords waits for the reveal press');
  await page.locator('.health-summary.warn').waitFor();
  // The seed: Amazon and Dropbox share a password, Router's is weak, Zain's is over a year old.
  check((await page.locator('.health .acc-row').count()) === 4, 'four flagged accounts listed');
  check(/4/.test((await page.locator('.health-summary strong').textContent()) ?? ''), 'summary counts 4 accounts');
  await shot(page, `health${tag}`);
  // Change every password (SPEC §13.1): start, everything is listed, end with a confirmation.
  await page.locator('.health .btn', { hasText: opts.lang === 'en' ? 'Start' : 'ابدأ' }).click();
  await page.locator('.alert .btn-primary').click();
  await page.locator('.rotate-card').waitFor();
  check((await page.locator('.rotate .acc-row').count()) === 24, 'every account with a password is on the list');
  await page.locator('.rotate-card').scrollIntoViewIfNeeded();
  await shot(page, `health-rotate${tag}`);
  await page.locator('.rotate > .btn').click();
  await page.locator('.alert .btn-danger-confirm').click();
  await page.locator('.rotate-card').waitFor({ state: 'detached' });
  await page.locator('.health .acc-row', { hasText: 'Router' }).first().click();
  await page.locator('.details').waitFor();
  check(page.url().includes('#/a/'), 'a flagged account opens');
  console.log('  ✓ health flow passed');
  await ctx.close();
}

// ---------- Activity (SPEC §15): a wrong guess is reported after the next unlock and logged ----------

async function activityFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`activity ${tag || '(phone, ar, light)'}`);
  await page.locator('input[type=password]').waitFor();
  const before = errors.length;
  await page.locator('input[type=password]').fill('not the passphrase');
  await page.locator('button[type=submit]').click();
  await page.locator('.field-error').first().waitFor({ timeout: 8000 });
  // The browser logs the deliberate wrong guess (401); that one is expected.
  for (let i = errors.length - 1; i >= before; i--) if (/status of 401/.test(errors[i])) errors.splice(i, 1);
  await unlockUi(page);
  const warn = page.locator('.toast-error');
  await warn.waitFor({ timeout: 5000 });
  check(/1/.test((await warn.textContent()) ?? ''), 'unlock reports the wrong attempt');
  await openTab(page, 'security');
  await page.locator('.dash-activity .dash-latest-text').waitFor(); // the newest event, on the dashboard
  await page.locator('.dash-activity', { hasText: opts.lang === 'en' ? 'Activity' : 'سجل النشاط' }).click();
  await page.locator('.activity-row').first().waitFor();
  const rows = await page.locator('.activity-row bdi').allTextContents();
  check(/Unlocked|فُتحت/.test(rows[0]), `newest first is the unlock (got "${rows[0]}")`);
  check(page.locator('.activity-row.warn').first() !== null && (await page.locator('.activity-row.warn').count()) >= 1, 'the failed attempts are listed');
  await shot(page, `activity${tag}`);
  console.log('  ✓ activity flow passed');
  await ctx.close();
}

// ---------- Delete after typing (SPEC §16): a one-time account goes after its password is typed ----------

async function burnFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`burn ${tag || '(phone, ar, light)'}`);
  await page.locator('input[type=password]').waitFor();
  await unlockUi(page);
  await goTo(page, '/new');
  const form = page.locator('.edit-form');
  await form.waitFor();
  const inputs = form.locator('input');
  await inputs.nth(0).fill('Backup code');
  await inputs.nth(2).fill('hasan');
  await form.locator('input[type=password]').fill('7731-0942-5518');
  await form.locator('.switch-row', { hasText: opts.lang === 'en' ? 'Delete after typing' : 'احذفه بعد' }).click();
  await form.locator('.burn-foot').waitFor();
  await shot(page, `edit-burn${tag}`);
  await page.locator('.save-btn').click();
  await page.locator('.layer .sheet').waitFor({ state: 'detached' });
  await row(page, 'Backup code').click();
  await page.locator('.burn-note').waitFor();
  await page.locator('.act-both').click();
  await page.locator('.ready-ready').waitFor();
  check((await button(base)).startsWith('typing both'), 'button types the one-time account');
  // Gone at once: the account sheet closes with a note instead of an error.
  await page.locator('.toast-ok').waitFor({ timeout: 6000 });
  await page.locator('.acc-row', { hasText: 'Backup code' }).waitFor({ state: 'detached', timeout: 5000 });
  const list = await (await fetch(`${base}/api/entries`, { headers: { cookie: (await ctx.cookies()).map((c) => `${c.name}=${c.value}`).join('; ') } })).json();
  check(!list.entries?.some((e) => e.title === 'Backup code'), 'the account is gone after its one use');
  console.log('  ✓ burn flow passed');
  await ctx.close();
}

// ---------- Hidden notes and typing what was armed (SPEC §5, §12.3) ----------

/** A second browser session, outside the page: its cookie and CSRF token. */
async function otherSession(base) {
  const r = await fetch(`${base}/api/unlock`, { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ passphrase: PASS }) });
  check(r.status === 200, `second session unlocks (${r.status})`);
  const cookie = (r.headers.get('set-cookie') ?? '').split(';')[0];
  return { cookie, csrf: (await r.json()).csrf };
}

async function notesFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`notes ${tag || '(phone, ar, light)'}`);
  await page.locator('input[type=password]').waitFor();
  await unlockUi(page);
  const id = (await pageApi(page, 'GET', '/api/entries')).body.entries.find((e) => e.title === 'Router').id;
  const before = (await pageApi(page, 'GET', `/api/entries/${id}`)).body;
  check(before.revealed === false && before.hasNotes === true && !('notes' in before), 'notes stay on Keyra until the press');

  // The row is there, masked, until the press.
  await row(page, 'Router').click();
  const hidden = page.locator('[data-testid=notes-hidden]');
  await hidden.waitFor();
  check(!(await page.locator('.notes').count()), 'no notes text before the press');
  await shot(page, `account-notes-hidden${tag}`);
  await hidden.locator('.icon-btn').click();
  await page.locator('.ready-ready').waitFor();
  check((await button(base)) === 'approved reveal', 'button approves the reveal');
  await page.locator('.notes', { hasText: 'TP-Link' }).waitFor({ timeout: 5000 });
  check(!(await hidden.count()), 'the masked row gives way to the notes');

  // Edited while the press is awaited: the press types nothing.
  await page.locator('.act-both').click();
  await page.locator('.ready-ready').waitFor();
  check((await pageApi(page, 'PUT', `/api/entries/${id}`, { password: 'admin-5678' })).status === 200, 'edited while armed');
  check((await button(base)) === 'typing both · Router', 'the press is taken');
  await page.locator('.ready-error', { hasText: L(opts, 'The account changed', 'تغيّر الحساب') }).waitFor({ timeout: 5000 });
  const last = (await pageApi(page, 'GET', '/api/state')).body.last;
  check(last.code === 'entry_changed' && !last.ok, `result is entry_changed (${last.code})`);
  await shot(page, `type-entry-changed${tag}`);

  // Another session cannot withdraw this session's action; this one can.
  await page.locator('.ready-error button').first().click(); // try again
  await page.locator('.ready-ready').waitFor();
  const other = await otherSession(base);
  const r = await fetch(`${base}/api/type/cancel`, { method: 'POST', headers: { cookie: other.cookie, 'X-Keyra-CSRF': other.csrf } });
  check(r.status === 409 && (await r.json()).error === 'not_cancelled', `another session's cancel is refused (${r.status})`);
  check((await pageApi(page, 'GET', '/api/state')).body.pending?.id === id, "another session's cancel leaves it armed");
  check((await pageApi(page, 'POST', '/api/type/cancel')).status === 204, 'own cancel');
  check((await pageApi(page, 'GET', '/api/state')).body.pending === null, 'own cancel withdraws it');
  console.log('  ✓ notes flow passed');
  await ctx.close();
}

// ---------- Settings storage erased at boot, unreadable token and tag records (SPEC §5, §17, §18) ----------

async function nvsFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`nvs reset ${tag || '(phone, ar, light)'}`);
  const before = errors.length;
  // Before any unlock: the banner explains the delay, and the delay holds.
  await page.locator('[data-testid=nvs-reset]').waitFor();
  check((await (await fetch(`${base}/api/state`)).json()).nvsReset === 'new_version', 'state carries nvsReset before the unlock');
  await page.locator('input[type=password]').fill(PASS);
  await page.locator('button[type=submit]').click();
  await page.getByText(L(opts, 'Too many tries', 'محاولات كثيرة')).waitFor();
  await shot(page, `unlock-nvs-reset${tag}`);
  await page.locator('button[type=submit]:not([disabled])').waitFor({ timeout: 10000 }); // retryAfterMs passed
  await page.locator('button[type=submit]').click();
  await page.locator('.list-pane').waitFor();
  await page.locator('.toast-error', { hasText: L(opts, 'erased its settings storage', 'مسح Keyra تخزين الإعدادات') }).waitFor();
  check((await pageApi(page, 'GET', '/api/state')).body.nvsReset === undefined, 'the unlock logged it: state no longer carries it');
  const ev = (await pageApi(page, 'GET', '/api/activity')).body.events.find((e) => e.kind === 'nvs_reset');
  check(ev?.detail === 1, 'activity has nvs_reset (newer NVS format)');
  await settingsRow(page, 'security', L(opts, 'Activity', 'سجل النشاط'));
  await page.locator('.activity-row.warn', { hasText: L(opts, 'newer Keyra', 'إصدار أحدث') }).first().waitFor();
  await page.keyboard.press('Escape');
  await page.locator('.toast-error').waitFor({ state: 'detached', timeout: 10000 }); // out of the screenshot

  // Token and tag records saved by a newer firmware: said, and nothing offered that would write over them.
  await settingsRow(page, 'device', L(opts, 'Apps and agents', 'التطبيقات والوكلاء'));
  await page.locator('.notice', { hasText: L(opts, 'Update Keyra', 'حدّث Keyra') }).waitFor();
  check(await page.locator('.sheet button', { hasText: L(opts, 'New access token', 'رمز وصول جديد') }).isDisabled(), 'no new token over an unreadable record');
  await shot(page, `apps-newer-record${tag}`);
  await page.keyboard.press('Escape');
  await settingsRow(page, 'device', L(opts, 'NFC tags', 'وسوم NFC'));
  await page.locator('.notice', { hasText: L(opts, 'Update Keyra', 'حدّث Keyra') }).waitFor();
  check(await page.locator('.sheet button', { hasText: L(opts, 'New tag', 'وسم جديد') }).isDisabled(), 'no new tag over an unreadable record');
  expectErrors(before, 429, 500);
  console.log('  ✓ nvs reset flow passed');
  await ctx.close();
}

// ---------- Auto-type sequences (SPEC §10.4): {PRESS} splits typing into parts, one press each ----------

async function sequenceFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  const en = opts.lang === 'en';
  console.log(`sequence ${tag || '(phone, ar, light)'}`);
  await page.locator('input[type=password]').waitFor();
  await unlockUi(page);
  await goTo(page, '/new');
  const form = page.locator('.edit-form');
  await form.waitFor();
  const inputs = form.locator('input');
  await inputs.nth(0).fill('Bank portal');
  await inputs.nth(2).fill('hasan');
  await form.locator('input[type=password]').fill('Euphrates-Bank-2026');
  check((await form.locator('.seq-editor').count()) === 0, 'the sequence editor starts collapsed');
  await form.locator('.seq-toggle').click();
  const seq = form.locator('.seq-editor input');
  // The editor refuses what the firmware refuses: no shortcut tokens.
  await seq.fill('{CTRL+V}');
  await form.locator('.seq-editor .field-error').waitFor();
  check(await page.locator('.save-btn').isDisabled(), 'an invalid sequence cannot be saved');
  await seq.fill('');
  for (const token of ['{USERNAME}', '{ENTER}', '{PRESS}', '{PASSWORD}', '{ENTER}']) await form.locator(`.seq-token[title="${token}"]`).click();
  check((await seq.inputValue()) === '{USERNAME}{ENTER}{PRESS}{PASSWORD}{ENTER}', 'token buttons insert at the caret');
  check((await form.locator('.seq-part').count()) === 2, 'the preview shows one line per press');
  await form.locator('.seq-preview').scrollIntoViewIfNeeded();
  await shot(page, `edit-sequence${tag}`);
  await page.locator('.save-btn').click();
  await page.locator('.layer .sheet').waitFor({ state: 'detached' });

  // Part 1, then part 2 after the next press.
  await row(page, 'Bank portal').click();
  await page.locator('.act-seq').click();
  await page.locator('.ready-ready').waitFor();
  await page.locator('.ready .seq-part.current', { hasText: '{USERNAME}' }).waitFor();
  await page.locator('.toast').waitFor({ state: 'detached', timeout: 8000 }); // "Saved" would cover the card
  await shot(page, `ready-sequence${tag}`);
  check((await button(base)) === 'typing sequence part 1/2 · Bank portal', 'the first press types part 1');
  await page.locator('.ready .seq-part.current', { hasText: '{PASSWORD}' }).waitFor({ timeout: 8000 });
  check(/2/.test((await page.locator('.ready-body').textContent()) ?? ''), 'Ready says part 2 is next');
  await shot(page, `ready-sequence-part2${tag}`);
  check((await button(base)) === 'typing sequence part 2/2 · Bank portal', 'the second press types part 2');
  await page.locator('.ready-typed').waitFor({ timeout: 8000 });
  await page.locator('.ready-typed').waitFor({ state: 'detached', timeout: 8000 });

  // Type → the order "Both" types.
  await openTab(page, 'typing');
  const orderRow = page.locator('.nav-row', { hasText: en ? 'Order for "Both"' : 'ترتيب «الاثنان معاً»' });
  await orderRow.click();
  const sheet = page.locator('.both-seq');
  await sheet.waitFor();
  check((await sheet.locator('.seq-part').count()) === 1, 'the built-in order is previewed');
  await sheet.locator('.seq-editor input').fill('{USERNAME}{TAB}{DELAY 500}{PASSWORD}{ENTER}');
  await shot(page, `settings-both-order${tag}`);
  await sheet.locator('button[type=submit]').click();
  await sheet.waitFor({ state: 'detached' });
  check((await orderRow.locator('.row-value').textContent()) === (en ? 'Custom' : 'مخصّص'), 'the row says the order is custom');
  const cookie = (await ctx.cookies()).map((c) => `${c.name}=${c.value}`).join('; ');
  const saved = await (await fetch(`${base}/api/settings`, { headers: { cookie } })).json();
  check(saved.bothSequence === '{USERNAME}{TAB}{DELAY 500}{PASSWORD}{ENTER}', 'bothSequence is stored on the device');

  // "Both" now types that order (as a sequence) on an account without its own.
  await page.evaluate(() => (location.hash = '#/'));
  await row(page, 'Microsoft').click();
  await page.locator('.act-both').click();
  await page.locator('.ready-ready').waitFor();
  check((await button(base)) === 'typing sequence part 1/1 · Microsoft', '"Both" uses the custom order');
  await page.locator('.ready-typed').waitFor({ timeout: 8000 });

  await openTab(page, 'typing');
  await orderRow.click();
  await sheet.locator('.btn-ghost', { hasText: en ? 'Reset to default' : 'أعد الافتراضي' }).click();
  await sheet.waitFor({ state: 'detached' });
  const reset = await (await fetch(`${base}/api/settings`, { headers: { cookie } })).json();
  check(reset.bothSequence === '', 'reset returns to the built-in order');
  console.log('  ✓ sequence flow passed');
  await ctx.close();
}

// ---------- Firmware update (SPEC §14): from a file and from the latest release ----------

/** An ESP-IDF app image as far as the mock checks it: magic, app description, signature sector. */
function fakeFirmware(version) {
  const b = Buffer.alloc(64 * 1024);
  b[0] = 0xe9;
  b.writeUInt32LE(0xabcd5432, 0x20);
  b.write(version, 0x30, 'latin1');
  b.write('keyra', 0x50, 'latin1');
  b[b.length - 4096] = 0xe7;
  return b;
}

async function updateFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`update ${tag || '(phone, ar, light)'}`);
  await page.locator('input[type=password]').waitFor();
  await unlockUi(page);
  await openTab(page, 'device');
  await page.locator('.nav-row', { hasText: opts.lang === 'en' ? 'Firmware update' : 'تحديث البرنامج' }).click();
  await page.locator('.update-summary').waitFor();
  // From GitHub (the mock's release is 1.1.0, the device 1.0.0).
  await page.locator('.update .btn-primary').click();
  await page.locator('.update-notes').waitFor({ timeout: 8000 });
  await shot(page, `update${tag}`);
  await page.locator('.update .btn-primary').click();
  await page.locator('[role=progressbar]').waitFor();
  await page.locator('.ready-ready').waitFor({ timeout: 10000 });
  check((await button(base)) === 'approved update', 'button installs the update');
  await page.locator('.ready-typed').waitFor({ timeout: 5000 });
  // The mock "restarts" into 1.1.0: locked, and the new version shows.
  await page.locator('button', { hasText: /^(Unlock|فتح)$/ }).click({ timeout: 10000 });
  await page.evaluate(() => (location.hash = '#/'));
  await unlockUi(page);
  const v = await (await fetch(`${base}/api/state`)).json();
  check(v.device.version === '1.1.0', `running the new version (got ${v.device.version})`);
  // From a file: an older image is refused, the same version is taken.
  await openTab(page, 'device');
  await page.locator('.nav-row', { hasText: opts.lang === 'en' ? 'Firmware update' : 'تحديث البرنامج' }).click();
  const before = errors.length;
  await page.locator('.update input[type=file]').setInputFiles({ name: 'keyra-firmware.bin', mimeType: 'application/octet-stream', buffer: fakeFirmware('1.0.0') });
  await page.locator('.ready-error').waitFor({ timeout: 8000 });
  // The browser logs the refusal (409 downgrade); that one is the point of the test.
  for (let i = errors.length - 1; i >= before; i--) if (/status of 409/.test(errors[i])) errors.splice(i, 1);
  check(/older|أقدم/.test((await page.locator('.ready-error').textContent()) ?? ''), 'an older version is refused');
  console.log('  ✓ update flow passed');
  await ctx.close();
}

async function passkeysFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`passkeys ${tag || '(phone, ar, light)'}`);
  await page.locator('input[type=password]').waitFor();
  await unlockUi(page);
  await openTab(page, 'security');
  await page.locator('.dash-tile', { hasText: opts.lang === 'en' ? '3 passkeys' : '3 مفاتيح مرور' }).waitFor(); // the count, on the dashboard
  await page.locator('.dash-tile', { hasText: opts.lang === 'en' ? 'Passkeys' : 'مفاتيح المرور' }).click();
  await page.locator('.passkey-row').first().waitFor();
  check((await page.locator('.passkey-row').count()) === 3, 'three seeded passkeys listed');
  check((await page.locator('.passkey-row bdi').first().textContent()) === 'www.amazon.com', 'newest first');
  const pinText = page.locator('.passkey-pin .callout');
  check(((await pinText.textContent()) ?? '').includes(L(opts, 'No PIN', 'لا يوجد رمز PIN')), 'no security key PIN yet');
  await shot(page, `passkeys${tag}`);
  const github = page.locator('.passkey-row', { hasText: 'github.com' });
  const keys = async () => (await (await authed(ctx, `${base}/api/fido`)).json()).passkeys.length;
  // Deleting waits for Keyra's button (SPEC §5): cancelled, the passkey stays.
  const askDelete = async () => {
    await github.locator('.icon-btn').click();
    await page.locator('.alert', { hasText: 'github.com' }).waitFor();
    await page.locator('.alert-actions button').first().click();
    await page.locator('.ready-ready').waitFor();
  };
  await askDelete();
  check((await keys()) === 3, 'passkey still there before the press');
  await page.locator('.ready-ready button').click();
  await github.waitFor();
  await waitFor(async () => (await presence(ctx, base)).result?.code === 'cancelled', 'delete_passkey withdrawn');
  check((await keys()) === 3, 'passkey stays after a cancel');
  await askDelete();
  check((await button(base)) === 'approved delete_passkey', 'button approves the passkey deletion');
  await page.locator('.ready-ready').waitFor({ state: 'detached', timeout: 5000 });
  await page.locator('.passkey-row').first().waitFor();
  check(!(await github.count()), 'deleted passkey not listed');
  check((await page.locator('.passkey-row').count()) === 2, 'passkey deleted');
  check((await keys()) === 2, 'passkey gone after the press');
  const r = await fetch(`${base}/api/fido`);
  check(r.status === 401, 'passkey list needs a session');
  // The computer sets a PIN (ClientPIN, docs/FIDO.md); the app only reports it.
  await fetch(`${base}/__mock/fido`, { method: 'POST', body: JSON.stringify({ pinSet: true, pinRetries: 5 }) });
  const fido = await (await authed(ctx, `${base}/api/fido`)).json();
  check(fido.pinSet === true && fido.pinRetries === 5, 'GET /api/fido reports the PIN');
  await page.keyboard.press('Escape');
  await page.locator('.dash-tile', { hasText: opts.lang === 'en' ? 'Passkeys' : 'مفاتيح المرور' }).click();
  await page.locator('.passkey-row').first().waitFor();
  const shown = (await pinText.textContent()) ?? '';
  check(shown.includes(L(opts, 'A PIN is set', 'رمز PIN مُعيَّن')) && shown.includes('5'), 'PIN set, 5 tries left shown');
  console.log('  ✓ passkeys flow passed');
  await ctx.close();
}

// ---------- Delete an account (SPEC §5): only a press of Keyra's button removes it ----------

async function deleteFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`delete account ${tag || '(phone, ar, light)'}`);
  await page.locator('input[type=password]').waitFor();
  await unlockUi(page);
  const entries = async () => (await (await authed(ctx, `${base}/api/entries`)).json()).entries;
  const victim = (await entries())[0];
  const there = async () => (await entries()).some((e) => e.id === victim.id);
  await goTo(page, `/a/${victim.id}/edit`);
  await page.locator('.ready-ready').waitFor(); // editing reveals the password: one press
  check((await button(base)) === 'approved reveal', 'button approves the reveal');
  const form = page.locator('.edit-form');
  await form.waitFor();
  const askDelete = async () => {
    await form.locator('.delete-btn').click();
    await page.locator('.alert-actions button').first().click();
    await page.locator('.ready-ready').waitFor();
  };
  await askDelete();
  check(await there(), 'account still there before the press');
  await page.locator('.ready-ready button').click();
  await form.waitFor();
  await waitFor(async () => (await presence(ctx, base)).result?.code === 'cancelled', 'delete_entry withdrawn');
  check(await there(), 'account stays after a cancel');
  await askDelete();
  check((await button(base)) === 'approved delete_entry', 'button approves the deletion');
  await page.locator('.toast-ok').waitFor({ timeout: 6000 });
  await page.locator('.layer .sheet').waitFor({ state: 'detached', timeout: 6000 });
  await page.locator('.acc-row', { hasText: victim.title }).waitFor({ state: 'detached', timeout: 5000 });
  check(!(await there()), 'account gone after the press');
  console.log('  ✓ delete flow passed');
  await ctx.close();
}

// ---------- Keyboard layouts (SPEC §10.1-10.3): pick one, Layout Doctor, layout-safe generator ----------

async function keyboardFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  const en = opts.lang === 'en';
  console.log(`keyboard ${tag || '(phone, ar, light)'}`);
  await page.locator('input[type=password]').waitFor();
  await unlockUi(page);
  const saved = () => page.evaluate(async () => (await (await fetch('/api/settings')).json()).layoutUsb);
  // The Arabic UI names layouts in Arabic (keyboard.ts AR_NAMES).
  const german = en ? 'German' : 'الألمانية';
  const ukName = en ? 'English (UK)' : 'الإنجليزية (البريطانية)';
  const usbRow = page.locator('.nav-row', { hasText: en ? 'USB keyboard layout' : 'تخطيط مفاتيح USB' });

  // Pick from the list: German (Windows).
  await openTab(page, 'device');
  await usbRow.click();
  await page.locator('.layout-row').first().waitFor();
  check((await page.locator('.layout-row').count()) === 16, 'every layout of the firmware table is offered');
  check((await page.locator('.layout-row .layout-exp').count()) === 15, 'all but US are marked experimental');
  await shot(page, `layouts${tag}`);
  await page.locator('.layout-row', { hasText: german }).first().click();
  await page.locator('.layer .sheet').waitFor({ state: 'detached' });
  check((await saved()) === 'de', 'German saved for USB');
  check(((await usbRow.textContent()) ?? '').includes(german), 'the row shows the saved layout');

  // Layout Doctor: Keyra types the probe; what appeared names the layout.
  await usbRow.click();
  await page.locator('.doctor-btn').click();
  await page.locator('.doctor-type').click();
  await page.locator('.ready-ready').waitFor();
  const typed = await button(base);
  check(typed === 'typing probe · qwzy ö"§-', `the probe is typed (${typed})`);
  await page.locator('.ready-typed').waitFor({ timeout: 5000 });
  const input = page.locator('.doctor-input');
  await input.waitFor({ timeout: 5000 });
  await input.fill(typed.slice('typing probe · '.length));
  await page.locator('.doctor-result').waitFor();
  // A German Windows and a German Mac computer show the same: Keyra already has one, offers the other.
  check(((await page.locator('.doctor-result .notice').textContent()) ?? '').includes(german), 'already set to the matching layout');
  check((await page.locator('.doctor-use').count()) === 1, 'the Mac twin is offered');
  await shot(page, `layout-doctor${tag}`);
  // The computer showed the UK layout's line instead.
  await input.fill('qwyz ;"£/');
  await page.locator('.doctor-use', { hasText: ukName }).click();
  await page.locator('.layer .sheet').waitFor({ state: 'detached' });
  check((await saved()) === 'uk', 'the suggested layout is saved');

  // Generator: a custom symbol set, then only characters the same on UK (USB) and US (Bluetooth).
  const bodies = [];
  page.on('request', (r) => r.url().endsWith('/api/generate') && bodies.push(JSON.parse(r.postData() ?? '{}')));
  await goTo(page, '/generate');
  await page.waitForFunction(() => (document.querySelector('.gen-preview')?.textContent ?? '').trim().length === 20);
  await page.locator('.symbol-input').fill('-_.-');
  await page.locator('.symbol-input').press('Enter');
  check((await page.locator('.symbol-input').inputValue()) === '-_.', 'symbol set cleaned to distinct punctuation');
  await page.waitForFunction(() => {
    const v = (document.querySelector('.gen-preview')?.textContent ?? '').trim();
    return /^[A-Za-z0-9._-]{20}$/.test(v) && /[._-]/.test(v);
  });
  await page.locator('.symbol-input').fill('');
  await page.locator('.symbol-input').press('Enter'); // back to the default set
  const safe = page.getByRole('switch', { name: en ? 'Safe for my keyboard layouts' : 'آمنة لتخطيطات لوحات مفاتيحي' });
  check(((await page.locator('.row-note').textContent()) ?? '').includes(ukName), 'the note names the layouts');
  const before = bodies.length;
  await safe.click();
  await page.waitForFunction(() => document.querySelector('.gen-preview.busy') === null);
  for (let i = 0; i < 40 && !bodies.slice(before).some((b) => b.layoutSafe); i++) await page.waitForTimeout(100);
  await page.waitForFunction(() => document.querySelector('.gen-preview.busy') === null);
  const last = bodies.at(-1);
  check(last.layoutSafe === true && JSON.stringify(last.layouts) === '["uk","us"]' && !('symbolSet' in last), `layout-safe request (${JSON.stringify(last)})`);
  const pw = ((await page.locator('.gen-preview').textContent()) ?? '').trim();
  check(pw.length === 20 && !/[@"#]/.test(pw), `no character that moves between UK and US (${pw})`);
  await safe.scrollIntoViewIfNeeded();
  await shot(page, `generate-layout-safe${tag}`);
  console.log('  ✓ keyboard flow passed');
  await ctx.close();
}

// ---------- flow 4: generator → type twice → save → update → history; type text (SPEC §9) ----------

async function generatorFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`generator ${tag || '(phone, ar, light)'}`);
  await unlockUi(page);
  const preview = page.locator('.gen-preview');
  const pwNow = async () => ((await preview.textContent()) ?? '').trim();

  await page.locator('nav .tab[href="#/typing"]').click();
  await page.locator('.hero-action', { hasText: L(opts, 'Generate password', 'توليد كلمة مرور') }).click();
  await page.waitForFunction(() => (document.querySelector('.gen-preview')?.textContent ?? '').trim().length === 20);
  check(/bits/.test((await page.locator('.meter-label').textContent()) ?? '') || /بت/.test((await page.locator('.meter-label').textContent()) ?? ''), 'entropy shown');
  await page.locator('.len-input').fill('32');
  await page.locator('.len-input').press('Enter');
  await page.waitForFunction(() => (document.querySelector('.gen-preview')?.textContent ?? '').trim().length === 32);
  const symbols = page.locator('.layer').getByRole('switch').nth(3);
  await symbols.click(); // symbols off
  await page.waitForFunction(() => /^[A-Za-z0-9]{32}$/.test((document.querySelector('.gen-preview')?.textContent ?? '').trim()));
  await symbols.click(); // back on
  await page.waitForFunction(() => /[^A-Za-z0-9]/.test((document.querySelector('.gen-preview')?.textContent ?? '').trim()));
  await shot(page, `generate${tag}`);
  const pw1 = await pwNow();
  check(pw1.length === 32, `generated ${pw1.length} chars`);

  // Type twice: password, Tab, password.
  await page.locator('.gen-twice').click();
  await page.locator('.ready-ready').waitFor();
  check((await button(base)) === `typing text (${2 * 32 + 1} chars)`, 'typed twice with a Tab between');
  await page.locator('.ready-typed').waitFor({ timeout: 5000 });
  await page.locator('.gen-actions').waitFor({ timeout: 5000 });
  check((await pwNow()) === pw1, 'same password after typing');

  // Save as a new account: the form opens with the password filled in.
  await page.locator('.gen-save').click();
  await page.locator('.save-new').click();
  const form = page.locator('.edit-form');
  await form.waitFor();
  check((await form.locator('input[type=password]').inputValue()) === pw1, 'new account prefilled');
  await form.locator('input').nth(0).fill('Shop');
  await page.locator('.save-btn').click();
  await row(page, 'Shop').waitFor();
  await page.locator('.layer .sheet').waitFor({ state: 'detached' });

  // A second password replaces it: the first moves to the account's history.
  await page.locator('nav .tab[href="#/typing"]').click();
  await page.locator('.hero-action', { hasText: L(opts, 'Generate password', 'توليد كلمة مرور') }).click();
  await page.waitForFunction((old) => {
    const v = (document.querySelector('.gen-preview')?.textContent ?? '').trim();
    return v.length === 32 && v !== old;
  }, pw1);
  const pw2 = await pwNow();
  await page.locator('.gen-save').click();
  await page.locator('.save-update').click();
  await page.locator('.pick .acc-row', { hasText: 'Shop' }).click();
  await page.locator('.alert .btn-primary').click();
  // This sheet never saw the old password: replacing it is a press (protectReveal, SPEC §12.5b).
  await page.locator('.ready-ready').waitFor();
  check((await button(base)) === 'approved reveal', 'button approves the new password');
  await page.locator('.history-row').waitFor();
  check((await page.locator('.history-row').count()) === 1, 'one old password');
  await page.locator('.history-row .icon-btn').first().click(); // reveal
  await page.waitForTimeout(400);
  await button(base); // secrets reach the phone only after a press (SPEC §12.3); it reveals this account once (§12.5b)
  await page.waitForFunction((pw) => (document.querySelector('.history-row .kv-value')?.textContent ?? '').trim() === pw, pw1, { timeout: 5000 }).catch(() => {});
  check(((await page.locator('.history-row .kv-value').textContent()) ?? '').trim() === pw1, 'history holds the first password');
  await page.locator('.details .kv-row', { hasText: /Password|كلمة المرور/ }).locator('.icon-btn').first().click();
  check((await page.locator('.details .secret').first().textContent())?.trim() === pw2, 'current password is the second one');
  await shot(page, `account-history${tag}`);

  // The Edit form's inline generator. Opened from the sheet that revealed the account: no second press (§12.5b).
  await page.locator(`.icon-btn[aria-label="${L(opts, 'Edit', 'تعديل')}"]`).first().click();
  await page.locator('.gen-toggle').click();
  await page.waitForFunction(() => (document.querySelector('.gen-inline .gen-preview')?.textContent ?? '').trim().length === 32);
  const pw3 = ((await page.locator('.gen-inline .gen-preview').textContent()) ?? '').trim();
  await page.locator('.gen-inline').scrollIntoViewIfNeeded();
  await shot(page, `edit-generator${tag}`);
  await page.locator('.gen-inline .btn-primary').click();
  check((await page.locator('.edit-form input[type=password]').inputValue()) === pw3, 'inline generator fills the field');
  await page.locator('.layer .sheet-end .icon-btn').last().click(); // close: unsaved, so it asks first
  await page.locator('.alert .btn-danger-confirm').click(); // discard
  await page.locator('.edit-form').waitFor({ state: 'detached' });
  await page.evaluate(() => (location.hash = '#/'));
  await page.locator('.layer .sheet').waitFor({ state: 'detached' });

  // Type text, from the Type tab.
  await page.locator('nav .tab[href="#/typing"]').click();
  await page.locator('.hero-action', { hasText: L(opts, 'Type text', 'كتابة نص') }).click();
  await page.locator('.type-text textarea').fill('hello world');
  await shot(page, `type-text${tag}`);
  await page.locator('.type-text button[type=submit]').click();
  await page.locator('.ready-ready').waitFor();
  check((await button(base)) === 'typing text (11 chars)', 'text typed once');
  await page.locator('.ready-typed').waitFor({ timeout: 5000 });
  await page.locator('.type-text').waitFor({ timeout: 5000 });
  check((await page.locator('.type-text textarea').inputValue()) === '', 'text cleared after typing');
  console.log('  ✓ flow passed');
  await ctx.close();
}

// ---------- helpers for the account/safety flows below ----------

const L = (opts, en, ar) => (opts.lang === 'en' ? en : ar);

/** Drops the browser's log lines for responses a flow provoked on purpose (e.g. a wrong guess's 401). */
function expectErrors(before, ...statuses) {
  const re = new RegExp(`status of (${statuses.join('|')})`);
  for (let i = errors.length - 1; i >= before; i--) if (re.test(errors[i])) errors.splice(i, 1);
}

/** The app's own API call from inside the page (session cookie + CSRF header), → { status, body, retryAfter }. */
function pageApi(page, method, path, body) {
  return page.evaluate(
    async ([method, path, body]) => {
      const headers = { 'Content-Type': 'application/json', 'X-Keyra-CSRF': sessionStorage.getItem('keyra.csrf') ?? '' };
      const r = await fetch(path, { method, headers, body: body === undefined ? undefined : JSON.stringify(body) });
      const text = await r.text();
      return { status: r.status, body: text ? JSON.parse(text) : null, retryAfter: r.headers.get('Retry-After') };
    },
    [method, path, body],
  );
}

/** Opens an in-app route the way a tap does (lib/router.ts go): pushed, so closing it goes back. */
async function goTo(page, path) {
  await page.evaluate((p) => {
    history.pushState({ k: (history.state?.k ?? 0) + 1 }, '', `#${p}`);
    dispatchEvent(new HashChangeEvent('hashchange'));
  }, path);
}

/** Opens a tab (#/typing, #/security, #/device) and waits until its settings have loaded. */
async function openTab(page, tab) {
  await page.evaluate((t) => (location.hash = `#/${t}`), tab);
  await page.locator(`.tab-page.${tab}[data-loaded]`).waitFor();
}

/** Opens a row or dashboard tile of a tab by its label. */
async function settingsRow(page, tab, label) {
  await openTab(page, tab);
  await page.waitForTimeout(400); // let the page transition finish before opening a sheet
  await page.locator(`.tab-page.${tab}`).locator('.nav-row, .dash-card', { hasText: label }).first().click();
}

/** Locks from the top bar and opens the unlock form again. */
async function lockUi(page) {
  await page.evaluate(() => (location.hash = '#/'));
  await page.locator('.layer .sheet').waitFor({ state: 'detached' });
  await page.locator('.top-bar .icon-btn').last().click();
  await page.locator('.locked-glyph').waitFor();
  await page.locator('button', { hasText: /^(Unlock|فتح)$/ }).click();
  await page.locator('input[type=password]').first().waitFor();
}

/** A wrong passphrase on the unlock form is refused (its 401 is expected). */
async function unlockWrong(page, pass) {
  const before = errors.length;
  await page.locator('input[type=password]').fill(pass);
  await page.locator('button[type=submit]').click();
  await page.locator('.field-error').first().waitFor({ timeout: 8000 });
  expectErrors(before, 401);
}

// ---------- Recovery key (SPEC §12.2): created with a press, it sets a new passphrase on the unlock screen ----------

async function recoveryFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`recovery ${tag || '(phone, ar, light)'}`);
  await page.locator('input[type=password]').waitFor();
  await unlockUi(page);
  await settingsRow(page, 'security', L(opts, 'Recovery kit', 'عدّة الاسترداد'));
  await page.locator('.recovery .btn', { hasText: L(opts, 'Create recovery kit', 'أنشئ عدّة الاسترداد') }).click();
  await page.locator('.recovery .ready-ready').waitFor();
  check((await button(base)) === 'approved recovery', 'button approves the recovery key');
  const keyEl = page.locator('[data-testid=recovery-key]');
  await keyEl.waitFor({ timeout: 8000 });
  const keyText = ((await keyEl.textContent()) ?? '').trim();
  check(keyText.length >= 40, `recovery key shown (${keyText.length} chars)`);
  await page.locator('.recovery .btn', { hasText: L(opts, "I've saved it", 'حفظته') }).click();
  await page.locator('.recovery').waitFor({ state: 'detached' });

  await lockUi(page);
  await page.locator('button', { hasText: L(opts, 'Use recovery key', 'استخدم مفتاح الاسترداد') }).click();
  const form = page.locator('.recover-form');
  await form.waitFor();
  await form.locator('.mono-input').first().fill(keyText);
  await form.locator('input[type=password]').nth(0).fill(NEW_PASS);
  await form.locator('input[type=password]').nth(1).fill(NEW_PASS);
  await form.locator('button[type=submit]').click();
  await page.locator('.list-pane').waitFor({ timeout: 10000 });
  await page.locator('.toast-ok').waitFor({ timeout: 5000 });

  // The old passphrase is gone; the one set with the key opens the vault.
  await lockUi(page);
  await unlockWrong(page, PASS);
  await unlockUi(page, NEW_PASS);
  console.log('  ✓ recovery flow passed');
  await ctx.close();
}

// ---------- Restore (SPEC §11): merge without a press, replace after one; a wrong passphrase stops before it ----------

async function restoreFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`restore ${tag || '(phone, ar, light)'}`);
  await page.locator('input[type=password]').waitFor();
  await unlockUi(page);
  const count = async () => (await pageApi(page, 'GET', '/api/entries')).body.entries.length;
  const seeded = await count();

  const passkeys = async () => (await pageApi(page, 'GET', '/api/fido')).body.passkeys.length;
  check((await passkeys()) === 3, 'three seeded passkeys');

  const setting = async () => (await pageApi(page, 'GET', '/api/settings')).body.passkeysInBackup;
  check((await setting()) === true, 'passkeys are in backups by default');
  const backupText = page.locator('.backup .callout').first();
  const openBackup = async (withPasskeys) => {
    await goTo(page, '/backup');
    const left = L(opts, 'Passkeys are left out', 'ولا يحوي مفاتيح المرور');
    await backupText.waitFor();
    check(((await backupText.textContent()) ?? '').includes(left) === !withPasskeys, `backup text says passkeys ${withPasskeys ? 'in' : 'out'}`);
  };
  const pkSwitch = page.locator('.switch-row', { hasText: L(opts, 'Passkeys in backups', 'مفاتيح المرور في النسخ الاحتياطية') });
  const openSettings = async () => {
    await page.evaluate(() => (location.hash = '#/security'));
    await pkSwitch.waitFor();
  };

  const backupPass = 'restore test passphrase';
  await openBackup(true);
  await shot(page, `backup${tag}`);
  const backup = await downloadBackup(page, base, backupPass);
  const compare = async (buffer, expected) => {
    await page.locator('.backup input[type=file]').setInputFiles({ name: 'copy.json', mimeType: 'application/json', buffer });
    await page.locator('.backup [role=status]', { hasText: expected }).waitFor({ timeout: 5000 });
  };
  await compare(backup, L(opts, 'Exact copy', 'الملف مطابق'));
  await compare(backup.subarray(0, -1), L(opts, 'File differs', 'الملف مختلف'));

  // Off: at once, no press.
  await openSettings();
  await pkSwitch.click();
  await waitFor(async () => (await pkSwitch.getAttribute('aria-checked')) === 'false', 'switch off');
  check((await setting()) === false, 'passkeys left out of backups');
  await openBackup(false);
  const backupNoPasskeys = await downloadBackup(page, base, backupPass);
  check(JSON.parse(backup.toString()).v === 3 && JSON.parse(backupNoPasskeys.toString()).v === 3, 'v3 backup files downloaded');

  // On again: only after a press of Keyra's button.
  await openSettings();
  await pkSwitch.click();
  await page.locator('.settings .ready-ready').waitFor();
  await page.locator('.settings .ready-ready').scrollIntoViewIfNeeded();
  await shot(page, `settings-passkeys-backup-press${tag}`);
  check((await setting()) === false, 'not on before the press');
  check((await button(base)) === 'approved passkeys_backup_on', 'button turns passkeys in backups on');
  await pkSwitch.waitFor({ timeout: 8000 });
  await waitFor(async () => (await pkSwitch.getAttribute('aria-checked')) === 'true', 'switch on after the press');
  check((await setting()) === true, 'passkeys in backups again');
  await openBackup(true);
  // An account added after the backup: a merge keeps it, a replace drops it.
  check((await pageApi(page, 'POST', '/api/entries', { title: 'After the backup', username: 'later', password: 'Later-Password-77' })).status === 201, 'entry added');

  // Restore is its own screen (Device → Restore from a backup).
  await goTo(page, '/restore');
  const file = page.locator('.backup input[type=file]');
  const pass = page.locator('.backup input[type=password]').first();
  const restoreBtn = page.locator('.backup .btn', { hasText: L(opts, /^Restore$/, /^استعادة$/) });
  const seg = (label) => page.locator('.backup .seg-item', { hasText: label });

  // Merge: on the press too (a merge can overwrite accounts and add passkey keys); every entry
  // of the file matches one here, so the newer account stays.
  await file.setInputFiles({ name: 'keyra-backup.json', mimeType: 'application/json', buffer: backup });
  await pass.fill(backupPass);
  await seg(L(opts, 'Merge', 'دمج')).click();
  await restoreBtn.click();
  await page.locator('.backup .ready-ready').waitFor();
  check((await count()) === seeded + 1, 'nothing merged before the press');
  check((await button(base)) === 'approved restore', 'button approves the merge');
  const merged = page.locator('.toast-ok', { hasText: L(opts, 'Restored', 'استُعيد') });
  await merged.waitFor({ timeout: 8000 });
  check(new RegExp(`\\b${seeded + 1}\\b`).test((await merged.textContent()) ?? ''), `merge leaves ${seeded + 1} accounts`);
  check((await count()) === seeded + 1, 'merge keeps the newer account');
  check((await passkeys()) === 3, 'merge does not duplicate passkeys');
  await merged.waitFor({ state: 'detached', timeout: 8000 });

  // Replace with a wrong passphrase: refused at once, nothing waits for the button.
  await file.setInputFiles({ name: 'keyra-backup.json', mimeType: 'application/json', buffer: backup });
  await pass.fill('not the backup passphrase');
  await seg(L(opts, 'Replace', 'استبدال')).click();
  const before = errors.length;
  await restoreBtn.click();
  await page.locator('.alert .btn-danger-confirm').click();
  await page.locator('.backup .field-error').waitFor({ timeout: 8000 });
  expectErrors(before, 401);
  const st = (await pageApi(page, 'GET', '/api/state')).body;
  check(!st.presence.awaiting && (await page.locator('.ready-ready').count()) === 0, 'a wrong passphrase never asks for the button');

  // Replace: after the press the vault is exactly the backup.
  await pass.fill(backupPass);
  await restoreBtn.click();
  await page.locator('.alert .btn-danger-confirm').click();
  await page.locator('.backup .ready-ready').waitFor();
  check((await button(base)) === 'approved restore', 'button approves the replace');
  await page.locator('.toast-ok', { hasText: new RegExp(`\\b${seeded}\\b`) }).waitFor({ timeout: 8000 });
  check((await count()) === seeded, 'replace drops the newer account');
  check((await passkeys()) === 3, 'replace keeps the passkeys of the backup');
  console.log('  ✓ restore flow passed');
  await ctx.close();
  return { backup, backupNoPasskeys, backupPass };
}

/** Backup screen → the downloaded file, after the press (SPEC §12.3). */
async function downloadBackup(page, base, passphrase) {
  await page.locator('.backup input[type=password]').first().fill(passphrase);
  const [download] = await Promise.all([
    page.waitForEvent('download'),
    (async () => {
      await page.locator('.backup .btn-primary').first().click();
      await page.waitForTimeout(500);
      check((await button(base)) === 'approved backup', 'button approves the backup');
    })(),
  ]);
  return readFileSync(await download.path());
}

/** A v3 backup holding `n` passkeys no Keyra here has seen, in the mock's record format. */
function craftBackup(passphrase, n) {
  const salt = randomBytes(16);
  const iv = randomBytes(12);
  const c = createCipheriv('aes-256-gcm', pbkdf2Sync(passphrase, salt, 1000, 32, 'sha256'), iv);
  const records = Array.from({ length: n }, (_, i) =>
    Buffer.from(JSON.stringify({ id: 1000 + i, rpId: `site${i}.example`, userName: `user${i}`, displayName: '', created: 0, cred: randomBytes(16).toString('base64') })).toString('base64'),
  );
  const plain = JSON.stringify({ entries: [], passkeys: { keys: [randomBytes(32).toString('base64')], records, counter: 0 } });
  const data = Buffer.concat([c.update(plain), c.final(), c.getAuthTag()]);
  const kdf = { alg: 'pbkdf2-sha256', iter: 1000, salt: salt.toString('base64') };
  return Buffer.from(JSON.stringify({ format: 'keyra-backup', v: 3, kdf, iv: iv.toString('base64'), data: data.toString('base64') }));
}

// ---------- Passkeys in backups (docs/research/PASSKEY-BACKUP.md): onto a new Keyra ----------

async function restorePasskeysFlow(base, opts, { backup, backupNoPasskeys, backupPass }) {
  // A new Keyra, set up over the API, as after losing the old one.
  const setup = await fetch(`${base}/api/setup`, { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ passphrase: PASS, wifiPassword: 'New-Keyra-2026' }) });
  check(setup.status === 202, 'setup waits for the button');
  check((await button(base)) === 'approved setup', 'button approves the setup');
  const { ctx, page, tag } = await open(base, opts);
  console.log(`restore passkeys ${tag || '(phone, ar, light)'}`);
  await page.locator('input[type=password]').waitFor();
  await unlockUi(page);
  const passkeys = async () => (await pageApi(page, 'GET', '/api/fido')).body.passkeys.length;
  check((await passkeys()) === 0, 'a new Keyra has no passkeys');

  await goTo(page, '/restore');
  const restore = async (buffer, mode, toastText) => {
    await page.locator('.backup input[type=file]').setInputFiles({ name: 'keyra-backup.json', mimeType: 'application/json', buffer });
    await page.locator('.backup input[type=password]').first().fill(backupPass);
    await page.locator('.backup .seg-item', { hasText: mode === 'merge' ? L(opts, 'Merge', 'دمج') : L(opts, 'Replace', 'استبدال') }).click();
    await page.locator('.backup .btn', { hasText: L(opts, /^Restore$/, /^استعادة$/) }).click();
    if (mode === 'replace') await page.locator('.alert .btn-danger-confirm').click();
    if (!toastText) return ''; // refused before the press
    await page.locator('.backup .ready-ready').waitFor();
    check((await button(base)) === 'approved restore', `button approves the ${mode}`);
    const toast = page.locator('.toast-ok', { hasText: toastText });
    await toast.waitFor({ timeout: 8000 });
    const text = (await toast.textContent()) ?? '';
    await toast.waitFor({ state: 'detached', timeout: 8000 });
    return text;
  };

  // Passkeys left out of the file: none come back.
  const noPk = await restore(backupNoPasskeys, 'replace', L(opts, 'Restored', 'استُعيد'));
  check(!/passkey|مرور/.test(noPk), `no passkeys named: ${noPk}`);
  check((await passkeys()) === 0, 'a backup without passkeys brings none');

  // Passkeys in the file: replace brings every one back.
  await restore(backup, 'replace', L(opts, 'Keyra now has 3 passkeys', 'في Keyra الآن 3 مفاتيح مرور'));
  check((await passkeys()) === 3, 'replace brings the passkeys back');

  // Merging the same file again adds nothing.
  const again = await restore(backup, 'merge', L(opts, 'Keyra now has 3 passkeys', 'في Keyra الآن 3 مفاتيح مرور'));
  check((await passkeys()) === 3, `merge does not duplicate passkeys: ${again}`);

  // Passkeys this Keyra lacks are added and named.
  await restore(craftBackup(backupPass, 2), 'merge', L(opts, 'Keyra now has 5 passkeys', 'في Keyra الآن 5 مفاتيح مرور'));
  check((await passkeys()) === 5, 'merge adds the new passkeys');

  // Over 50: refused before anything changes, with a clear message.
  const before = errors.length;
  await restore(craftBackup(backupPass, 48), 'merge');
  await page.locator('.backup .notice-err', { hasText: L(opts, 'Not restored', 'لم تتم الاستعادة') }).waitFor({ timeout: 8000 });
  expectErrors(before, 409);
  check((await passkeys()) === 5, 'a refused merge changes nothing');
  await shot(page, `restore-passkeys-full${tag}`);
  console.log('  ✓ restore passkeys flow passed');
  await ctx.close();
}

// ---------- Factory reset from Settings (press) → Welcome ----------

async function resetFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`factory reset ${tag || '(phone, ar, light)'}`);
  await page.locator('input[type=password]').waitFor();
  await unlockUi(page);
  await openTab(page, 'device');
  await page.waitForTimeout(400);
  await page.locator('.danger-group .nav-row').click();
  await page.locator('.alert .btn-danger-confirm').click();
  await page.locator('.ready-ready').waitFor();
  check((await button(base)) === 'approved factory_reset', 'button approves the reset');
  await page.locator('.welcome').waitFor({ timeout: 10000 });
  await page.locator('.toast-ok', { hasText: L(opts, 'Keyra is starting fresh.', 'سيبدأ Keyra من جديد.') }).waitFor({ timeout: 6000 });
  const st = await (await fetch(`${base}/api/state`)).json();
  check(st.initialized === false && st.unlocked === false, 'device is uninitialized after the reset');
  console.log('  ✓ factory reset flow passed');
  await ctx.close();
}

// ---------- Change passphrase: wrong current is refused and throttled like unlock; the new one unlocks ----------

async function passphraseFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`passphrase ${tag || '(phone, ar, light)'}`);
  await page.locator('input[type=password]').waitFor();
  await unlockUi(page);
  await settingsRow(page, 'security', L(opts, 'Change master passphrase', 'تغيير العبارة الرئيسية'));
  const sheet = page.locator('.layer .sheet form');
  await sheet.waitFor();
  const fields = sheet.locator('input[type=password]');
  await fields.nth(0).fill('not my passphrase');
  await fields.nth(1).fill(NEW_PASS);
  await fields.nth(2).fill(NEW_PASS);
  let before = errors.length;
  await sheet.locator('button[type=submit]').click();
  await sheet.locator('.field-error', { hasText: L(opts, "That passphrase isn't right.", 'هذه العبارة غير صحيحة.') }).waitFor({ timeout: 8000 });

  // Shared throttle with unlock (Vault::attempt): the 5th wrong guess waits 2 s, then both answer 429.
  let r;
  for (let i = 2; i <= 5; i++) r = await pageApi(page, 'POST', '/api/passphrase', { current: 'still wrong', next: NEW_PASS });
  check(r.status === 401 && r.body.error === 'wrong' && r.body.retryAfterMs === 2000, `5th wrong guess says wait (${JSON.stringify(r.body)})`);
  r = await pageApi(page, 'POST', '/api/passphrase', { current: PASS, next: NEW_PASS });
  check(r.status === 429 && r.body.error === 'rate_limited' && r.body.retryAfterMs > 0 && r.retryAfter === '2', `then 429 (${JSON.stringify(r)})`);
  r = await pageApi(page, 'POST', '/api/unlock', { passphrase: PASS });
  check(r.status === 429, 'unlock shares the throttle');
  expectErrors(before, 401, 429);
  await page.waitForTimeout(2100);

  await fields.nth(0).fill(PASS);
  await sheet.locator('button[type=submit]').click();
  await page.locator('.toast-ok', { hasText: L(opts, 'Passphrase changed.', 'تم تغيير العبارة.') }).waitFor({ timeout: 8000 });
  await sheet.waitFor({ state: 'detached' });

  await lockUi(page);
  await unlockWrong(page, PASS);
  await unlockUi(page, NEW_PASS);
  console.log('  ✓ passphrase flow passed');
  await ctx.close();
}

// ---------- Settings persist on the device; mock contract checks (state, typing text per layout) ----------

async function settingsFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`settings ${tag || '(phone, ar, light)'}`);
  await page.locator('input[type=password]').waitFor();
  const anon = await (await fetch(`${base}/api/state`)).json();
  check(!('usbOs' in anon.host), 'host.usbOs is not shown without a session');
  await unlockUi(page);
  check('usbOs' in (await pageApi(page, 'GET', '/api/state')).body.host, 'host.usbOs is shown to a session');

  const autoLock = L(opts, 'Auto-lock', 'القفل التلقائي');
  await settingsRow(page, 'security', autoLock);
  const put = page.waitForRequest((q) => q.url().endsWith('/api/settings') && q.method() === 'PUT');
  await page.locator('[role=radio]', { hasText: L(opts, '30 min', '30 دقيقة') }).click();
  check(JSON.parse((await put).postData() ?? '{}').autoLockMin === 30, 'PUT /api/settings carries autoLockMin');
  await page.locator('.nav-row', { hasText: autoLock }).locator('.row-value', { hasText: '30' }).waitFor();

  await page.reload();
  await settingsRow(page, 'security', autoLock).catch(async () => {
    await unlockUi(page); // a reload may land on the unlock screen; the setting lives on the device either way
    await settingsRow(page, 'security', autoLock);
  });
  await page.locator('[role=radio][aria-checked=true]', { hasText: '30' }).waitFor();
  check((await pageApi(page, 'GET', '/api/settings')).body.autoLockMin === 30, 'autoLockMin persisted');
  check((await pageApi(page, 'GET', '/api/state')).body.autoLockMin === 30, 'state reports the new auto-lock');
  await page.keyboard.press('Escape');

  // Free text is checked against the output's layout (validate::typeText), not as ASCII.
  const before = errors.length;
  let r = await pageApi(page, 'POST', '/api/type', { text: 'Grüße', target: 'usb' });
  check(r.status === 400, `US layout cannot type ü/ß (${r.status})`);
  check((await pageApi(page, 'PUT', '/api/settings', { layoutUsb: 'de' })).status === 200, 'German set for USB');
  r = await pageApi(page, 'POST', '/api/type', { text: 'Grüße', target: 'usb' });
  check(r.status === 202, `German layout types ü/ß (${r.status})`);
  check((await button(base)) === 'typing text (5 chars)', 'the text is typed after a press');
  expectErrors(before, 400);
  await page.waitForTimeout(800);
  check((await pageApi(page, 'GET', '/api/state')).body.last?.code === 'typed', 'typed without unsupported_char');

  // GET /api/keyboard "chars" and the Type text screen check text the way the device does.
  const kbd = (await pageApi(page, 'GET', '/api/keyboard')).body;
  const charsOf = (id) => kbd.layouts.find((l) => l.id === id).chars;
  check(charsOf('us').length === 95, 'US layout: exactly printable ASCII');
  check(charsOf('de').includes('ü') && !charsOf('ar').includes('a'), 'German has ü, Arabic 101 has no Latin letters');
  const typeScreen = async (text) => {
    await page.evaluate(() => (location.hash = '#/'));
    await goTo(page, '/type');
    await page.locator('.type-text textarea').fill(text);
    await page.waitForTimeout(300); // GET /api/keyboard
    return page.locator('.type-text .notice').count();
  };
  check((await typeScreen('Grüße')) === 0, 'German: Grüße accepted on the Type text screen');
  check(!(await page.locator('.type-text button[type=submit]').isDisabled()), 'and it can be sent');
  check((await pageApi(page, 'PUT', '/api/settings', { layoutUsb: 'ar' })).status === 200, 'Arabic 101 set for USB');
  check((await typeScreen('ab سلام')) === 1, 'Arabic 101: Latin letters flagged');
  const note = (await page.locator('.type-text .notice').textContent()) ?? '';
  check(note.includes('a b') && !note.includes('س'), `only the missing letters are named (${note})`);
  check(await page.locator('.type-text button[type=submit]').isDisabled(), 'and it cannot be sent');
  await page.evaluate(() => (location.hash = '#/'));
  await pageApi(page, 'PUT', '/api/settings', { layoutUsb: 'us' });
  console.log('  ✓ settings flow passed');
  await ctx.close();
}

// ---------- Apps and agents (SPEC §17): a token made with a press arms typing, never reads; revoked → 401 ----------

async function tokensFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`tokens ${tag || '(phone, ar, light)'}`);
  await unlockUi(page);
  const github = (await pageApi(page, 'GET', '/api/entries')).body.entries.find((e) => e.title === 'GitHub');
  await settingsRow(page, 'device', L(opts, 'Apps and agents', 'التطبيقات والوكلاء'));
  await page.locator('.sheet button', { hasText: L(opts, 'New access token', 'رمز وصول جديد') }).click();
  await page.locator('.tokens-new input:not([type=checkbox])').first().fill('Claude');
  const create = page.locator('.tokens-new button', { hasText: L(opts, 'Create token', 'أنشئ الرمز') });
  check(await create.isDisabled(), 'no account picked yet: cannot create');
  await page.locator('.pick-row', { hasText: 'GitHub' }).click();
  await shot(page, `tokens-new${tag}`);
  await create.click();
  await page.locator('.ready-ready').waitFor();
  check((await button(base)) === 'approved token_create', 'the press approves creating the token');
  const shown = page.locator('[data-testid=access-token]');
  await shown.waitFor({ timeout: 8000 });
  const token = ((await shown.textContent()) ?? '').trim();
  check(/^keyra_[a-z2-7]{32}$/.test(token), `token shown once (${token.length} chars)`);
  await shot(page, `tokens-created${tag}`);
  await page.locator('.kit button', { hasText: L(opts, 'Done', 'تم') }).click();
  await page.locator('[data-testid=token-list] .trusted-row', { hasText: 'Claude' }).waitFor();
  check(!JSON.stringify((await pageApi(page, 'GET', '/api/tokens')).body).includes(token), 'the list never returns the token');

  // The agent's side: a bearer token, not the session.
  const agent = (method, path, body) =>
    fetch(`${base}/api/agent${path}`, {
      method,
      headers: { Authorization: `Bearer ${token}`, 'Content-Type': 'application/json' },
      body: body === undefined ? undefined : JSON.stringify(body),
    }).then(async (r) => ({ status: r.status, body: r.status === 204 ? null : await r.json() }));
  const list = await agent('GET', '/entries');
  check(list.status === 200 && list.body.entries.length === 1, 'scoped: one entry listed');
  check(list.body.entries[0].host === 'github.com' && !('username' in list.body.entries[0]), 'title and host only');
  const armed = await agent('POST', '/type', { id: github.id, what: 'password' });
  check(armed.status === 202 && armed.body.pending.by === 'Claude', `armed (${armed.status})`);
  check(!JSON.stringify(armed.body).includes('gh!R3d'), 'arming never returns the secret');
  check((await agent('GET', '/status')).body.state === 'armed', 'status: armed');
  // The phone shows who asked.
  await page.keyboard.press('Escape');
  await page.evaluate(() => (location.hash = '#/'));
  await page.locator('.ready-pill', { hasText: 'Claude' }).waitFor();
  await shot(page, `tokens-pill${tag}`);
  check((await button(base)) === 'typing password · GitHub', 'the press types it');
  await waitFor(async () => (await agent('GET', '/status')).body.state === 'typed', 'status: typed');

  // Revoke in Settings (no press): the token stops at once.
  await settingsRow(page, 'device', L(opts, 'Apps and agents', 'التطبيقات والوكلاء'));
  await page.locator('[data-testid=token-list] .trusted-row', { hasText: 'Claude' }).locator('.icon-btn').click();
  await page.locator('.alert .btn-danger-confirm').click();
  await page.locator('.sheet .callout.center').waitFor();
  const refused = await agent('GET', '/entries');
  check(refused.status === 401 && refused.body.error === 'invalid_token', `revoked → 401 (${refused.status})`);
  const kinds = (await pageApi(page, 'GET', '/api/activity')).body.events.map((e) => e.kind);
  for (const k of ['token_created', 'agent_listed', 'agent_armed', 'typed', 'token_revoked']) check(kinds.includes(k), `activity has ${k}`);
  await page.keyboard.press('Escape');
  console.log('  ✓ tokens flow passed');
  await ctx.close();
}

// ---------- NFC tap tags (SPEC §18): a tag's URL arms one account, the press types; revoked or replayed → refused ----------

async function tagsFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`nfc tags ${tag || '(phone, ar, light)'}`);
  await unlockUi(page);
  const github = (await pageApi(page, 'GET', '/api/entries')).body.entries.find((e) => e.title === 'GitHub');
  const sheetRow = L(opts, 'NFC tags', 'وسوم NFC');

  /** New tag in the sheet → press → the shown-once screen. */
  const createTag = async (name, kind, shotName) => {
    await page.locator('.sheet button', { hasText: L(opts, 'New tag', 'وسم جديد') }).click();
    await page.locator('.tokens-new input').first().fill(name);
    const create = page.locator('.tokens-new button', { hasText: L(opts, 'Create tag', 'أنشئ الوسم') });
    check(await create.isDisabled(), 'no account picked yet: cannot create');
    await page.locator('[data-testid=tag-entry]').selectOption(String(github.id));
    await page.locator('[data-testid=tag-what]').selectOption('password');
    if (kind === 'secure') await page.locator('.tokens-new .seg-item', { hasText: 'NTAG 424 DNA' }).click();
    if (shotName) await shot(page, shotName);
    await create.click();
    await page.locator('.ready-ready').waitFor();
    check((await button(base)) === 'approved tag_create', 'the press approves creating the tag');
    const url = page.locator('[data-testid=tag-url]');
    await url.waitFor({ timeout: 8000 });
    return ((await url.textContent()) ?? '').trim();
  };
  /** Opens a tag's URL like the phone does after a tap; → the page, once it shows a result. */
  const tap = async (path, heading) => {
    const p = await ctx.newPage();
    p.on('console', (m) => m.type() === 'error' && !/status of (401|409)/.test(m.text()) && errors.push(`[tap console] ${m.text()}`));
    await p.goto(base + path);
    await p.locator('h1', { hasText: heading }).waitFor({ timeout: 8000 });
    return p;
  };
  const press = L(opts, "Press Keyra's button", 'اضغط زرّ Keyra');
  const typed = L(opts, 'Typed', 'تمّت الكتابة');

  // Simple tag: the URL carries a secret, shown once.
  await settingsRow(page, 'device', sheetRow);
  const url = await createTag('Desk', 'simple', `tags-new${tag}`);
  const simple = /^http:\/\/keyra\.local\/t\/(\d+)\/([a-z2-7]{24})$/.exec(url);
  check(simple, `simple tag URL (${url})`);
  await shot(page, `tags-created${tag}`);
  await page.locator('.kit button', { hasText: L(opts, 'Done', 'تم') }).click();
  await page.locator('[data-testid=tag-list] .trusted-row', { hasText: 'Desk' }).waitFor();
  check(!JSON.stringify((await pageApi(page, 'GET', '/api/tags')).body).includes(simple[2]), 'the list never returns the secret');

  // A preview's GET changes nothing; the page's script arms, the press types.
  const preview = await fetch(`${base}/t/${simple[1]}/${simple[2]}`);
  check(preview.status === 200 && (await preview.text()).includes('/api/tag/tap'), 'GET serves the tap page');
  check((await (await authed(ctx, `${base}/api/state`)).json()).pending === null, 'a plain GET arms nothing');
  const t1 = await tap(`/t/${simple[1]}/${simple[2]}`, press);
  check(new URL(t1.url()).pathname === `/t/${simple[1]}`, 'the secret leaves the address bar');
  check(((await t1.locator('#acc').textContent()) ?? '').includes('GitHub'), 'the tap page names the account');
  await shot(t1, `tap-armed${tag}`);
  check((await button(base)) === 'typing password · GitHub', 'the press types it');
  await t1.locator('h1', { hasText: typed }).waitFor({ timeout: 8000 });
  await shot(t1, `tap-typed${tag}`);
  await t1.close();

  // Secure tag (NTAG 424 DNA): keys and SDM settings shown once; the mock plays the tag.
  const tmpl = await createTag('Card', 'secure');
  check(/^http:\/\/keyra\.local\/t\/\d+\?p=0{32}&m=0{16}$/.test(tmpl), `secure template (${tmpl})`);
  for (const k of ['meta', 'file']) check(/^[0-9a-f]{32}$/.test(((await page.locator(`[data-testid=tag-key-${k}]`).textContent()) ?? '').trim()), `${k} key shown`);
  check((await page.locator('[data-testid=tag-sdm] .row').count()) === 2, 'SDM offsets shown');
  await shot(page, `tags-secure${tag}`);
  await page.locator('.kit button', { hasText: L(opts, 'Done', 'تم') }).click();
  const card = (await pageApi(page, 'GET', '/api/tags')).body.tags.find((x) => x.name === 'Card');
  check(card.kind === 'secure' && card.bound === false && !('keys' in card), 'list: no keys, not bound yet');
  const sun = async () => (await (await fetch(`${base}/__mock/sun`, { method: 'POST', body: JSON.stringify({ id: card.id }) })).json()).url;
  const first = await sun();
  const t2 = await tap(first, press);
  check((await button(base)) === 'typing password · GitHub', 'the press types the secure tag');
  await t2.locator('h1', { hasText: typed }).waitFor({ timeout: 8000 });
  await t2.close();
  const t3 = await tap(first, L(opts, 'This tap was already used', 'استُخدمت هذه اللمسة من قبل'));
  await shot(t3, `tap-replayed${tag}`);
  await t3.close();
  const forged = first.replace(/m=[0-9A-F]{16}/, 'm=0000000000000000');
  (await tap(forged, L(opts, 'Unknown tag', 'وسم غير معروف'))).close();
  const bound = (await pageApi(page, 'GET', '/api/tags')).body.tags.find((x) => x.name === 'Card');
  check(bound.bound === true && bound.counter === 1, `bound at counter 1 (${bound.counter})`);

  // Revoke the simple tag (no press): its URL stops at once.
  await page.locator('[data-testid=tag-list] .trusted-row', { hasText: 'Desk' }).locator('.icon-btn').click();
  await page.locator('.alert .btn-danger-confirm').click();
  await page.locator('[data-testid=tag-list] .trusted-row', { hasText: 'Desk' }).waitFor({ state: 'detached' });
  (await tap(`/t/${simple[1]}/${simple[2]}`, L(opts, 'Unknown tag', 'وسم غير معروف'))).close();
  const kinds = (await pageApi(page, 'GET', '/api/activity')).body.events.map((e) => e.kind);
  for (const k of ['tag_created', 'tag_tapped', 'typed', 'tag_refused', 'tag_revoked']) check(kinds.includes(k), `activity has ${k}`);

  // Locked: Keyra cannot check a tag, and says so.
  await page.keyboard.press('Escape');
  const before = errors.length;
  check((await pageApi(page, 'POST', '/api/lock')).status === 204, 'locked');
  const t4 = await tap(await sun(), L(opts, 'Unlock Keyra first', 'افتح قفل Keyra أولاً'));
  await shot(t4, `tap-locked${tag}`);
  expectErrors(before, 401); // the app's own polls after the lock
  console.log('  ✓ nfc tags flow passed');
  await ctx.close();
}

// ---------- Trusted browsers (SPEC §8.2): removing this browser signs it out; it must be trusted again ----------

async function trustedFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`trusted ${tag || '(phone, ar, light)'}`);
  const trustAndUnlock = async () => {
    await page.locator('input[type=password]').fill(PASS);
    await page.locator('button[type=submit]').click();
    await page.locator('.ready-ready').waitFor();
    check((await button(base)) === 'approved trust_browser', 'button approves trust');
    await page.locator('.list-pane, .settings').first().waitFor({ timeout: 10000 }); // back where it was
  };
  await page.locator('input[type=password]').waitFor();
  await trustAndUnlock();
  await settingsRow(page, 'device', L(opts, 'Trusted browsers', 'المتصفحات الموثوقة'));
  const mine = page.locator('.trusted-row', { has: page.locator(".chip-ink") });
  await mine.waitFor();
  check((await page.locator('.trusted-row').count()) === 1, 'one trusted browser');
  const before = errors.length;
  await mine.locator('.icon-btn').click();
  await page.locator('.alert .btn-danger-confirm').click();
  // Its session ended with the trust: the app is locked and the next unlock asks for the button again.
  await page.locator('input[type=password], .locked-glyph').first().waitFor({ timeout: 8000 });
  expectErrors(before, 401);
  if (await page.locator('.locked-glyph').count()) await page.locator('button', { hasText: /^(Unlock|فتح)$/ }).click();
  await trustAndUnlock();
  await settingsRow(page, 'device', L(opts, 'Trusted browsers', 'المتصفحات الموثوقة'));
  await mine.waitFor();
  check((await page.locator('.trusted-row').count()) === 1, 'trusted again (the removed one is gone)');
  console.log('  ✓ trusted flow passed');
  await ctx.close();
}

// ---------- Loading on demand (DESIGN Appendix A): the list needs none of the lazy files; a failed one retries ----------

async function lazyFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`lazy loading ${tag || '(phone, ar, light)'}`);
  const csp = (await fetch(`${base}/`)).headers.get('content-security-policy');
  check(!csp.includes('unsafe-inline') && csp.includes("script-src 'self';"), `strict CSP for the app (${csp})`);
  const loaded = [];
  page.on('request', (r) => r.url().includes('/assets/') && loaded.push(new URL(r.url()).pathname.slice(8)));
  await unlockUi(page);
  const lazyNames = /^(Typing|Security|Device|Edit|Import|Backup|Generate|TypeText|Tokens|Tags|Recovery|Setup|Update|Activity|Health|Keyboard|HomeWifi|Passkeys|Trusted|BothSequence|jsQR|esm)-/;
  check(!loaded.some((f) => lazyNames.test(f)), `opening the vault loads no lazy screen (${loaded.join(', ')})`);

  // The first try fails (Keyra out of reach): a clear message, not a blank sheet; the retry opens it.
  let fail = true;
  await page.route(/\/assets\/Device-[^/]+\.js$/, (route) => (fail ? route.abort('connectionrefused') : route.continue()));
  const before = errors.length;
  await page.locator('nav .tab[href="#/device"]').click();
  await page.locator('.alert', { hasText: L(opts, "Couldn't open this", 'تعذّر فتح هذه الصفحة') }).waitFor();
  errors.splice(before); // the refused request itself is logged by the browser
  fail = false;
  await page.locator('.alert .btn-primary').click();
  await page.locator('.tab-page.device').first().waitFor({ timeout: 8000 });
  check((await page.locator('.alert').count()) === 0, 'the message is gone once the Device tab opened');
  console.log('  ✓ lazy loading flow passed');
  await ctx.close();
}

// ---------- Thousands of accounts (MOCK_ENTRIES): the list draws only what is on screen, search stays instant ----------

async function bigVaultFlow(base, opts) {
  const { ctx, page, tag } = await open(base, opts);
  console.log(`5000 accounts ${tag || '(phone, ar, light)'}`);
  const t0 = Date.now();
  await unlockUi(page);
  const opened = Date.now() - t0;
  const n = (await pageApi(page, 'GET', '/api/entries')).body.entries.length;
  check(n === 5000, `5000 accounts (${n})`);
  const drawn = await page.locator('.acc-row').count();
  check(drawn < 200, `only rows near the screen are drawn (${drawn})`);
  const scroller = opts.desktop ? '.list-pane' : null;
  const scrollHeight = () => page.evaluate((sel) => (sel ? document.querySelector(sel) : document.scrollingElement).scrollHeight, scroller);
  const scrollTo = (y) =>
    page.evaluate(
      ([sel, y]) => {
        const el = sel ? document.querySelector(sel) : document.scrollingElement;
        el.scrollTop = y === 'end' ? el.scrollHeight : y;
      },
      [scroller, y],
    );

  // Scrolled to the very end, the last account is there and the page height did not jump.
  const height = await scrollHeight();
  await scrollTo('end');
  await page.waitForTimeout(150);
  const last = await page.evaluate(() => {
    const lis = [...document.querySelectorAll('.letter-group:last-child li[aria-posinset]')];
    const li = lis[lis.length - 1];
    return { title: li?.querySelector('.row-title')?.textContent ?? '', pos: Number(li?.getAttribute('aria-posinset')), size: Number(li?.getAttribute('aria-setsize')) };
  });
  check(last.title && last.pos === last.size, `the last row is drawn at the end (${last.title}, ${last.pos}/${last.size})`);
  const height2 = await scrollHeight();
  check(Math.abs(height2 - height) < 2, `stable list height (${height} → ${height2})`);
  check((await page.locator('.acc-row').count()) < 200, 'still few rows drawn at the end');
  await shot(page, `big-vault-end${tag}`);
  await scrollTo(0);

  // Search: each keystroke re-ranks 5000 accounts and draws the next frame.
  const timings = [];
  for (const q of ['a', 'ب', 'zoom', 'zoom 4', 'user49', 'site123']) {
    timings.push(
      await page.evaluate(async (q) => {
        const input = document.querySelector('input[type=search]');
        const t = performance.now();
        input.value = q;
        input.dispatchEvent(new Event('input', { bubbles: true }));
        await new Promise((r) => requestAnimationFrame(() => setTimeout(r)));
        return performance.now() - t;
      }, q),
    );
  }
  await page.locator('.acc-row', { hasText: 'user123@example.com' }).first().waitFor();
  const ms = timings.map((x) => x.toFixed(0)).join('/');
  check(Math.max(...timings) < 250, `search answers within 250 ms (${ms} ms)`);
  await page.locator('input[type=search]').fill('Zoom 4');
  await page.locator('.acc-row', { hasText: 'Zoom 4' }).first().waitFor();
  check((await page.locator('.acc-row').count()) < 200, 'search results are windowed too');
  await shot(page, `big-vault-search${tag}`);

  await page.locator('input[type=search]').fill('');
  await page.locator('.acc-row').first().waitFor();
  if (opts.desktop) {
    // ↓ walks the list past the drawn rows: the selection stays drawn and on screen.
    await page.locator('.large-title').click();
    for (let i = 0; i < 40; i++) await page.keyboard.press('ArrowDown');
    await page.waitForTimeout(200);
    const sel = page.locator('.acc-row.selected');
    check((await sel.count()) === 1 && (await sel.isVisible()), 'the selected row is drawn and visible after 40 × ↓');
  } else {
    // Tab walks row to row beyond the first screen.
    await page.locator('li[aria-posinset="1"] .acc-row').first().focus(); // the first long section
    for (let i = 0; i < 30; i++) await page.keyboard.press('Tab');
    const focused = await page.evaluate(() => document.activeElement?.closest('li')?.getAttribute('aria-posinset') ?? '');
    check(Number(focused) === 31, `Tab reaches rows that were not drawn at first (${focused})`);
  }
  console.log(`  ✓ 5000 accounts: vault open ${opened} ms, ${drawn} rows drawn, search ${ms} ms`);
  await ctx.close();
}

/** Shrinks the PNGs for the README when pngquant is on PATH (they are committed). */
function quantizeShots() {
  const files = readdirSync(SHOTS).filter((f) => f.endsWith('.png')).map((f) => SHOTS + f);
  try {
    execFileSync('pngquant', ['--quality=80-95', '--speed=1', '--strip', '--skip-if-larger', '--force', '--ext', '.png', ...files]);
  } catch (e) {
    // 98 = a file would not get smaller, 99 = it would look worse than asked (both kept as they are); ENOENT = no pngquant.
    if (e.status !== 98 && e.status !== 99 && e.code !== 'ENOENT') throw e;
    if (e.code === 'ENOENT') console.warn('pngquant not found: screenshots left unquantized');
  }
}

async function storageGuardFlow() {
  const unavailable = await startMock({ MOCK_STORAGE_ERROR: '1', MOCK_FRESH: '1' });
  const home = await startMock({ MOCK_VIA: 'home', MOCK_FRESH: '1' });
  for (const [base, status, error] of [[home, 403, 'setup_ap_only'], [unavailable, 503, 'storage']]) {
    const setup = await fetch(base + '/api/setup', {
      method: 'POST', headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ passphrase: PASS, wifiPassword: 'temporary-fixture' }),
    });
    check(setup.status === status && (await setup.json()).error === error, 'setup guard ' + error);
  }
  const state = await (await fetch(home + '/api/state')).json();
  check(state.device.mac === '' && !state.net.ap.ssid && !state.net.home, 'anonymous home state is redacted');
  for (const lang of ['ar', 'en']) {
    const { ctx, page } = await open(unavailable, { lang });
    await page.locator('main [role=alert]').waitFor({ timeout: 5000 });
    check(await page.locator('.welcome, input[type=password]').count() === 0, 'unreadable vault is never offered setup');
    if (lang === 'en') {
      // The way out (SPEC §5): erase it, with the same press as any factory reset.
      await page.getByRole('button', { name: 'Erase Keyra and reset…' }).click();
      await page.getByRole('button', { name: 'Erase and start over' }).click();
      await page.getByText('Press the button to confirm').first().waitFor({ timeout: 5000 });
      check((await (await fetch(unavailable + '/api/state')).json()).storageReady === false, 'nothing is erased before the press');
      await button(unavailable);
      await page.locator('.welcome').waitFor({ timeout: 10000 });
    }
    await ctx.close();
  }
  console.log('  ✓ storage and setup guards passed');
}

// ---------- Screens that close early, answers that come late or never (audit January 2027) ----------

const csvFile = (page, buffer) => page.locator('input[type=file]').setInputFiles({ name: 'passwords.csv', mimeType: 'text/csv', buffer });

/** Each case: [name, run(page, ctx, base), open options]; its own browser context and its own mock. */
const EDGE_CASES = [
  ['a request that outlives its screen is withdrawn', async (page, ctx, base) => {
    await page.route('**/api/factory-reset', async (r) => {
      await new Promise((done) => setTimeout(done, 800));
      await r.continue();
    });
    await goTo(page, '/device/erase');
    await page.locator('.alert .btn-danger-confirm').click();
    await page.waitForTimeout(200);
    const sent = page.waitForResponse('**/api/factory-reset');
    await page.goBack();
    await sent;
    await waitFor(async () => !(await presence(ctx, base)).awaiting, 'the erase nobody sees any more is withdrawn');
    check((await button(base)).startsWith('nothing to do'), 'a press erases nothing');
  }],
  ['the result of an older request never ends a newer one', async (page, ctx, base) => {
    await goTo(page, '/device/erase');
    await page.locator('.alert .btn-danger-confirm').click();
    await page.locator('.ready-ready').waitFor();
    await page.reload(); // still armed on Keyra; asking again replaces it
    await page.locator('.alert .btn-danger-confirm').click();
    await page.waitForTimeout(2500);
    check((await presence(ctx, base)).awaiting && (await page.locator('.ready-ready').isVisible()), 'the screen shows what Keyra waits for');
    await page.locator('.ready .btn-ghost').click();
    await waitFor(async () => !(await presence(ctx, base)).awaiting, 'cancelled from the screen');
  }],
  ['typing that replaced an earlier request ends as typed', async (page, _ctx, base) => {
    await row(page, 'Netflix').click();
    await page.locator('.act-both').click();
    await page.locator('.ready-ready').waitFor();
    await page.keyboard.press('Escape');
    await page.locator('.layer .sheet').waitFor({ state: 'detached' });
    await row(page, 'Spotify').click();
    await page.locator('.act-both').click();
    await page.locator('.ready-ready').waitFor();
    // Press just before a poll, so that poll sees Keyra typing.
    await page.waitForResponse('**/api/state*');
    await page.waitForTimeout(850);
    check((await button(base)) === 'typing both · Spotify', 'types the second account');
    await page.locator('.ready-typed').waitFor({ timeout: 5000 });
  }],
  ['↓ reaches every account', async (page) => {
    const n = (await pageApi(page, 'GET', '/api/entries')).body.entries.length;
    await page.locator('.large-title').click();
    const seen = new Set();
    for (let i = 0; i < n + 5; i++) {
      await page.keyboard.press('ArrowDown');
      await page.waitForTimeout(120); // the list follows the route
      seen.add(await page.evaluate(() => location.hash));
    }
    check(seen.size === n, `↓ visited ${seen.size} of ${n} accounts`);
  }, { desktop: true }],
  ['closing "Choose a network" shows Home Wi-Fi again', async (page) => {
    await goTo(page, '/device/home');
    await page.getByRole('switch', { name: /Use home Wi.Fi/ }).click();
    await page.locator('.picker').waitFor();
    await page.locator('.sheet-end .icon-btn').click();
    await page.locator('.home-wifi').waitFor();
    await page.waitForTimeout(600);
    const box = await page.locator('.sheet').boundingBox();
    check((await page.locator('.closing').count()) === 0 && box.y < 800, 'the sheet is on screen');
    await page.keyboard.press('Escape');
    await page.locator('.layer .sheet').waitFor({ state: 'detached' });
  }],
  ['a CSV that is not UTF-8 is refused, not imported with damaged passwords', async (page) => {
    await goTo(page, '/import');
    await page.locator('.source-card').nth(1).click();
    await csvFile(page, Buffer.from('name,url,username,password,note\nCafé,https://cafe.example,rene,pêche-42,\n', 'latin1'));
    await page.locator('.import .notice, .import .summary').waitFor();
    check(/UTF-8/.test(await page.locator('.import').innerText()), `answer to a Windows-1252 file (${await page.locator('.import').innerText()})`);
  }],
  ['an import that stops says so, and never asks to delete the file', async (page) => {
    await goTo(page, '/import');
    await page.locator('.source-card').nth(1).click();
    let n = 0;
    await page.route('**/api/entries/import', (r) => (++n === 2 ? r.abort() : r.continue()));
    await csvFile(page, Buffer.from('name,url,username,password,note\n' + Array.from({ length: 120 }, (_, i) => `Acc ${i},https://s${i}.example,u${i},pw${i},`).join('\n')));
    await page.locator('.import .btn-primary', { hasText: 'Import 120' }).click();
    const notice = page.locator('.import .notice');
    await notice.waitFor();
    check(/stopped before the end/.test(await notice.innerText()), `result of a broken import (${await notice.innerText()})`);
  }],
  ['the QR preview counts its accounts', async (page) => {
    await goTo(page, '/import');
    await page.locator('.source-wide').click();
    await page.locator('.import input[type=file]').setInputFiles({
      name: 'export.png',
      mimeType: 'image/png',
      buffer: await qrPng(migrationUri([{ secret: Buffer.from('12345678901234567890'), name: 'Linear:me', issuer: 'Linear' }])),
    });
    await page.locator('.qr-list').waitFor();
    const found = await page.locator('.import .t2').innerText();
    check(found === 'Found 1 account', `QR preview title (${found})`);
  }],
  ['Unlock works again after the wait, whatever was typed meanwhile', async (page) => {
    await page.locator('.top-bar .icon-btn').last().click();
    await page.locator('button', { hasText: /^Unlock$/ }).click();
    await page.route('**/api/unlock', (r) => r.fulfill({ status: 401, contentType: 'application/json', body: JSON.stringify({ error: 'wrong', message: '', retryAfterMs: 1200 }) }));
    const pw = page.locator('input[type=password]');
    for (let i = 0; i < 4; i++) {
      await pw.fill('wrong');
      await page.locator('button[type=submit]').click();
      await page.locator('.field-error').waitFor();
      // A key every 40 ms until past the end of the wait: one always falls between its last two ticks.
      await pw.pressSequentially('x'.repeat(36), { delay: 40 });
      await page.waitForTimeout(900);
      check(await page.locator('button[type=submit]').isEnabled(), 'Unlock is enabled once the wait is over');
    }
  }],
  ['a reload survives a dropped first poll', async (page) => {
    let n = 0;
    await page.route('**/api/state*', (r) => (n++ === 0 ? r.abort() : r.continue()));
    await page.reload();
    await page.locator('.list-pane .acc-row').first().waitFor({ timeout: 9000 });
  }],
  ['a lock Keyra never heard of is not called a lock', async (page, _ctx, base) => {
    await page.route('**/api/**', (r) => r.abort());
    await page.locator('.top-bar .icon-btn').last().click();
    await page.locator('.locked-glyph').waitFor();
    const text = await page.locator('.unlock').innerText();
    check(/didn't answer/.test(text) && !/Vault locked|You locked/.test(text), `lock screen when Keyra is out of reach (${text})`);
    await page.unroute('**/api/**');
    await button(base, 'long');
    await page.locator('.unlock h1', { hasText: 'Vault locked' }).waitFor({ timeout: 8000 });
  }],
  ['one account never shows the password of another', async (page, _ctx, base) => {
    const id = (title) => page.locator('.acc-row', { hasText: title }).first().getAttribute('data-id');
    const [a, b] = [await id('Netflix'), await id('Spotify')];
    await goTo(page, `/a/${a}`);
    await page.waitForTimeout(200);
    await goTo(page, `/a/${b}`);
    await page.waitForTimeout(300);
    await page.setViewportSize({ width: 800, height: 900 }); // from two panes to a sheet
    await page.locator('.details .kv-row', { hasText: 'Password' }).locator('.icon-btn').first().click();
    await page.locator('.ready-ready').waitFor();
    await button(base);
    await page.locator('.details .secret').waitFor();
    await page.route(`**/api/entries/${a}`, async (r) => {
      await new Promise((done) => setTimeout(done, 1500));
      await r.continue();
    });
    await page.goBack();
    await page.locator('.acc-title', { hasText: 'Netflix' }).waitFor();
    check((await page.locator('.details .secret').count()) === 0, 'no password of the account before');
  }, { desktop: true }],
  ['a device known before is not announced as just paired', async (page, ctx, base) => {
    await page.route('**/api/ble', async (r) => {
      if (r.request().method() === 'GET') await new Promise((done) => setTimeout(done, 700));
      await r.continue();
    });
    await page.evaluate(() => (location.hash = '#/device/pair'));
    await page.reload();
    await page.locator('.ready-ready').waitFor();
    await waitFor(async () => (await presence(ctx, base)).awaiting, 'pairing armed');
    check((await button(base)) === 'approved ble_pair', 'button approves pairing');
    await page.waitForTimeout(3500);
    check((await page.locator('.ready-typed').count()) === 0 && (await page.locator('.ready-ready').isVisible()), 'still waiting for a new device');
  }],
  ['the focus goes to what asks for the press', async (page) => {
    await row(page, 'Netflix').click();
    await page.waitForTimeout(400); // the sheet has settled
    await page.locator('.act-both').focus();
    await page.keyboard.press('Enter');
    await page.locator('.ready-ready').waitFor();
    check(await page.evaluate(() => document.activeElement?.classList.contains('ready') && !!document.activeElement.getAttribute('aria-labelledby')), 'Ready has the focus');
  }],
  ['a restore Keyra could not finish does not blame the passphrase', async (page) => {
    await goTo(page, '/restore');
    await page.route('**/api/restore', (r) => r.fulfill({ status: 202, contentType: 'application/json', body: JSON.stringify({ awaiting: 'button', op: 'restore', expiresIn: 60000, cancel: 'c'.repeat(32), requestId: 'a'.repeat(32) }) }));
    await page.route('**/api/state*', async (r) => {
      const res = await r.fetch({ url: r.request().url().split('?')[0] });
      await r.fulfill({ response: res, json: { ...(await res.json()), request: { requestId: 'a'.repeat(32), kind: 'presence', state: 'failed', code: 'failed' } } });
    });
    await page.locator('.backup input[type=file]').last().setInputFiles({ name: 'b.json', mimeType: 'application/json', buffer: Buffer.from('{}') });
    await page.locator('.backup input[type=password]').last().fill('backup passphrase 2026');
    await page.locator('.backup button', { hasText: /^Restore$/ }).last().click();
    await page.locator('.toast', { hasText: "couldn't finish the restore" }).waitFor();
    check((await page.getByText('Wrong passphrase').count()) === 0, 'the passphrase is not blamed');
  }],
  ['deleting an account is not "deleted itself after its last use"', async (page, _ctx, base) => {
    const id = await row(page, 'Netflix').getAttribute('data-id');
    await pageApi(page, 'PUT', `/api/entries/${id}`, { burnAfter: 2 });
    await page.reload();
    await row(page, 'Netflix').click();
    await page.locator('.acc-tools .icon-btn').last().click();
    await page.locator('.ready-ready').waitFor();
    await button(base);
    await page.locator('.delete-btn').click();
    await page.locator('.alert .btn-danger-confirm').click();
    await page.locator('.ready-ready').waitFor();
    await button(base);
    await page.locator('.edit-form').waitFor({ state: 'detached' });
    await page.waitForTimeout(600);
    check((await page.locator('.toast').textContent()) === 'Deleted', `toast after a deletion (${await page.locator('.toast').textContent()})`);
  }, { desktop: true }],
  ['a star that fails because Keyra locked says only that', async (page) => {
    await row(page, 'Netflix').click();
    await page.locator('.star-btn').waitFor();
    // The star, not a poll, meets the lock.
    await page.route('**/api/entries/*', (r) => (r.request().method() === 'PUT' ? r.fulfill({ status: 401, contentType: 'application/json', body: '{"error":"locked","message":"Vault is locked"}' }) : r.continue()));
    await page.locator('.star-btn').click();
    await page.locator('.locked-glyph').waitFor();
    check((await page.locator('.toast').count()) === 0, 'no "couldn\'t save" over the lock screen');
  }],
];

async function edgeFlow() {
  console.log('edge cases -en');
  for (const [name, run, opts = {}] of EDGE_CASES) {
    const base = await startMock();
    const before = errors.length;
    const { ctx, page } = await open(base, { ...opts, lang: 'en' });
    await unlockUi(page);
    await run(page, ctx, base).catch((e) => {
      throw new Error(`${name}: ${e.message}`);
    });
    // Requests are refused and dropped here on purpose; only a script error still counts.
    for (let i = errors.length - 1; i >= before; i--) if (errors[i].includes('Failed to load resource')) errors.splice(i, 1);
    console.log(`  ✓ ${name}`);
    await ctx.close();
  }
}

// SPEC §6.1: one account cannot be read. The others work, the owner is told, and no backup passes for whole.
async function damageFlow() {
  for (const lang of ['ar', 'en']) {
    const base = await startMock({ MOCK_DAMAGED: '1', MOCK_BACKUP_DAYS: '100' });
    const opts = { lang };
    const { ctx, page, tag } = await open(base, opts);
    const before = errors.length;
    await unlockUi(page);
    const notice = page.locator('.list-pane .notice-err');
    await notice.waitFor({ timeout: 8000 });
    check((await notice.textContent()).includes(L(opts, "1 account can't be read", 'حساب واحد')), 'the damage is named');
    check((await page.locator('.acc-row').count()) > 3, 'the other accounts are there');
    check(!('damaged' in (await (await fetch(base + '/api/state')).json())), 'nothing about it without a session');
    await shot(page, `damaged${tag}`);

    await goTo(page, '/backup');
    await page.locator('.backup input[type=password]').first().fill('backup passphrase 2026');
    await page.locator('.backup .btn-primary').first().click();
    const ask = page.locator('[role=alertdialog]');
    await ask.waitFor({ timeout: 5000 });
    check((await (await fetch(base + '/api/state')).json()).presence.awaiting === false, 'refused before any press');
    await shot(page, `backup-partial${tag}`);
    await ask.getByRole('button', { name: L(opts, 'Back up the rest', 'انسخ الباقي') }).click();
    const [download] = await Promise.all([
      page.waitForEvent('download'),
      page.locator('.ready-ready').waitFor().then(() => button(base)),
    ]);
    check(/^keyra-backup-partial-\d{8}\.json$/.test(download.suggestedFilename()), `named as partial (${download.suggestedFilename()})`);
    check((await pageApi(page, 'GET', '/api/settings')).body.lastBackupAt < Date.now() / 1000 - 86400, 'the backup reminder stays');

    // Too big to restore (SPEC §5): says so, and no file.
    await page.route('**/api/backup', (r) => r.fulfill({ status: 507, contentType: 'application/json', body: '{"error":"full","message":""}' }));
    await page.locator('.backup input[type=password]').first().fill('backup passphrase 2026');
    await page.locator('.backup .btn-primary').first().click();
    await page.locator('.backup .notice-err', { hasText: L(opts, 'too big', 'أكبر') }).waitFor({ timeout: 5000 });
    await shot(page, `backup-too-big${tag}`);
    expectErrors(before, 500, 507);
    await ctx.close();
  }
  console.log('  ✓ damaged account passed');
}

// ---------- run ----------

const t0 = Date.now();
try {
  browser = await chromium.launch();
  await storageGuardFlow();
  await damageFlow();
  const seeded = await startMock();
  const fresh1 = await startMock({ MOCK_FRESH: '1' });
  const fresh2 = await startMock({ MOCK_FRESH: '1' });
  const home = await startMock({ MOCK_VIA: 'home' });

  await firstRunFlow(fresh1, {});
  await firstRunFlow(fresh2, { desktop: true, lang: 'en', dark: true });

  for (const opts of [
    {},
    { lang: 'en' },
    { dark: true },
    { lang: 'en', dark: true },
    { desktop: true },
    { desktop: true, lang: 'en' },
    { desktop: true, dark: true },
  ]) {
    await vaultShots(seeded, opts);
  }

  await bleFlow(await startMock(), {});
  await bleFlow(await startMock(), { lang: 'en' });
  await homeFlow(home, { lang: 'en' });
  await generatorFlow(await startMock(), { lang: 'en' });
  await generatorFlow(await startMock(), {});
  await passkeysFlow(await startMock(), {});
  await passkeysFlow(await startMock(), { lang: 'en', dark: true });
  await deleteFlow(await startMock(), {});
  await deleteFlow(await startMock(), { lang: 'en', dark: true });
  await healthFlow(await startMock(), {});
  await healthFlow(await startMock(), { lang: 'en', dark: true });
  await activityFlow(await startMock(), {});
  await activityFlow(await startMock(), { lang: 'en', dark: true });
  await burnFlow(await startMock(), {});
  await burnFlow(await startMock(), { lang: 'en', dark: true });
  await notesFlow(await startMock(), {});
  await notesFlow(await startMock(), { lang: 'en', dark: true });
  await nvsFlow(await startMock({ MOCK_NVS_RESET: 'new_version', MOCK_NVS_DELAY_MS: '4000', MOCK_RECORDS: 'unsupported_format' }), {});
  await nvsFlow(await startMock({ MOCK_NVS_RESET: 'new_version', MOCK_NVS_DELAY_MS: '4000', MOCK_RECORDS: 'unsupported_format' }), { lang: 'en', dark: true });
  await sequenceFlow(await startMock(), {});
  await sequenceFlow(await startMock(), { lang: 'en', dark: true });
  await updateFlow(await startMock({ MOCK_HOME_ONLINE: '1' }), {});
  await updateFlow(await startMock({ MOCK_HOME_ONLINE: '1' }), { lang: 'en', dark: true });
  await keyboardFlow(await startMock(), {});
  await keyboardFlow(await startMock(), { lang: 'en', dark: true });
  await recoveryFlow(await startMock(), {});
  await recoveryFlow(await startMock(), { lang: 'en', dark: true });
  for (const opts of [{}, { lang: 'en', dark: true }]) {
    const files = await restoreFlow(await startMock(), opts);
    await restorePasskeysFlow(await startMock({ MOCK_FRESH: '1' }), opts, files);
  }
  await resetFlow(await startMock(), {});
  await resetFlow(await startMock(), { lang: 'en', dark: true });
  await passphraseFlow(await startMock(), {});
  await passphraseFlow(await startMock(), { lang: 'en', dark: true });
  await settingsFlow(await startMock(), {});
  await settingsFlow(await startMock(), { lang: 'en', dark: true });
  await trustedFlow(await startMock({ MOCK_VIA: 'home' }), {});
  await trustedFlow(await startMock({ MOCK_VIA: 'home' }), { lang: 'en', dark: true });
  await tokensFlow(await startMock(), {});
  await tokensFlow(await startMock(), { lang: 'en', dark: true });
  await tagsFlow(await startMock(), {});
  await tagsFlow(await startMock(), { lang: 'en', dark: true });
  await lazyFlow(await startMock(), {});
  await lazyFlow(await startMock(), { lang: 'en', dark: true, desktop: true });
  await bigVaultFlow(await startMock({ MOCK_ENTRIES: '5000' }), {});
  await bigVaultFlow(await startMock({ MOCK_ENTRIES: '5000' }), { lang: 'en', dark: true, desktop: true });
  await edgeFlow();

  quantizeShots();
  if (errors.length) {
    console.error(`\n${errors.length} browser console error(s):\n${errors.join('\n')}`);
    process.exitCode = 1;
  } else console.log(`\ne2e passed in ${((Date.now() - t0) / 1000).toFixed(0)} s`);
} catch (e) {
  console.error(e);
  process.exitCode = 1;
} finally {
  await browser?.close();
  for (const m of mocks) m.kill();
}
