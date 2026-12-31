// Local-only render. Never load ESP Web Tools, click Install, or request a serial port.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { chromium } from 'playwright';

const root = process.argv[2];
if (!root) throw Error('Pass the built site folder');
const browser = await chromium.launch();
try {
  for (const path of ['index.html', 'ar/index.html']) {
    const page = await browser.newPage();
    await page.route('**/*', (route) => route.abort());
    const html = readFileSync(join(root, path), 'utf8');
    await page.setContent(html.replace(/<script\b[^>]*>[\s\S]*?<\/script>/gi, ''));
    await page.addScriptTag({ content: readFileSync(join(root, 'assets/site.js'), 'utf8') });
    const radios = page.locator('input[name=board]');
    const ack = page.locator('[data-ack]');
    const go = page.locator('[data-install-btn]');
    const widget = page.locator('esp-web-install-button');
    assert.equal(await page.locator('input[name=board]:checked').count(), 0);
    assert(await go.isDisabled() && await ack.isDisabled());
    assert.equal(await widget.getAttribute('manifest'), null);
    if (!await page.locator('input[name=board]:enabled').count()) {
      // The preview has no firmware. Exercise the same switch using two synthetic choices.
      await radios.evaluateAll((nodes) => nodes.slice(0, 2).forEach((node) => { node.disabled = false; }));
    }
    const choices = page.locator('input[name=board]:enabled');
    await choices.first().check();
    assert(await go.isDisabled());
    await ack.check();
    assert(await go.isEnabled());
    assert.equal(await widget.getAttribute('manifest'), await choices.first().getAttribute('data-manifest'));
    await choices.nth(1).check();
    assert(!await ack.isChecked() && await go.isDisabled());
    await page.evaluate(() => window.dispatchEvent(new Event('pageshow')));
    assert(await ack.isDisabled() && await go.isDisabled());
    assert.equal(await widget.getAttribute('manifest'), null);
    await page.close();
    console.log(path, 'explicit board choice and acknowledgement verified');
  }
} finally {
  await browser.close();
}
