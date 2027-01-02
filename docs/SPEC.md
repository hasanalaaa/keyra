# Keyra — Product & Engineering Spec (v1)

Keyra is a pocket hardware password vault built on an ESP32-S3 board. It stores
accounts encrypted on the device, is managed from any phone/laptop browser over
the device's own Wi-Fi, and **types** credentials into the focused field of the
computer it is plugged into (USB HID keyboard) after a physical press of its
button.

This document is the contract between the firmware, the web app and the docs.
Change it deliberately; every agent builds against it.

---

## 1. The experience (what "done" feels like)

1. Plug Keyra into a computer (USB). It appears as a keyboard.
2. On the phone, join Wi-Fi **Keyra-XXXX** (first time: password `keyra1234`).
   The phone joins like any normal network. **No captive-portal sheet pops up.**
3. Open **http://keyra.local** (or `http://192.168.4.1`). First visit offers
   "Add to Home Screen" so next time it is one tap, full-screen, like an app.
4. First run: a 3-step onboarding — choose a master passphrase → choose a new
   Wi-Fi password → **press the button on Keyra** to prove you hold it. Done.
5. Daily use:
   - Unlock with the master passphrase (stays unlocked until idle auto-lock).
   - Search/scroll the account list (favorites and recently used on top).
   - Tap an account → three big actions: **Username**, **Password**, **Both**
     (and **Code** if it has 2FA).
   - The screen says "Ready — click the login field on your computer and press
     Keyra's button". Keyra's LED pulses blue.
   - Press the button → Keyra types it. LED flashes green; the phone shows
     "Typed ✓".
   - On the phone itself, every field also has a **Copy** button.
6. Long-press the button (≥1.5 s) at any time: cancels a ready action; when
   nothing is pending it locks the vault.

Design bar: as effortless as Apple Passwords; visually a top-tier 2026 product.
Arabic (RTL) and English, auto-detected, switchable.

## 2. Hardware

- Target: ESP32-S3 DevKitC-1 class boards with **≥ 8 MB flash**. PSRAM optional
  (use it when present; never require it). Reference board: N16R8.
- Button: **GPIO0 (BOOT)**, active-low, internal pull-up. Never hold a restart
  while GPIO0 is low (it would latch download mode): any software restart waits
  for GPIO0 high first. Other boards set `KEYRA_BUTTON_GPIO` and
  `KEYRA_BUTTON_ACTIVE_LOW`; when the button is not GPIO0 there is nothing to
  wait for.
- LED: onboard WS2812 RGB. GPIO configurable via Kconfig `KEYRA_LED_GPIO`
  (default **38**, DevKitC-1 v1.1; v1.0 uses 48). Other boards may choose a
  single plain LED (`KEYRA_LED_PLAIN`, optionally `KEYRA_LED_ACTIVE_LOW`: each
  state becomes on, off or a blink in the RGB pattern's rhythm) or none, and
  `KEYRA_LED_POWER_GPIO` for a board that gates the LED's supply.
- Boards: one profile per board, `firmware/boards/<id>.defaults` (layered on
  the release profile) listed in `firmware/boards/boards.json`; the profile sets
  `KEYRA_BOARD_ID` (default `devkitc1`), which picks the update asset (§14).
  Matrix and pin sources: docs/HARDWARE.md.
- USB: native USB-OTG port (GPIO19/20) runs TinyUSB.

## 3. Repository layout

```
Keyra/
  firmware/                 ESP-IDF 6.0.x project (C++17)
    CMakeLists.txt  sdkconfig.defaults  sdkconfig.release  partitions.csv
    main/                   app_main + wiring only
    components/
      keyra_vault/          crypto, encrypted storage, TOTP, backup (+ host tests)
      keyra_hid/            TinyUSB HID keyboard + FIDO interface + dev CDC, typing engine over USB or Bluetooth (+ host tests for keymap)
      keyra_ble/            Bluetooth LE keyboard (NimBLE, HID over GATT), pairing window, bonds (§8.1)
      keyra_io/             button (GPIO0) + RGB LED status
      keyra_net/            SoftAP, home Wi-Fi station, DNS, mDNS, captive-probe answers
      keyra_api/            HTTP server, REST API, sessions, pending-action state machine, static web assets
      keyra_fido/           USB FIDO2/U2F security key (CTAPHID, CTAP2, passkeys; §11)
    test/host/              host test runner (CMake + ctest, plain C++)
  web/                      Vite + Preact + TypeScript single-page app
    mock/                   Node mock of the device API (for UI dev, screenshots, e2e)
  android/                  Keyra for Android: access-token client with autofill (§17)
  extension/                Keyra Companion: browser extension, Manifest V3 (§9.4)
  tools/                    devctl.py (flash/reset/log over native USB), fido_harness.py,
                            keyra-mcp/ (MCP server for AI agents, §17), release.sh and
                            sign_release.sh (§14), ci_local.sh
  docs/                     SPEC.md, DESIGN.md, HARDWARE.md, FIDO.md, IMAGE_PROMPTS.md,
                            research/ (design notes: TOKENS, NFC-TAGS, HOST-MATCH,
                            PASSKEY-BACKUP, ROADMAP, ...), images/
  README.md  README.ar.md  SECURITY.md  CHANGELOG.md  CONTRIBUTING.md  LICENSE  .github/
```

Build: `web` builds to a gzipped `index.html` and `assets.pack` (its hashed
scripts, stylesheet and font, gzipped where that helps) plus icons/manifest,
which the firmware embeds (`EMBED_FILES`) from `firmware/components/keyra_api/www/`.
Byte budget (DESIGN Appendix A): ≤ 130 KB gzip to open the vault list, ≤ 400 KB in all.
The committed `www/` contains the latest built assets so the firmware builds
without Node.

## 4. Firmware architecture

Single ESP-IDF app, FreeRTOS tasks:
- `httpd` (esp_http_server task) — API + static files.
- `keyra_io` task — debounced button events (queue, each stamped with the
  time it was recognised) + LED animations. A press older than the item now
  waiting for the button, or than the end of the last commit, does nothing:
  it waited in the queue while the actions task was busy (a restore runs
  seconds of PBKDF2 there) and must not approve what was armed after it.
- `dns` task — tiny UDP DNS responder.
- Typing runs in a dedicated `type` task so HTTP stays responsive.

State ownership: the **pending action** lives in `keyra_api/actions` (one at a
time, mutex-protected). Button events are consumed only there.

### 4.1 Component interfaces (C++, namespace `keyra`)

```cpp
// keyra_vault/include/keyra/vault.hpp
namespace keyra::vault {
struct Entry {
  uint32_t id;                 // random non-zero, stable
  std::string title, url, username, password, totp /*otpauth URI or base32*/, notes;
  bool favorite;
  int64_t created, updated, lastUsed;   // unix seconds (0 = unknown)
};
enum class Status { Ok, NotInitialized, AlreadyInitialized, Locked, WrongPassphrase,
                    RateLimited, NotFound, Invalid, Full, StorageError, Corrupt };
Status init();                                   // mount storage, load meta
bool   initialized();
bool   unlocked();
Status setup(const std::string& passphrase);     // creates meta + empty vault, leaves it unlocked
Status unlock(const std::string& passphrase, uint32_t* retryAfterMs, bool trusted = false);  // trusted: §6
void   lock();                                   // wipes keys + decrypted entries
Status list(std::vector<Entry>& out);            // passwords/totp included; callers strip
Status get(uint32_t id, Entry& out);
Status put(Entry& e);                            // id==0 → create (assigns id); else update
Status remove(uint32_t id);
Status touch(uint32_t id, int64_t now);          // lastUsed
Status changePassphrase(const std::string& cur, const std::string& next);
Status exportBackup(const std::string& backupPass, std::string& outJson);
Status importBackup(const std::string& backupPass, const std::string& json, bool replace,
                    size_t* added, size_t* updated);
Status factoryReset();                           // erases everything vault-related
}
namespace keyra::totp {
bool code(const std::string& secretOrUri, int64_t unixTime, char out[11], int* period, int* remaining);
}
```

```cpp
// keyra_hid/include/keyra/hid.hpp
namespace keyra::hid {
enum class Result { Ok, NotMounted, Busy, Unsupported /*char not on US layout*/, Failed };
struct Options { uint16_t keyDelayMs = 12; };
void   init(bool devCdc);        // devCdc: composite HID+CDC with 1200-baud → ROM download hook + log mirror
bool   mounted();                // host enumerated & not suspended
bool   capsLock();               // from host LED report
Result typeText(const char* text, const Options&);   // handles CapsLock (toggle off/restore), always releases keys
Result tapKey(uint8_t hidKeycode, const Options&);   // e.g. KEY_TAB, KEY_ENTER
bool   typeable(const char* text);                   // printable US-ASCII only
}
```

```cpp
// keyra_io/include/keyra/io.hpp
namespace keyra::io {
enum class Button { Short, Long };
enum class Led { Off, Locked, Idle, Pending, Typing, Success, Error, AwaitPresence, Setup, Pairing, Fido };
void init();                                   // LED + button task
bool nextButton(Button& out, int64_t& atMs, TickType_t wait); // event queue; atMs: when it was made (§5)
void led(Led state);
bool bootPinHigh();                            // for safe restarts (true when GPIO0 is not the button)
}
```

```cpp
// keyra_net/include/keyra/net.hpp
namespace keyra::net {
struct Config { std::string ssid, password; uint8_t channel = 6; };
esp_err_t start(const Config&);    // single clean AP bring-up (config set before start), DNS, mDNS keyra.local
esp_err_t reconfigure(const Config&);
int stations();
}
```

## 5. HTTP API (JSON, all under `/api`)

Conventions
- Requests/responses `application/json; charset=utf-8`. Errors: `{"error":"<code>","message":"<english>"}` with a proper HTTP status.
- Session: `POST /api/unlock` sets cookie `ks=<token>; HttpOnly; SameSite=Strict; Path=/`
  and returns `{"csrf":"…"}`. Every non-GET request except `/api/unlock`,
  `/api/setup` and `/api/factory-reset` on a locked vault must send header
  `X-Keyra-CSRF: <csrf>`. Missing/invalid → 403 `csrf`.
- Locked vault or missing session on a protected route → 401 `locked`.
- Clock: clients send `X-Keyra-Time: <unix ms>` on every request; the device
  adopts it if it has no time or drifts > 5 s (device has no RTC), but only
  from a request with a live session, from `POST /api/setup` while the vault
  is not set up yet, and from
  `POST /api/unlock` / `/api/unlock/recovery` once the passphrase or key was
  right (before the unlock is logged). Requests without a session, access
  tokens and tag taps never set it (`routes.cpp` `adoptsClientClock`).
  Setup and unlock are the trusted moments: they may move the clock any
  distance. Once the clock is valid, a session request may only correct it
  within ±5 minutes of the *trusted time* — the time the last setup, unlock,
  SNTP sync or first setting gave, run forward on the monotonic clock
  (`clock.cpp` `Trust`). It is measured from that, never from what an earlier
  session request set, so repeated requests cannot walk the clock to harvest
  future 2FA codes (`/totp`, §12.5a) or shift activity-log times; at most the
  codes of the next 5 minutes can be had.
- Auto-lock idle time: a session request counts as the user being there,
  except what the web app also sends on its own — `GET /api/entries` (refreshed
  when its tab comes back and after an action), `GET /api/entries/{id}/totp`
  (every 30 s while a code is shown) and `GET /api/ble` (polled while pairing)
  (`routes.cpp` `countsAsActivity`). `GET /api/state` needs no session and
  never counts; nor do access tokens (§17) and tag taps (§18). A button press
  counts.
- Unattended limit: whatever the sessions send, the vault locks 12 hours after
  the last button press or unlock (`sessions.hpp` `kMaxUnattendedMs`), logged
  as an idle lock. Requests cannot prove a person; a press or the passphrase can.
- Max 4 concurrent sessions; `lock` (or auto-lock) ends all.
- Request bodies > 64 KiB → 413 `too_large` (import uses batches); > 8 KiB on
  routes that need no session (setup, unlock, tag taps, presence cancel).
  Exception: `/api/restore` accepts up to 8 MiB. Without PSRAM a large file can
  still run out of memory.
- Other error codes: 405 `method_not_allowed`; 409 `busy` (setup/factory reset
  while another item awaits the button); 409 `superseded` (a cancel by
  `requestId` for a request a newer one had replaced, §12.6a); 503 `busy`
  (worker queue full); 507 `full`; 403 `csrf` also when `Origin` is foreign.
- Every answer that starts a wait for the button (202) carries `requestId`
  (§12.6a).

| Method & path | Auth | Body → Response |
|---|---|---|
| GET `/api/state` | none | `{device:{name,version,model,mac,board}` (`board`: the `KEYRA_BOARD_ID`, §2)`, initialized, unlocked, maxEntries` (§6.1)`, session:bool, autoLockMin, host:{usb, ble, capsLock, output, bleTarget, connecting, usbOs?}` (§8.1, §10.5; `usbOs` with a session only)`, pending:Pending\|null, last:Result\|null, presence:{awaiting:bool, op:string\|null, expiresIn:ms, result:{op, ok:bool, code:"done"\|"failed"\|"expired"\|"cancelled", at:ms_ago}\|null}, net?` (§8.2)`, timeValid:bool, graceMs` (always 0 since 0.5, §12.5b)`, update?` (§14, session only)`, nvsReset?` (below)`, request?` (§12.6a: only with `?requestId=`)`}` — polled ~1 s while something is pending, else ~5 s |
| POST `/api/setup` | none, only if !initialized | `{passphrase, wifiPassword, deviceName?}` → 202 `{awaiting:"button", expiresIn}`; completes when the button is pressed (watch `state.presence` / `state.initialized`). passphrase 10–128 chars; wifiPassword 8–63 printable ASCII and ≠ `keyra1234`. The client then calls unlock. AP restarts with the new password ~3 s after commit. |
| POST `/api/unlock` | none | `{passphrase}` → 200 `{csrf, failedAttempts, nvsReset?}` (§15, below) / 401 `{error:"wrong", retryAfterMs}` / 429 `{error:"rate_limited", retryAfterMs}` / 202 trust the browser first (§8.2) |
| POST `/api/lock` | session | → 204 |
| GET `/api/entries` | session | → `{entries:[{id,title,url,username,favorite,hasPassword,hasTotp,hasSequence,updated,lastUsed,burnAfter}], damaged?:{files, accounts?}}` (no secrets; `damaged`: accounts missing from the list because their stored data is damaged, §6.1; `accounts` left out when their number cannot be told) |
| GET `/api/entries/{id}` | session | → the entry with `hasPassword`, `hasTotp`, `hasSequence`, `hasNotes`; `password`, `totp`, `notes`, old passwords and `sequence` only when `revealed` (only with `protectReveal` off, §12.3) |
| POST `/api/entries/{id}/reveal` | session | → 200 the revealed entry, or 202 press first, then the same call once more (§12.3, §12.5b); 409 `entry_changed` when the account was edited between the request and the call that uses the press |
| POST `/api/entries` | session | entry (no id) → 201 `{id}` |
| PUT `/api/entries/{id}` | session | partial entry → 200 `{id}`, or at once 500 `corrupt` with nothing changed for an account stored beside damaged data (§6.1; DELETE too). With `protectReveal` on, a body with `password` (whatever its value) also needs what a reveal needs: this session was shown this version of the account (a used `…/reveal` press), or else 202 `{awaiting:"button", op:"reveal", …}` and the same PUT once more after the press; 409 `entry_changed` as for reveal. Otherwise the vault's history would tell a session whether a guessed password was right (§9.3) |
| DELETE `/api/entries/{id}` | session | → 202 `{awaiting:"button", op:"delete_entry", expiresIn, cancel}` (404 if unknown, 409 `busy` §12.5a); the press removes it (only if still unlocked and still there, else `failed`) |
| POST `/api/entries/import` | session | `{entries:[…≤50]}` → `{added, skipped}`. Each account in the vault stands for at most one row with the same title, username and url, the surest first (same contents, then a password it has or had, then the name alone); that row is skipped, as is one that repeats an earlier row in everything. The others are added: rows that only look alike are different accounts. The comparison is per request, so a client sends look-alike rows together |
| GET `/api/entries/{id}/totp` | session | → `{code, period, remaining}` / 409 `no_time` / 404 |
| POST `/api/type` | session | `{id, what:"username"\|"password"\|"both"\|"totp"\|"sequence", submit?, target?, switchLang?}`, `{text, repeat?, separator?}` (§9.2), `{test:true}` or `{probe:true}` (§10.3) → 202 `{pending, requestId}`; replaces this session's own pending item, 409 `busy` while another session's waits (§12.5a). An entry action types the version of the account it was armed for: edited before the press (by anyone), it types nothing and ends `entry_changed` |
| POST `/api/type/cancel` | session | optional `{requestId}` (§12.6a; no body as before) → 204 when it withdrew this session's own waiting action or one an access token or tap tag armed — with `requestId` only that very action; 409 `superseded` when that request had been replaced by a newer one; 409 `not_cancelled` otherwise (another session's action stays armed) |
| GET `/api/settings` | session | → `{deviceName, wifiSsid, autoLockMin, keyDelayMs, bothSeparator:"tab"\|"enter", submitAfterBoth:bool, ledBrightness, bleEnabled, output, bleConnect, protectReveal, passkeysInBackup, lockOnUsb, lockOnBle, lastBackupAt, homeWifi:{enabled, ssid}, apMode, osUsb, layoutUsb, layoutBle, bothSequence}` |
| PUT `/api/settings` | session | partial of the above (+ optional `wifiPassword`; `homeWifi` goes through `/api/wifi/home`, `lastBackupAt` is set by backups) → 200 settings. Changing `wifiSsid`, sending `wifiPassword` (also the current one: the answer never says whether a guess was right), turning `protectReveal` off or `passkeysInBackup` on (op `passkeys_backup_on`), requires presence → 202 `{awaiting:"button"}` |
| POST `/api/passphrase` | session | `{current, next}` → 204 / 401 `{error:"wrong", retryAfterMs}` / 429 `rate_limited` |
| POST `/api/backup` | session | `{passphrase, partial?}` (≥12 chars) → 200 `application/json` attachment `keyra-backup-YYYYMMDD.json` (format v3; carries the passkeys when the `passkeysInBackup` setting is on, §11). Refused before the press and before any of the file: 500 `corrupt` while a damaged account (§6.1) or passkey would be missing from it, unless `partial:true` accepts that (then `keyra-backup-partial-YYYYMMDD.json`, and `lastBackupAt` stays); 507 `full` when it would not fit a restore request (8 MiB, 16 KiB of it kept for the rest of the request) |
| POST `/api/restore` | session | `{passphrase, backup:<object>, mode:"merge"\|"replace"}` → 202 `{awaiting:"button", op:"restore", …}`: both modes are committed by the press (a merge can overwrite accounts and add passkey keys and records); 409 `passkeys_full` when the passkeys would not fit (§11), 401 `wrong` / 400 `invalid` at once, before the press. A merge no longer answers 200 `{added, updated, passkeys}` (it did before the October 2026 review); the activity log keeps the count |
| POST `/api/factory-reset` | none while the vault is locked (must work when the passphrase is forgotten); session + CSRF while it is unlocked (401 `session_required` otherwise) | → 202 `{awaiting:"button"}`; on button press: wipe vault + settings, restart into setup. One armed without a session is withdrawn (`cancelled`) by the next right passphrase or recovery key, and never wipes an unlocked vault |

`Pending` = `{kind:"type", id, title, what, submit, expiresIn, target, preview?, part?, parts?}` (expires after
**60 s**; `preview`/`part`/`parts` for sequences, §10.4). `Result` = `{ok:bool, code:"typed"|"cancelled"|"expired"|"no_usb"|"no_host"|"host_changed"|"unsupported_char"|"entry_changed"|"failed", at:ms_ago, title?, what?}`
`presence.by` (session only) = the name of the access token whose request waits (§17).
(`entry_changed`: the account was edited after the action was armed — the
vault keeps a revision of each entry in RAM only, nothing stored — so the
press typed nothing; for a sequence, at whichever part it noticed).

Routes added after v1.0, described in their sections: `/api/ble`, `/api/ble/pair`,
`/api/ble/bonds/{addr}` (§8.1); `/api/wifi/scan`, `/api/wifi/home`,
`/api/trusted[/{id}]` (§8.2); `/api/generate` (§9.1); `/api/keyboard` (§10.1);
`/api/fido[/{id}]` (§11); `/api/recovery`, `/api/unlock/recovery`,
`/api/presence/cancel` (§12); `/api/health`, `/api/health/reveal`, `/api/health/rotate` (§13);
`/api/update`, `/api/update/check|download|apply` (§14); `/api/activity` (§15);
`/api/tokens[/{id}]`, `/api/agent/…` (§17); `/api/tags[/{id}]`, `/api/tag/tap|status`
and the page `GET /t/…` (§18).

`GET /api/state` with a session also carries:
- `device.tempC`: the chip's temperature in whole °C, from the ESP32-S3's own
  sensor (within about 2 °C; absent when it gives no reading). The chip, not the
  room or the case.
- `presence.by`: the name of the access token whose request waits (§17).

Settings storage reset (NVS, `main.cpp` `initNvs`):
- Settings, Bluetooth bonds, trusted browsers, the unlock-failure count and the
  FIDO counter's NVS copy live in the NVS partition; the vault lives in
  LittleFS. If NVS cannot be opened at boot because the partition itself is
  unusable (`ESP_ERR_NVS_NO_FREE_PAGES`, or `ESP_ERR_NVS_NEW_VERSION_FOUND`:
  written by a newer NVS format), Keyra cannot boot without erasing it, and
  does — never silently, and never touching the vault:
  - the vault assumes 14 failed unlocks (`vault::nvsErased`, the 15-minute
    delay; a higher stored count is kept) and saves that, so neither the
    erase nor a reboot shortens the delay; the right passphrase resets it;
  - the FIDO signature counter carries on from its reservation in the vault
    (§11), so it never goes back;
  - `GET /api/state` carries `nvsReset: "no_free_pages"|"new_version"` (to
    everyone, before any unlock: it explains the delay and the default Wi-Fi
    password) until an unlock logs it; that unlock's answer carries the same
    `nvsReset` once, and the activity log gets `nvs_reset` (§15). The
    `failedAttempts` it reports leaves out the 14 assumed failures.
  - What is lost and must be redone: settings (the access point is back to
    `Keyra-XXXX` / `keyra1234`), Bluetooth pairings, trusted browsers, the U2F
    attestation key (a new one is made; sign-ins are unaffected).

Vault storage unavailable (`GET /api/state` → `storageReady:false`, with
`initialized:false`): the vault's flash could not be read at boot, or what is
there is not a vault this firmware can open. Setup answers 503 `storage`.
- Nothing is erased or retried by itself. Trying again is a restart (unplug and
  plug in): it starts from the flash driver up, and the cause may have passed.
  The web app says that first, and goes on by itself when the vault opens.
- `POST /api/factory-reset` works as on a locked vault: no session, and the same
  press. It erases every place the vault could be (§6.1), also one that could
  not be read at this boot, so nothing comes back after it.
- A vault flash that no longer takes writes is not this state by itself: the
  vault opens (the unlock counter is in NVS), and accounts can be read, typed
  and backed up. Files of a write or restore that never finished are then left
  where they are.

Restore (`/api/restore`):
- The backup passphrase and the file are checked before anything changes, and
  for both modes before the press is requested (401 `wrong` / 400 invalid / 409
  `passkeys_full`); a vault that would pass its entry limit makes the press end
  `failed` (507 `full` no longer comes back at once for a merge).
- A backup's passkey `counter` must be at most 2^31 − 1 (`kMaxBackupFidoCounter`):
  a hand-made file with a counter near 2^32 would leave the restored counter
  nowhere to go and stop every passkey signing until a factory reset. Larger
  is 400 `invalid`. A real Keyra never signs that often.
- `replace` is atomic: the new entries are staged next to the old ones and
  committed by one marker file. A power cut or a write failure (storage full)
  leaves either every old entry or every restored one, never a mix; an
  interrupted commit is finished at the next boot or unlock.
- `merge` matches an entry by id (only when title, username and url agree too)
  or else by title, username and url. Each account in the vault matches at most
  one of the backup's, so accounts that are alike in all three are all kept: the
  ones left over are added, and the same backup again adds nothing. Among alike
  accounts the surest pairs are made first: the same id, then unchanged since
  the backup (`updated` and password, or the same contents), then the same `created` or a password in
  common (old ones included), then any. The copy with the newer `updated` wins,
  so an old backup never overwrites a newer local edit (a tie keeps the local
  one, and is not counted in `updated`). When the backup wins and changes the
  password, the local password goes into the entry's history (§9.3). The same
  id for a different account is added as a separate entry.

Button semantics (owned by `keyra_api/actions`):
- Short press: if a presence op is awaiting → approve it; else if a type action is pending → run it (one-shot); else no-op (LED blink).
- A short press counts from the moment the finger goes down: it answers only
  what was already waiting then, never a request that appeared while it was
  held. A long press counts when it is recognised (1.5 s), so it also cancels
  or locks whatever appeared meanwhile.
- Long press: cancel presence op / pending action; if nothing pending and unlocked → lock.
  While a FIDO request waits the first one only refuses it; another within 30 s does the above too.

Captive / connectivity (owned by `keyra_net` + static handler): answer OS probes as **online** so phones connect normally and no sheet appears:
`/hotspot-detect.html`, `/library/test/success.html` → Apple "Success" HTML; `/generate_204`, `/gen_204` → 204; `/connecttest.txt` → `Microsoft Connect Test`; `/ncsi.txt` → `Microsoft NCSI`; `/success.txt` → `success`. Requests whose `Host` is not the device (IP or `keyra.local`) get a tiny 302 to `http://keyra.local/`. DNS answers every A query with Keyra's own Wi-Fi address (192.168.4.1 unless it had to move, §8.2; AAAA → empty).

Static: `GET /` → `index.html` (gzip, `Cache-Control: no-cache`); `/assets/<name>-<hash>.js|.css|.woff2` from `assets.pack` (gzip except the font, `Cache-Control: public, max-age=31536000, immutable`: a new build gives new names, and screens other than the list load on first use); `/manifest.webmanifest`, `/icon-*.png`, `/apple-touch-icon.png` (long cache).

## 6. Security model

- Master passphrase → PBKDF2-HMAC-SHA256 (salt 16 B, iterations calibrated at
  setup to ≈1.2 s on the device, min 60 000) → KEK. A random 256-bit DEK is
  wrapped by the KEK (AES-256-GCM). Changing the passphrase re-wraps the DEK only.
- Each entry is its own sealed record, AES-256-GCM(DEK, random 96-bit IV, AAD =
  `"keyra/e/v1/" + id`): one file each in the `vault` partition, packed into
  bucket files in the 16 MB tail (§6.1). Writes are atomic (temp file + rename on LittleFS).
- Unlock attempts: failure counter persisted in NVS **before** the KDF runs;
  delay = 0 for the first 4 failures, then 2^(n-4) s capped at 15 min.
  Attempts from a trusted browser (a valid `kt` cookie, §8.2: unlock, recovery
  key, changing the passphrase) have a counter (NVS `fail_trusted`) and a delay
  of their own on the same schedule, so a stranger's guesses never delay them.
  All trusted browsers share that one. A right passphrase from anywhere resets
  both counters; from a trusted browser it leaves a delay the others are
  waiting out as it is.
- RAM: decrypted entries only while unlocked; keys and plaintext buffers are
  zeroised on lock (`mbedtls_platform_zeroize`). Auto-lock after idle
  (default 15 min, setting 1–120), and immediately on factory reset.
- Typing requires a physical button press for every action. Nothing types
  without it. Secrets never appear in logs.
- Web: CSRF header, HttpOnly SameSite=Strict cookie, strict CSP
  (`default-src 'self'; script-src 'self'; style-src 'self'; img-src 'self' data:; object-src 'none'; base-uri 'none'; frame-ancestors 'none'`:
  no inline script or style anywhere in the app; only the self-contained NFC tap page (§18) adds
  `'unsafe-inline'` to `script-src` and `style-src`), `X-Frame-Options: DENY`,
  `Referrer-Policy: no-referrer`.
- Honest limits (document in SECURITY.md): HTTP on a WPA2 link (no TLS);
  no secure element; flash encryption/secure boot are optional eFuse steps
  documented but not enabled by default.

### 6.1 Where the vault lives (8 and 16 MB boards)

Measurements and the reasoning: docs/research/CAPACITY.md.

- **8 MB boards** keep the vault in the `vault` partition, one file per entry
  (layout 1, `e/<id>.bin`), at most 1000 entries (`kMaxEntriesFiles`).
- **Boards whose flash chip reports ≥ 16 MB** (`esp_flash_get_physical_size`)
  register the upper 8 MB (0x800000–0xFFFFFF, label `vaulttail`) at run time
  with `esp_partition_register_external` and mount a second LittleFS there.
  IDF limits flash access to the size in the bootloader header (8 MB, so one
  image serves both board sizes; the bootloader never changes over the air), so
  `keyra_vault/src/esp/flash_tail.cpp` raises `esp_flash_default_chip->size` to
  16 MB first, in that one function and only on such a chip. The vault moves
  there once and then holds up to 5000 entries (`kMaxEntriesBuckets`; `GET
  /api/state` → `maxEntries`).
- **Layout 2** (the tail) keeps every file of layout 1 at the same path and
  the same format, except entries, which go into 128 bucket files:
  `b/<kk>.bin`, kk = id mod 128 as two lowercase hex digits, =
  `u8 version=1 | u32 count | count × (u32 id | u32 len | record[len])` (LE),
  each record exactly the bytes `e/<id>.bin` would hold, ids non-zero,
  ascending and in their bucket. An entry write rewrites its bucket (temp file
  + rename). A replace-restore stages whole buckets (`b/<kk>.new`) under
  the same `restore.commit` marker; finishing it removes the buckets none of
  the listed ids fall in and renames the staged ones. `vault.home` =
  `"KYRH" | u8 1 | u8 n | firmware version[n]` marks the filesystem as the
  vault in layout 2 and names the firmware that moved it; `old.erased` says
  the partition has been dealt with.
- **Damaged accounts** (both layouts). An account file, a bucket or a record in
  one that was read whole but does not authenticate or decode does not keep the
  owner out of the rest (up to 0.4.7 it failed the unlock):
  - A read, memory or crypto error is not damage: it still fails the unlock. So
    does a vault of which no account opens (`corrupt`: a wrong key or a lost
    filesystem). For that reason the last account that opens cannot be deleted
    while another is damaged, by hand or by its last use (§16).
  - The damaged file is kept byte for byte: only a replace-restore, a factory
    reset or a new setup writes, renames or removes it. In layout 2 that is the
    whole bucket: its other accounts are listed, typed and backed up, but
    changing or deleting one is refused (`corrupt`, nothing changed); moving it to
    another bucket would need a new id. One with a typing limit (§16) is not typed
    either, since the use could not be counted. New accounts get ids of other buckets
    (in layout 1, other ids).
  - It counts toward the limit: one per account, or 40 (the share of a full
    vault) for a bucket that does not say how many it holds.
  - The owner is told (`GET /api/entries` → `damaged`, §5), and a backup that
    would miss something has to be accepted (`partial`, §5). Nothing in the file
    says so: every reader of format v3 refuses members it does not know there.
  - A merge works and leaves the file alone: a lost account comes back under a
    new id, and a newer copy of one that cannot be changed comes in beside it.
    A replace clears the damage in its one commit. After a merge, a partial
    backup restored with replace keeps everything that opens.
- **The move** (`vault::migrate`, at boot in `main.cpp` before anything else
  uses the vault, only when the running image is `ESP_OTA_IMG_VALID`, so no
  rollback can return to a firmware that cannot see it). It does not start
  while the last unlock found a damaged account (NVS mark `damaged`, namespace
  `keyra_v`, u32 1, cleared by an unlock or restore that finds none): (1) list
  every file in the partition (root, `e/`, `f/`); refuse if anything is in flight; (2)
  format (erase) the tail; (3) copy every file as it is and every entry into
  its bucket, reading each back at once (one too short or of an unknown version
  ends the move here and sets `damaged`); (4) read every file back again and
  check the tail holds exactly these; (5) write `vault.home` (temp + rename):
  the single commit; (6) in the partition, write a tombstone `meta.bin`
  (`"KYR1" | 0x7f | "moved"`), erase every sector, write the tombstone again,
  then `old.erased` on the tail. Ciphertext only: no passphrase. Before (5)
  the partition is the vault and nothing in it has changed; a cut or error
  leaves it so, and the next boot starts over. What only the key can tell and no
  unlock has met moves byte for byte like the rest. After (5) the tail is the
  vault; step (6) is redone at every boot until `old.erased` exists, before
  anything writes to the tail. Stale ciphertext must not survive: the DEK never
  changes and would open entries deleted since.
- **A partition that cannot be erased** (it takes no more writes) does not keep
  the moved vault shut. It still holds a copy that looks like the vault, so
  before the tail is used NVS gets the mark `moved` (namespace `keyra_v`, u32 1,
  written only in this case, never cleared), which counts as the tombstone.
  Every boot tries step (6) again. If NVS cannot be written either, the vault
  stays closed (storage unavailable, §5) with nothing changed. A factory
  reset then erases the tail, but not that copy: it stays in the
  partition, encrypted under the old passphrase, until an erase works.
- **Choosing at boot:** the tail mounts and has `vault.home` → it is the vault.
  Otherwise, a tombstone in the partition, or `moved` in NVS, means the tail was
  lost (or a factory reset was cut short): `corrupt`, and only a factory reset
  goes on (it erases both regions and starts an empty vault in the tail).
  Otherwise the partition is the vault. A factory reset of a vault in the
  partition also erases a tail that did not mount at this boot, and starts over
  in the tail when the partition cannot be erased.
- **Going back.** The updater refuses images older than the firmware named in
  `vault.home` (`downgrade`, §14). An older firmware that boots anyway (the
  other OTA slot, if the current image became unbootable) finds only the
  tombstone and reports `corrupt`: it shows no stale vault and offers no setup
  over it; its factory reset clears only the partition, and the moved vault
  is there again once a firmware that knows the tail runs (which leaves the
  partition alone after `old.erased`). Going below the moving version on
  purpose means a restore from backup.

## 7. Builds

- `firmware`: `idf.py build` (dev profile: `sdkconfig.defaults`, HID+CDC with
  logs and the 1200-baud reboot-to-ROM hook) and
  `idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.release" build`
  (HID only, logs off). Another board adds its profile:
  `SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.release;boards/<id>.defaults"`;
  `tools/build_boards.sh` builds every profile (CI builds each, unsigned).
- Partition table (8 MB baseline, works on 16 MB):
  `nvs 0x9000 24K · otadata 8K · phy_init 4K · app0 3M · app1 3M · vault (littlefs) rest (≥1.5 MB)`.
  On a 16 MB board the upper 8 MB is not in the table; the firmware registers
  it at run time (§6.1).
- `web`: `npm run build` → `firmware/components/keyra_api/www/`.
- `firmware/test/host`: `cmake -S . -B build && cmake --build build && ctest` — vault core, TOTP, keymap, action state machine.

---

## 8. v1.1 — Bluetooth keyboard and home Wi-Fi

### 8.1 Bluetooth LE keyboard (HID over GATT)

Goal: Keyra also types into phones, tablets and computers over Bluetooth, with
the same "prepare → press the button" flow. USB stays the default.

- New component `keyra_ble` (NimBLE, peripheral only). Advertises as the device
  name with keyboard appearance (0x03C1). HID over GATT keyboard report + LED
  output report (Caps Lock handled like USB). Battery service reports 100 %.
- **Bonding is gated by the button.** Pairing mode is a presence op
  (`ble_pair`): `POST /api/ble/pair` → 202 `{awaiting:"button"}`; after the
  press the device is discoverable/pairable for 120 s (LED cyan pulse). Outside
  that window it advertises only to bonded hosts (filter accept list) and
  rejects new pairings. LE Secure Connections, bonding, "Just Works" (no
  display/keypad); max 4 bonds stored in NVS.
- **Re-pairing by a bonded host.** A bonded host asking for new keys is a new
  pairing, accepted only inside the window, **except** when its link is already
  encrypted with that bond's own keys (`onRepeatPairing` in `ble.cpp`): iOS
  renews its keys after every reconnection, and refusing it made it drop and
  reconnect forever. Holding the old keys proves it is the bonded host, so it
  may renew them without a press. The old bond is saved first and restored if
  the link ends before the renewal stores a new one (`restoreBondIfLost`). A
  host without the old keys is refused outside the window.
- **No host takes another's bond** (`policy.hpp`). Inside the window a bonded
  host without its old keys may pair again only when it connects from a private
  address that its bond's identity key resolves (phones and tablets do). One
  that connects from its plain address, which anyone in range can copy, is let
  go: forget it in the app first, then pair it. And the identity a host names
  at the end of a pairing is checked before NimBLE stores the keys under it
  (`mayTakeIdentity`): it may not be the address of any other bonded host,
  whatever its type, and a host renewing its keys must come back as itself.
  Otherwise nothing is stored, the link is ended, the other host's bond, name
  and subscriptions stay, and the window stays open. One renewal at a time.
- **Connect on demand (default).** Setting `bleConnect` `"on_demand"|"always"`.
  An iPhone/iPad hides its on-screen keyboard while any Bluetooth keyboard is
  connected, so by default Keyra neither advertises nor holds a link while idle:
  - When a type action is armed for a Bluetooth host, Keyra advertises with the
    filter accept list holding only that host until it connects (`state.host.connecting`).
  - A short press types only once the host is connected. A press made while
    it is still connecting is kept for 3 s (0.4.3+): if the host is ready by
    then, Keyra types as if pressed at that moment; otherwise the press is
    forgotten and the action stays armed. If it never connects within the 60 s
    expiry, the result is `no_host`.
  - While an action waits for its host, Keyra advertises to that host every
    20–30 ms (100–150 ms otherwise), so a phone's background scan finds it
    within about a second; once encrypted it asks for an 11.25–30 ms
    connection interval (no latency, 4 s supervision timeout).
  - After typing (any result) Keyra keeps the link ~20 s so a quick second
    action reuses it, then disconnects. Cancel, expiry, replacement and lock
    end it at once. A host that has just paired is also kept ~20 s.
  - `always`: bonded hosts may reconnect whenever they are around (accept
    list = all bonds); an action armed for one host still drops another.
  The pairing window is unaffected.
- **Pairing while a host is connected.** One host types at a time, but the
  pairing window does not wait for the linked host to leave: Keyra keeps
  advertising in a second link slot. The host that pairs there takes over —
  the linked host is let go (no auto-lock: Keyra ended it) — unless an armed
  action waits for the linked host, in which case the new bond is stored and
  the new host is let go. A bonded host that merely reconnects through the
  open window while another is linked is let go as well. The second slot
  never outlives the window.
- **Target.** Each type action picks its host when armed: `POST /api/type`
  takes optional `target: "usb" | "<bond addr>"`. Without it, from setting
  `output` `"auto"|"usb"|"ble"`: `usb` = USB (even unplugged → `no_usb`);
  `ble` = the most recently used bond (the connected one first); `auto` = USB
  when mounted, else as `ble`. Every part of the action (both, submit) goes to
  that host. The typing engine, keymap, Caps Lock wrap and "always release"
  guarantees are shared by both transports.
- Settings: `bleEnabled` (default true), `output` (default `"auto"`),
  `bleConnect` (default `"on_demand"`).
- API (session):
  - `GET /api/ble` → `{enabled, pairing:{active:bool, expiresIn:ms}, connected:{addr, name}|null, bonds:[{addr, name, lastSeen}]}`
  - `POST /api/ble/pair` → 202 (presence op `ble_pair`); refused up front with
    409 `ble_disabled` (Bluetooth off), 409 `bonds_full` (4 bonds) or 503
    `ble_unavailable` (stack failed to start). The window closes early once one
    host has paired, when the vault locks, or when Bluetooth is turned off.
  - `DELETE /api/ble/bonds/{addr}` → 204 (disconnects it if connected)
  - `GET /api/state` → `host:{usb, ble, capsLock, output:"usb"|"ble"|null, bleTarget:{addr,name}|null, connecting:bool}`.
    `ble` = a Bluetooth host is connected right now; `output` = the kind of
    host a new action would use (null = none available); `bleTarget` = the
    host the armed action will type into; `connecting` = still waiting for it.
    `pending` gains `target` (`"usb"`, an address, or null).
  - `POST /api/type` with an unknown bond → 404 `not_found`; a bond while
    Bluetooth is off → 409 `ble_disabled`.
- New `Result.code` `no_host` (nothing to type into on Bluetooth or auto, or the
  Bluetooth host never connected; `no_usb` kept for a USB target).
- A BLE host counts as connected (`host.ble`) only when bonded, encrypted and
  subscribed to keyboard reports.
- Factory reset forgets all bonds. `DELETE /api/ble/bonds/{addr}` → 404 `not_found`
  for an unknown address; `addr` is `XX:XX:XX:XX:XX:XX` (identity address).

### 8.2 Home Wi-Fi (station mode)

Goal: optionally join the home network so Keyra opens at
`http://keyra.local` from any device on that network — no need to switch
Wi-Fi.

- Settings: `homeWifi:{enabled, ssid}` (password write-only, never returned),
  `apMode:"always"|"fallback"` (default `"always"`). `fallback` turns the device
  AP off while the home network is connected and brings it back if the home
  network is unavailable for 60 s (and at boot if it hasn't connected within
  30 s) — Keyra can never become unreachable.
- Joining/changing/disabling home Wi-Fi is a presence op (`home_wifi`), because
  it changes who can reach the device.
- API (session):
  - `GET /api/wifi/scan` → `{networks:[{ssid, rssi, secure, channel}]}` (sorted by rssi, hidden/empty SSIDs dropped; the scan may stall the AP for ~2 s)
  - `PUT /api/wifi/home` `{enabled, ssid?, password?}` → 202 presence op
  - `GET /api/state` → `net:{ap:{on, ssid, ip, clients}, home:{enabled, connected, ssid, ip, rssi, error, lastReason, drops, channel?}|null, via:"ap"|"home"}` (`via` = how this request arrived; `ap.ip` = the address of Keyra's own Wi-Fi, below; like `ap.ssid` it is `""` for a client with no session on the home network). Diagnostics (0.4.3+): `lastReason` = ESP-IDF `wifi_err_reason_t` of the last failed join or lost link since boot (0 = none; e.g. 201 not found, 15/204 handshake timeout, 200 beacon timeout), `drops` = times a working link was lost since boot, `channel` = the home channel while connected.
- **Rejoining.** Keyra alone decides when to join: 2 s after a failure, doubling up to 30 s while the network is missing, the link was lost or a join timed out (a router or mesh node rebooting is rejoined within 30 s of coming back), and up to 2 min after the network refused the password. A join gets 30 s for the scan and association, then 12 s from the association for DHCP. An access point that lets Keyra associate but gives no address in that time (a mesh node passing no traffic) is avoided for 10 min: the next join names the strongest other access point of the same network. The same happens to a working link that loses its address (the lease ends and no new one comes for 2 min). 802.11v is on, so a mesh can steer Keyra to a closer node (802.11k is off: its beacon-report scans steal airtime). With home Wi-Fi on, Keyra transmits at up to 17 dBm (13 dBm with only its own AP, to spare weak USB ports); its own AP uses 20 MHz.
- **Own address (`keyra_net/src/addr.hpp`, `ApAddress`).** Keyra's own Wi-Fi is
  192.168.4.1/24. When the home network's subnet (whatever its mask) or one of
  its DNS servers lies in there, what Keyra sends to them ends up on its own
  Wi-Fi instead, and time and updates stop. Keyra then moves its own Wi-Fi
  to the first of 192.168.74.1, 172.29.74.1, 10.74.74.1 (/24) that is clear of
  the home network. It waits for phones on its own Wi-Fi to leave first, at most
  5 min while the home link is up; phones still there are disconnected once and
  rejoin with a new address. `http://keyra.local` keeps working throughout;
  `http://192.168.4.1` does not while moved. Keyra goes back to 192.168.4.1
  when the home network no longer needs it gone and no phone is on its Wi-Fi,
  and at every restart. Nothing is stored. The captive DNS, the Host and
  `Origin` checks and `via` use the current address.
- mDNS `keyra.local` + `_http._tcp` on both interfaces. The Host check accepts
  `keyra.local`, the AP IP and the current home IP. The catch-all DNS and the
  captive-probe answers apply only on the AP.
- **Trusted browsers (LAN safety).** On the device AP nothing changes. A
  browser reaching Keyra through the home network must be approved once:
  `POST /api/unlock` from `via:"home"` without a valid `kt` cookie →
  202 `{awaiting:"button", op:"trust_browser"}`; when the button is pressed the
  unlock completes on the next `POST /api/unlock` retry (same passphrase) and
  the response also sets `kt=<token>; HttpOnly; SameSite=Strict; Max-Age=31536000`.
  Up to 8 trusted browsers (name from User-Agent, created, lastSeen), stored
  hashed in NVS. API: `GET /api/trusted` → `{browsers:[{id, name, created, lastSeen, current}]}`,
  `DELETE /api/trusted/{id}` → 204.
- Time: when the home network is connected, SNTP (`pool.ntp.org`,
  `time.google.com`) sets the clock; the client `X-Keyra-Time` stays as a
  fallback. `state.timeValid` then stays true without a phone.
- AP and home network share one radio: when the home network is on another
  channel the AP follows it (phones on the AP reconnect once). Documented in
  the UI next to the setting.
- Implementation notes (v1.1): only WPA2/WPA3-personal networks are joined
  (password 8–63 printable ASCII); the scan lists open networks with
  `secure:false` and drops ones Keyra can never join (WEP, WPA1, enterprise).
  In `fallback` the AP turns off 15 s after the home link is up (so the phone
  that made the change sees the result). Joins retry with backoff 2 s → 5 min,
  reset on success; a join with no result after 20 s counts as failed. The
  `202` of a `trust_browser` unlock already sets a session-only `kt` cookie; the
  press makes it trusted and the retried unlock renews it with `Max-Age`. A ninth
  trusted browser replaces the least recently used one. `PUT /api/wifi/home`
  reuses the stored password when re-enabling the same `ssid`. Changing
  `apMode` (`PUT /api/settings`) needs no press; `homeWifi` there is refused.
- Both interfaces get an IPv6 link-local address so mDNS answers the AAAA
  question for `keyra.local` immediately (the mdns component sends no negative
  reply, and Apple/Windows resolvers otherwise wait ~5 s on it — long enough
  for phones on the home network to time out). `via` treats a native IPv6
  request as AP only when its local address is the AP's link-local address.

---

## 9. v1.2 — Generator, typing any text, and Keyra Companion

### 9.1 Password generator (hardware randomness)

Where it lives: a **Generate** button on the main vault screen (top bar, always
one tap away) opening a generator sheet; the same generator component appears
inside Add/Edit next to the password field. Rationale: when you sign up or
change a password on a website you need the new password *before* it is saved
in Keyra, so generation must not be buried inside "Add account".

- `POST /api/generate` (session) `{length:8..128, lower, upper, digits, symbols:bool, minDigits?, minSymbols?, avoidAmbiguous?:bool, symbolSet?:string}`
  → `{password, entropyBits}`. Generated **on the device** from the ESP32-S3
  hardware RNG (`esp_fill_random` with the radio on), uniform per character by
  rejection sampling, class minimums satisfied by rejecting whole candidates
  (no positional bias), never logged, never stored until the user saves it.
  At least one class must be enabled; minimums must fit in the length.
  Ambiguous set: `0 O o 1 l I | \` ' "`.
- Sheet actions on the generated password:
  - **Type it** → `POST /api/type {text}` (§9.2); variant **Type twice**
    (`{text, repeat:2, separator:"tab"}`) for "confirm password" fields.
  - **Save** → new account (prefilled password; title/URL/username fields) or
    **update an existing account** (old password moves to that entry's history).
  - **Copy**, **Regenerate**; entropy + strength label; last settings remembered
    per browser.

- Implementation notes (v1.2): every enabled class appears at least once
  (`minDigits`/`minSymbols` raise that floor; 0 and 1 mean the same). Default
  symbols `!@#$%^&*-_=+?`; `symbolSet` = 1–32 distinct ASCII punctuation
  characters. `length`, `lower`, `upper`, `digits` and `symbols` are required.
  Settings whose candidates would meet the minimums less than once in 1,000
  draws are refused (400 "minimums are too high"); `entropyBits` is exact
  (floor of log2 of the number of possible passwords). The web app keeps the
  settings in `localStorage["keyra.gen"]`.

### 9.2 Type any text (remote keyboard)

`POST /api/type {text, repeat?:1|2, separator?:"tab"|"enter"}` (session) arms a
pending action exactly like an entry action: one-shot, 60 s, button press
required, Caps Lock wrap, keys always released. `text` ≤ 256 printable
characters for the active layout (control characters rejected), wiped from RAM
after typing/cancel/expiry. Pending shows `{kind:"type", what:"text", title:null}`.
The UI offers it in the generator and as "Type text…" in the vault menu.

Implementation notes (v1.2): `text` cannot be combined with `id`, `what`,
`test` or `submit`; `target` works as for entry actions. `last.title` is also
null for free text.

### 9.3 Password history

Each entry keeps up to 10 previous passwords `{password, changedAt}` inside the
encrypted entry (no plaintext metadata on flash). `PUT /api/entries/{id}` with a
new `password` pushes the old one. `GET /api/entries/{id}` returns `history`.
Because only a *different* password is pushed, a session that could set a
password without a press could learn whether a guess equalled the stored one
from `history`, `changedAt`, Health's `old` or `rotate.pending`. With
`protectReveal` on, every write that can change a password therefore needs a
press or a session that already saw it: `PUT` with `password` (§5), restore
(merge and replace), the extension's save (§17). `history` dates and
`rotate.pending` stay visible without a reveal, since nothing unpressed can move
them in answer to a guess.

Implementation notes (v1.2): only an update that changes the password adds to
the history (`changedAt` = the update time, 0 when the device has no clock);
the vault ignores any `history` a client sends. Entry plaintext format 2
carries it (format 1 is still read and rewritten on the next write). Backup
files are version 2 with `history` per entry; version 1 files still import.

### 9.4 Keyra Companion (browser extension)

A Manifest V3 extension in `extension/` for Chromium browsers (Chrome, Edge,
Brave, Opera, Vivaldi) and Firefox; Safari through
`xcrun safari-web-extension-converter` (documented, not shipped). It needs
Keyra reachable from the computer (home Wi-Fi mode, §11, or the computer on
Keyra's own Wi-Fi). It is built on access tokens (§17) — the earlier
`feat/companion` start with its own token store is superseded and not merged.
Like every token client it never receives a stored password, username or 2FA
secret.

**Token kind `extension`.** §17 gains a third kind, `extension`, with the
rights of `app` (entries, type, status, cancel, save, generate) plus
`POST /api/agent/match`. Stored as kind byte 2 in `tokens.bin` (no format
change: older records hold 0 or 1). Activity `token_created` detail 2.

**Origin.** Requests that carry a bearer token to `/api/agent/*` accept an
`Origin` of `chrome-extension://…`, `moz-extension://…` or
`safari-web-extension://…` in addition to Keyra's own origins (§5). The
session routes keep the §5 rule unchanged. (CSRF rides on cookies; a bearer
token is never attached by the browser on its own, so this widens nothing for
session routes.)

**Host rule** (shared by the extension, the device and the Android app, one
table of test cases in `docs/research/HOST-MATCH.md`): a login's host *h* is
offered on a page host *p* when, after lowercasing, trimming a trailing dot
and one leading `www.`, `h == p`, or the shorter one has at least two labels,
is not a two-label country second level (`co.uk`, `gov.iq`, … list in the
note), and the longer one ends with `.` + the shorter one. IP addresses match
only exactly. No public-suffix guessing, no sibling matching
(`mail.google.com` ≠ `accounts.google.com`).

**`POST /api/agent/match`** (kind `extension` only) `{host, username?}` →
`{entries:[{id, title, host, sameUser?}]}`: entries in scope whose host
matches `host` by the rule above, at most 20; `sameUser` (only when
`username` was sent) is true when the entry's username equals it exactly.
Usernames and secrets are never returned, passwords are never compared (no
password oracle). Logged as the token's `agent_listed` (§17), counted on
the same line as its listings rather than one line per call.

**Host binding on type.** For `extension` tokens `POST /api/agent/type`
requires `host` (the tab's host). When the entry does not match it by the host
rule the request also needs `"anyHost": true` (the user chose a login for
another site after a warning); otherwise 409 `host_mismatch`. A mismatch that
is allowed is logged (`agent_armed` with the page host in the activity entry)
and `state.pending` carries `host` so the phone shows the page the login is
for.

**Save or update.** `POST /api/agent/save` keeps its body and gains, for every
kind that may save (`app`, `extension`), `replace?: id`: the press then sets that entry's username (if given)
and password, the old password goes to its history (§12) and status becomes
`saved` with that `id`; `title`/`url` are ignored on replace. A `replace` id
outside the scope → 404. The 202 answer carries `mode:"create"|"update"`.

**Pairing (one press, no copy-paste).**
1. The extension asks for Keyra's address (default `http://keyra.local`),
   requests host permission for that origin only, and checks `GET /api/state`.
2. It opens `<address>/#/connect?ext=<name>&n=<nonce>` in a new tab (nonce =
   128 random bits, base64url) and injects its pairing listener into that tab
   only.
3. The web app (unlocking first if needed) shows "Connect browser extension
   *name*?" with a scope choice (all logins, or selected ones) → `POST
   /api/tokens {kind:"extension", name, scope}` → press → 201.
4. The web app hands the token to the page with
   `window.postMessage({type:"keyra:token", n, token}, location.origin)`;
   the listener accepts it only with the same nonce and only from the address
   the user entered, passes it to the extension and the tab closes. The token
   is not kept in the web app.
   Fallback: the token screen in Device → Apps and agents can be copied and
   pasted into the extension.

**In the page.**
- **Fill by typing.** Login fields get a small Keyra key icon (closed shadow
  root, never covering the site's own icons). Clicking it lists matching
  logins (`/api/agent/match`) and "Other login…"; picking one arms
  `username`/`password`/`both` (from the field it was opened on), focuses the
  field Keyra will type into, and shows a card "Press Keyra's button" with the
  60 s countdown, then "Typed ✓", "Cancelled" or the failure with a fix.
- **New password.** In a sign-up or change-password form the icon also offers
  "Strong password from Keyra" (`/api/agent/generate`, the user's generator
  defaults); it fills the new-password and confirm fields and prepares the
  save card.
- **Save prompt.** After a form with a filled password is submitted (submit
  event, Enter, a click on its submit button, or a single-page navigation
  right after), a card asks "Save to Keyra?" — **Save** / **Not now** /
  **Never for this site** — or, when `/api/agent/match` reports `sameUser`
  and the form held a new password, "Update the password for *title*?". A
  plain sign-in with an existing `sameUser` login asks nothing. Save → press
  card → "Saved ✓". The card survives one navigation (kept in the extension's
  session storage for that tab, dropped after 2 minutes). The never-list and
  settings live in the extension only.
- **Phishing guard.** The list shows only host-rule matches; "Other login…"
  on a page whose host is not the login's shows a warning naming both hosts
  before it sends `anyHost`.

**Toolbar popup.** Connection state (unreachable / locked → "Open Keyra" /
ready), logins for the current site, search over all logins in scope with
"Type into this page", the generator, and settings (address, show icons in
fields, offer to save, never-list, disconnect). Arabic and English (from the
browser language), light and dark, Quiet Glass (DESIGN.md).

**Privacy.** The extension stores the address, the token and its own
settings (`storage.local`). A password typed into a page is held only in the
service worker's memory between submit and Save/Not now (at most 2 minutes)
and sent to `/api/agent/save` only when the user chooses Save. It stays there
until Keyra has saved it, so that a missed press or a refusal can be tried
again: at most 2 minutes more, and gone at once when the card is closed or
cancelled. Matching sends only the host; Save sends
the URL's origin, not its path or query.

## 10. v1.3 — Keyboard layouts and input languages

A keyboard sends key *positions*; the host's active layout and input language
decide which character appears. Keyra therefore has to know enough about each
host to pick the right key presses.

### 10.1 Layout per output

Settings `layoutUsb` and `layoutBle` (default `us`) name the keyboard layout of
the computer on each output, from the table in
`firmware/components/keyra_hid/layouts/layouts.txt` (US, UK, German, French,
Spanish, Italian — Windows and Mac variants — Dvorak, Colemak, Arabic).
`GET /api/keyboard` → `{layouts:[{id,name,platform,experimental,probe,chars}], usb, ble}`;
`chars` is every character `POST /api/type {text}` accepts on an output set to that layout
(the app checks typed text against it before sending).
Text a layout cannot type is refused (`unsupported_char`), never typed wrong.

### 10.2 Layout-proof generator

`POST /api/generate {layoutSafe:true, layouts?:[id…]}` draws only characters
typed by the same single key press on every chosen layout (default: the two
outputs' layouts).

### 10.3 Layout Doctor

`POST /api/type {probe:true}` arms a probe that types Shift-level keys only (no
Enter); the user compares what appeared with `GET /api/keyboard`'s `probe`
strings to find the computer's layout.

### 10.4 Auto-type sequences

Entries may carry `sequence` (grammar and limits in
`keyra_vault/include/keyra/sequence.hpp`: field tokens, Tab/Enter/Space,
`{DELAY n}`, `{PRESS}`; no modifier or shortcut tokens). `POST /api/type
{id, what:"sequence"}` types it; each `{PRESS}` re-arms the action for its next
part. Every part stays owned by the session that armed the sequence (§12.5a):
only it may replace or cancel a waiting part, another session gets 409 `busy`,
and a part that is typing when its session ends (lock, trusted browser
removed) arms no next part. Settings `bothSequence` replaces the built-in "Both" order.

All parts go to the computer the first one was typed into. A USB sequence is
bound to that USB connection (§12.4): unplugged, asleep or swapped while a part
is typed or waits, it ends `host_changed`, whatever is plugged in next. Within
a part (and within "Both", text typed twice, and the Enter after it) Keyra asks
before every key or field whether it is still unlocked and on that computer
(`actions::Machine::mayGoOn`); if not, nothing more is typed anywhere and the
result is `cancelled` (locked) or `host_changed` / `no_host`. On a lock, a field
already being typed is finished first.

### 10.5 Host system and input language

The layout alone is not enough: a computer switched to Arabic types Arabic
letters for every key, whatever layout Keyra assumes. Keyra keeps the
**operating system** of each host and gets text past the input language:

| System | What Keyra does | User effort |
|---|---|---|
| `windows` | Printable ASCII goes out as **Alt + keypad decimal code** (Num Lock turned on and restored like Caps Lock). Windows inserts the same character in every input language. Other characters use the layout table. | none |
| `mac`, `ios` | When the user marks the host as "in another language now", Keyra presses **Ctrl+Space** (switch to the previous input source) before typing and again after, also when typing failed. | one tap, remembered per host in the browser |
| `android` | Android keeps the physical-keyboard layout per keyboard, apart from the on-screen language: set "Keyra" to English (US) once. | once |
| `linux`, `""` | Plain key presses. | — |

- Storage: settings `osUsb` (`""`, `mac`, `ios`, `windows`, `android`, `linux`)
  and `osBle` (`"AA:BB:CC:DD:EE:FF=mac;…"`, one item per bond; dropped when
  the bond is forgotten).
- API: `GET /api/settings` / `PUT /api/settings {osUsb}`;
  `GET /api/ble` bonds carry `os`; `PUT /api/ble/bonds/{addr} {os}` → 204
  (404 unknown bond); `GET /api/state` `host.usbOs` (with a session).
  `POST /api/type` accepts `switchLang: boolean` (ignored unless the target is
  `mac`/`ios`).
- The web app guesses a newly paired host's system from its name (iPhone, iPad,
  MacBook, Galaxy, DESKTOP-…) and lets the user change it in Settings.
- Ctrl+Space toggles; it cannot select English directly. That is why the
  phone asks rather than guesses: no keyboard can read the host's language.

---

## 11. v1.4 — Passkeys and security key (USB FIDO2/U2F)

Design, key formats and honest limits: [FIDO.md](FIDO.md). Contract points:

- **USB.** Both builds are composite HID devices: interface 0 = boot keyboard
  (EP 0x81), interface 1 = FIDO (usage page `0xF1D0`, usage 1, 64-byte input
  and output reports, EP OUT 0x04 / IN 0x84, 5 ms). The dev build adds the CDC
  console as interfaces 2-3. `bcdDevice` 0x0110 (release) / 0x0111 (dev).
- **Component** `keyra_fido`: CTAPHID, CTAP 2.0 (`U2F_V2`, `FIDO_2_0`; ES256;
  rk/up/uv/clientPin; ClientPIN with PIN/UV auth protocols 2 and 1;
  extensions `credProtect`, `hmac-secret`), U2F, the `fido` task. Plain-C++ core under `src/core`, host-tested;
  `keyra_hid` only carries the reports (`hid::setFidoReceiver`, `hid::fidoSend`).
- **Button.** While a FIDO request waits (`fido::awaitingTouch()`), the actions
  task routes presses there before the pending-action machine: short = approve,
  long = refuse. The LED shows `Led::Fido`. Requests need the vault unlocked
  (they wait ≤ 30 s for it) and a press within 30 s. While Keyra is locked
  nothing can be signed, so a short press goes to a waiting `trust_browser`
  or `setup` instead, and the LED shows that one. Never to a `factory_reset`:
  it keeps waiting, because a press meant for a website must not erase.
  Only a GetAssertion with
  `up:false` is answered without a press, signed by a throwaway key, and only about
  the credential IDs in its `allowList` (how platforms filter their lists).
  Without a list it is refused (`CTAP2_ERR_UNSUPPORTED_OPTION`) unless it
  carries a valid `pinAuth`: it would list the passkeys of any site.
- **Vault.** Passkey records `f/<id>.bin` (AES-256-GCM with the DEK, AAD
  `"keyra/f/v1/<id>"`, ≤ 50, ≤ 1 KiB each) and `fido.bin` (the wrapping keys:
  v1 a salt, v2 an encrypted list of ≤ 4 keys; `keyra_vault/src/core/vault_core.hpp`);
  `vault::passkey*` in `keyra/vault.hpp`. A record that does not open (damaged,
  or a format this firmware does not know) is left out: the others work, it is
  never written over, counts towards the 50, and a backup with passkeys has to be
  accepted without it (`partial`, §5). A record
  that could not be *read* is an error instead, and stops passkey requests and
  backups with passkeys. The security key PIN record
  `fidopin.bin` (AES-256-GCM with the DEK, AAD `"keyra/fidopin/v1"`: version,
  retries, LEFT(SHA-256(PIN), 16); `vault::fidoPin*`), removed by
  authenticatorReset and setup, kept by restores, not in backups.
- **ClientPIN** ([FIDO.md](FIDO.md#clientpin)). A FIDO PIN separate from the
  passphrase, set from the computer. 8 retries, decremented and stored before
  the check; 3 wrong in a row → `PIN_AUTH_BLOCKED` until power-up; 0 →
  `PIN_BLOCKED` until authenticatorReset. With a PIN set, getInfo drops `uv`
  and UV comes only from a valid `pinAuth`; without one, UV = vault unlocked
  as before. The PIN token is forgotten when the vault locks.
- **Backups** ([PASSKEY-BACKUP.md](research/PASSKEY-BACKUP.md)). Backup format v3
  (`backup_format.hpp`) carries the wrap keys, the passkey records and the
  signature counter while the setting `passkeysInBackup` is on (default on;
  turning it on again needs a press, op `passkeys_backup_on`). Restoring is not
  affected by the setting. `merge` adds the keys and records not already present;
  `replace` makes them the backup's in the same staged commit as the entries,
  and leaves local passkeys alone when the backup has none. Both refuse with
  409 `passkeys_full` before any change (and before the press) when the result
  would pass 4 keys or 50 passkeys. After every check and before writing
  anything, a restore with passkeys raises the counter reservation to the
  backup's counter + 1000 + 1024; if that cannot be saved it fails with nothing
  changed (500 `storage`, or the press ends `failed`). Credentials keep BE = BS = 0.
- **Backup files of 0.3.3 to 0.4.7** are v3 in everything but the cipher. ESP-IDF's AES driver starts a new key
  stream block at every piece it is given and pads each piece in the seal's hash, and the exporter gave it pieces of
  any length: the opening `{"entries":[`, each account with the comma before it, `]`, the passkeys member and `}`.
  Such a file is not standard AES-GCM, and no released version could restore it. `gcm_blocks.hpp` now gives the
  driver whole blocks, so new files are standard; the restore tells the old form by its first bytes
  (`OldPieces::recognises`), reads it with the same pieces and checks its seal as strictly.
- **Counter** ([FIDO.md](FIDO.md#keys-and-storage)). NVS holds the last value
  issued; the vault record `fidoctr.bin` (AES-256-GCM with the DEK, AAD
  `"keyra/fidoctr/v1"`, plaintext u32 LE, absent = none) holds a reservation R,
  raised a block of 1024 at a time before NVS may pass it. NVS is trusted while
  R − 1024 < NVS; lower (erased, or a restore raised R) the counter carries on
  from R. Every unlock creates R if there is none (Keyras updated from 0.3.0 or
  older). Never lowered, not in backups, kept by restores, passphrase changes
  and authenticatorReset, removed by setup (it is sealed with the old DEK);
  a record that does not open stops signing rather than guess.
- **API** (session):
  - `GET /api/fido` → `{passkeys:[{id, rpId, userName, displayName, created}], max:50,
    pinSet, pinRetries}` (newest first; `created` unix seconds, 0 = unknown; an
    unreadable record has an empty `rpId`, so that it can be seen and deleted;
    `pinRetries` 0-8, 8 when no PIN is set, null when the PIN record cannot be read)
  - `DELETE /api/fido/{id}` → 202 `{awaiting:"button", op:"delete_passkey", expiresIn, cancel}`
    / 404 `not_found`; the press removes it (only if still unlocked and still there) (§12.3)

## 12. v1.5 — Stronger protection and recovery

### 12.1 Vault meta v2

`meta.bin` holds a list of wraps of the data key (DEK): the passphrase wrap
and, when made, the recovery-key wrap (`keyra_vault/src/core/vault_core.hpp`).
Version 1 files migrate on the next unlock.

### 12.2 Recovery key and kit

- A 20-byte key from the hardware RNG wraps a second copy of the DEK.
  `GET /api/recovery` → `{enabled, created}`; `POST /api/recovery` → the key
  (shown once, then wiped on the device); `DELETE /api/recovery` → 204. Both
  changes need a press (§12.3).
- Forgotten passphrase: `POST /api/unlock/recovery {recoveryKey (40 hex), next}` (no
  session, throttled like a wrong passphrase) sets a new passphrase and
  unlocks. The recovery key stays valid.
- The web app prints a recovery kit (the key in Crockford base32 with a typo
  check, and a QR code) and can split the key into Shamir shares
  (`shamir-secret-sharing`, pinned; splitting and combining happen in the
  browser only).

### 12.3 Secrets only after a press ("blind phone")

With `protectReveal` on (default), `GET /api/entries/{id}` returns no password,
2FA secret, notes or old passwords (`revealed:false`, `hasPassword`, `hasTotp`,
`hasNotes`, history dates). Notes are treated like the password because they
often hold recovery codes or PINs. `POST /api/entries/{id}/reveal` → 202 press → the same call
again answers that account with all its secrets, once (§12.5b). Downloading a backup and
changing the recovery key need a press of their own. Turning `protectReveal` off
needs a press; turning it on applies at once. Deleting an account
(`delete_entry`) or a passkey (`delete_passkey`) always needs a press,
whatever `protectReveal` says; the press runs the deletion itself. Typing never needs it: the
button press that types is already presence.

### 12.4 Auto-lock when the computer goes away

`lockOnUsb` (default on): the vault locks about 1 s after the USB host it was
used with is unplugged or suspended (never on charger-only power).
`lockOnBle` (default off): it locks when the Bluetooth host Keyra typed into
drops the link by itself. A USB action is bound to the USB connection it was
armed on; if that computer goes away before the press, the action fails.

### 12.5 Backup reminder

`settings.lastBackupAt` (unix seconds, 0 = never) is set on every backup
download; the vault screen nudges when it is older than 30 days.

### 12.5a Whose press it is

Everything waiting for the button belongs to the session that armed it (type
actions and presence ops alike). Another session's request gets 409 `busy`
instead of replacing it, so a second browser or a stolen session cannot swap
what the user is about to approve; the same session may replace its own item
(which then ends as `cancelled`). Ops armed without a session (setup, factory
reset, trusting a browser) belong to nobody: they never replace anything and
nothing replaces them. The cancel token comes back with the arming answer.

An item lives no longer than the session that armed it. Lock ends every
session and drops their items (a factory reset a signed-in browser asked for
too); a session that ends on its own — its trusted
browser removed (§8.2), or the least recently used one pushed out by a fifth
browser — has its waiting item withdrawn (`cancelled`). A slow request (unlock
aside: restore, backup, passphrase change, Wi‑Fi scan, update) waits in a
queue; before it runs it checks again that its session is live and the vault
not locked or unlocked anew meanwhile, else 401 `locked` and nothing changes.

The security key (§11) gets the same care: a FIDO request remembers when it
began, and a press made before that (the finger was already down, or it waited
in the button queue) neither approves nor refuses it.

A press grants what it was asked for, to that session only, once (§12.5b).

Deliberate exception: `GET /api/entries/{id}/totp` (the current 2FA code)
needs a session but no press. A code lives 30 s and is useless without the
password, which does need one; asking for a press every 30 s would make the
account screen unusable. "Current" holds because a session cannot move the
clock more than 5 minutes from the trusted time (§5 Clock): it can see at most
the codes of the next 5 minutes, never a day's worth.

### 12.5b One press, one request

Since 0.4.1 a press approves exactly one request, never a time window (0.4.0 and
earlier let the session read every account's secrets for 60 s after one
reveal press). The approval is bound to:

| Request (op in the 202) | Approval | Used by |
|---|---|---|
| `POST /api/entries/{id}/reveal` (`reveal`) | that entry id **and** the version of the account when the press was asked for (`vault::Entry::revision`, RAM only, as for `entry_changed` in §5) | the same call for that entry |
| `POST /api/health/reveal` (`reveal`) | weak and reused, once | the same call |
| `POST /api/backup` (`backup`) | one backup download | the same call (any backup passphrase: it is never kept) |
| `POST /api/recovery` / `DELETE /api/recovery` (`recovery`) | creating, or removing, the recovery key — two different requests | the same call |
| `POST /api/tokens` (`token_create`), `POST /api/tags` (`tag_create`) | SHA-256 of the request body | the same call with the same body |

Rules (`keyra_api/src/sessions.cpp` `Sessions::redeem`, host-tested):
- **Requester.** The approval belongs to the session that asked (its cookie);
  another session, a token, or the CSRF value never use it. Lock, a new
  setup, a removed trusted browser or an evicted session drop it. Tokens and
  tags never get one: what they arm runs on the press itself.
- **One use.** The call it approves uses it up; the next call asks again.
- **Short.** It must be used within **30 s** of the press; after that the call
  asks for a new press.
- **Nothing else.** A call for another entry, another purpose or another
  body does not use it (and does not spend it): it asks for its own press. A
  newer press of the same session replaces an unused approval.
- **Changed account.** When the entry's version differs from the one the
  press was asked for, the call answers 409 `entry_changed` and the approval
  is dropped: the user approved showing the account as it was.
- Everything that was already per request stays so: type actions (§5), the
  presence ops that run their own commit on the press (delete, restore,
  Wi‑Fi, update, …) and the agent and tag requests (§17, §18).
- `state.graceMs` stays in `/api/state` for older clients and is always 0.

**The web app.** One reveal is one operation — "show this account": the one
answer carries the password, 2FA secret, notes, old passwords and sequence,
so showing and copying them in the open account sheet needs no further press;
they live in that sheet's memory and are gone when it closes. Opening the
editor from that sheet hands the revealed account to it (in memory, once, at
most 30 s; `web/src/lib/revealed.ts`), so "show, then edit" stays one press;
opening the editor any other way asks for its own press. Password health keeps
the weak and reused it was shown when "change every password" is switched
(that answer carries no secrets). Each new opening asks again: strictly one
press per secret operation.

### 12.6 Withdrawing a press request

Every 202 `{awaiting:"button"}` answer carries `cancel`, a 128-bit random
token made when the op was armed. `POST /api/presence/cancel {op, cancel}` →
204 drops the waiting op only when both match (constant-time); otherwise 409
`not_cancelled`, and nothing changes. Its result becomes `cancelled` and a
later press runs nothing. No session or CSRF token is needed (setup and
factory reset have none) — the token is the authorisation: without it a
stranger on Keyra's Wi‑Fi could cancel a user's setup and arm their own in
its place, to be confirmed by the user's press. The app keeps the token in
sessionStorage, so the same tab can still withdraw its op after a reload.

### 12.6a Request ids

Since 0.4.1 every answer that starts a wait for the button carries
`requestId`: 128 random bits from the hardware RNG as 32 lowercase hex
characters, made when the item is armed (`actions::Machine`, host-tested). It
names that one request, so a client can follow and withdraw exactly what it
asked for, even when other requests came and went around it. It is not an
authorisation by itself: the owner rules of §12.5a still decide, and the
presence cancel token (§12.6) is still needed to withdraw a presence op.

Where it appears: the 202 of `POST /api/type` (beside `pending`, never inside
it: `state.pending` is shown to every session), of every presence op (`{awaiting:"button",
op, expiresIn, cancel, requestId}`: setup, unlock through a trusted browser,
reveal, backup, recovery, delete, settings, restore, Wi‑Fi, Bluetooth pairing,
update, passkeys, tokens, tags), of `POST /api/agent/type` and
`/api/agent/save` (§17), and of `POST /api/tag/tap` (§18). A sequence keeps
its requestId through all its parts.

Status, for the owner only:
- `GET /api/state?requestId=<id>` adds `request: {requestId, kind?:"type"|"presence",
  state, code?, expiresIn?}` for that request when this caller owns it (its
  session; ops without an owner — setup, factory reset, trust — for anyone
  holding the id). `state`: `armed` (`expiresIn`), `waiting` (a Bluetooth
  host connecting, typing, or the approved op running), then `typed` or `done`,
  `cancelled`, `expired`, `failed`; `none` for an id that is unknown, too old
  (the device remembers the last 16), or someone else's. `code` once it
  finished: the §5 Result code (type), the presence result code, or
  `superseded`.
- `GET /api/agent/status?requestId=<id>` (§17): that request of this token
  (the last 4 are kept), else `state:"none"`.
- `POST /api/tag/status {id, ticket, requestId?}` (§18): the ticket still
  decides; a `requestId` that is not that tap's gives `none`.

Cancel, for the owner only (an optional `requestId` in the body; without it
everything works as before 0.4.1, which older clients rely on):
- `POST /api/type/cancel {requestId?}` (§5), `POST /api/agent/cancel
  {requestId?}` (§17), `POST /api/presence/cancel {op, cancel, requestId?}`
  (§12.6).
- With `requestId` they withdraw only that request, and only while it is the
  one waiting: 204. A request that a newer one of the same owner had replaced
  (it already ended `cancelled`) → 409 **`superseded`**, and the newer one is
  untouched. Anything else — finished, expired, unknown, or another owner's —
  → 409 `not_cancelled`, as before.

**Stale ids.** A new request supersedes per §12.5a (the same owner replaces
its own item; another owner's request gets 409 `busy`). The replaced
request's status reads `state:"cancelled", code:"superseded"`, and a cancel
with its id answers 409 `superseded`.

A malformed `requestId` (not 32 lowercase hex characters) → 400 `invalid`.
Clients: the web app polls `/api/state?requestId=` and cancels with it; the
extension, the Android app and keyra-mcp poll `/api/agent/status?requestId=`
and cancel with it. Each falls back to the earlier behaviour when an older
firmware sends no `requestId`.

### 12.7 Why joining the home network failed

`state.net.home.error`: `""` (none yet), `"wrong_password"` (4-way handshake
or auth failure), `"not_found"`, or `"failed"`. Set when an attempt fails,
cleared when the network connects or is reconfigured.

## 13. Password health

Settings → **Password health** lists accounts whose password is reused,
could be stronger, or has not changed for over a year. Keyra works it out
itself while unlocked; the phone receives entry ids and flags, never a
password (`keyra_api/src/health.cpp`, host-tested).

- `GET /api/health` (session) →
  `{checked, clock, revealed, weak:[{id, level}], reused:[[id…]], old:[{id, since}]}`.
  `checked` = entries with a password (notes-only entries are skipped).
- **Weak and reused follow the reveal press** (§12.3). They are answers about
  the passwords themselves: a session that can write one entry could set a
  guess and ask whether it now "reuses" another account's password. So with
  `protectReveal` on, `GET /api/health` (and `POST /api/health/rotate`) have
  `revealed` false and `weak` and `reused` empty; `checked`, `old` and
  `rotate` are always given. `POST /api/health/reveal` (session) answers with
  them after a press (op `reveal`) that approves that one answer (§12.5b), or
  at once with protection off.
- **Weak**: strength level 1 or 2 by the same estimate as the app's meter
  (`web/src/lib/strength.ts`: character pool × length, −8 bits per run of 3
  equal characters or 3-step sequence, a short common-password list forces
  level 1). Both copies are pinned to the same examples in their tests.
- **Reused**: groups of ≥ 2 entries with byte-identical passwords (case
  matters). Groups say which accounts share a password, not what it is.
- **Old**: the current password was set more than 365 days ago — the
  `changedAt` of the newest history item, else the entry's `created`. Needs a
  valid clock (`clock: false` → nothing is old); unknown dates are never old.

### 13.1 Change every password

For when a backup, the phone or the passphrase may have leaked. `POST
/api/health/rotate {on}` (session) starts it (`settings.rotateSince` = now;
409 `no_time` without a clock) or ends it (0), and answers like `GET
/api/health`, which then carries `rotate: {since, pending:[id…]}`: entries
with a password whose current one was set before `since` (unknown dates
count as not changed). Nothing per entry is stored — changing a password
moves the old one into its history with the change time, and that is what
takes it off the list. Its answer follows the same reveal rule as `GET
/api/health` (it never asks for the press itself). Starting and ending are logged (`rotate_started`,
`rotate_ended`). The app asks before ending while accounts are left.

## 14. Firmware updates over the network

Settings → **Firmware update**. Keyra installs only images signed with the key
its own firmware was signed with, never an older version, and only after a
press of its button; a new image that fails its first boot is rolled back.

- **Signing.** Secure Boot V2 RSA-3072 signature blocks, checked by the running
  firmware (`CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT`,
  `CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT`). No eFuses are burned: this
  stops a network attacker (or a stolen session) from installing other
  firmware, not someone holding the board with a USB cable. The trusted key is
  the one in the running image's signature block, so the first signed image
  goes on by USB; unsigned builds (CI, `idf.py build`) cannot update over the
  network at all. Builds are unsigned; `tools/sign_release.sh` signs with the
  owner's key (`~/.keyra/keyra-signing-key.pem` or `$KEYRA_SIGNING_KEY`), which
  never enters the repository. Losing the key means updates by USB only.
- **Versions.** `PROJECT_VER` (`MAJOR.MINOR.PATCH`); an image older than the
  running one is refused (`downgrade`), the same version may be reinstalled.
  Once the vault has moved to the 16 MB tail, so is an image older than the
  firmware that moved it (§6.1).
  The image must be a Keyra app (`project_name` "keyra").
- **Sources.** (a) `POST /api/update` with the image as the body (≤ one app
  partition, 3 MiB), streamed into the idle OTA partition. (b) `POST
  /api/update/check` → `{current, latest, newer, size, notes}` from the latest
  GitHub release of `CONFIG_KEYRA_UPDATE_REPO` (default `hasanalaaa/keyra`,
  asset `keyra-firmware.bin` for the default board `devkitc1`, else
  `keyra-firmware-<KEYRA_BOARD_ID>.bin`; needs home Wi‑Fi, else 409 `offline`); `POST
  /api/update/download` → 202 and Keyra fetches that asset itself over HTTPS
  (certificate bundle, redirects followed only to `https://`). The client
  never names a URL. GitHub's hourly limit on unauthenticated calls (HTTP 403
  or 429) is reported as `rate_limited`; a cut or oversized answer as
  `network`.
- **Staging.** Either way the image is checked (`esp_ota_end`: image and
  signature; then name and version) and becomes *staged*: written to the idle
  partition but not bootable. `state.update` (sessions only) =
  `{phase: receiving|staged|restarting|failed, source: upload|github, done,
  total, version, error}`. Errors: `bad_signature`, `bad_image`, `downgrade`,
  `too_large`, `offline`, `network`, `no_release`, `rate_limited`, `busy`,
  `flash_failed`.
- **Install.** `POST /api/update/apply` → 202 (with the staged `version`),
  presence op `update`; the press installs only that exact image (a staging
  generation is captured at apply; if another image was staged since, the
  press does nothing), sets the boot partition, and Keyra restarts ~2 s later,
  or once the button is released (the vault is locked by the restart). From
  the press until the restart the phase is `restarting`: uploads and
  downloads answer `busy` and apply `not_staged`, since the idle partition is
  now the boot one.
- **Probation.** The new image runs on probation
  (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`). After the API is up, a one-shot
  timer decides ~15 s later: if the vault mounted (`Ok`/`NotInitialized`) the
  image is kept; a vault it cannot read (`Corrupt` or any other vault error)
  sends it back to the previous image. A storage (flash/mount) error counts as
  healthy, since going back cannot fix the hardware. A crash or reset before
  the timer fires reboots still unconfirmed and the bootloader rolls back. If
  there is no previous image to roll back to, the image is kept rather than
  reboot-looping.
- **Releases.** `tools/release.sh` builds the release profile, signs it and
  publishes `v<version>` with `keyra-firmware.bin` plus the files for a first
  USB install; the notes are the version's CHANGELOG section.
  **Per board:** it also builds and signs every other board in
  `firmware/boards/boards.json` (`tools/build_boards.sh`) and uploads each as
  `keyra-firmware-<id>.bin`, plus `boards.json`. The default board's asset
  name never changes, so devices already in the field keep finding their
  updates; bootloader, partition table and `ota_data_initial.bin` are shared.
  A device does not check that an uploaded image was built for its board.

## 15. Activity log

Settings → **Activity** lists what happened on this Keyra, newest first:
unlocks (and how many wrong passphrases or recovery keys were tried before
each), locks and why, typing (account title, USB or Bluetooth), passwords
shown after a press, backups and restores, passphrase and recovery-key
changes, Bluetooth pairing opened or a device forgotten, trusted browsers
removed, accounts deleted. Never a password, a code or typed text.

- Stored in the vault as `activity.bin`, AES-256-GCM with the DEK (AAD
  `keyra/activity/v1`), so it can only be read — and only grows — while
  unlocked. Events that happen while locked are not written; wrong guesses are
  counted by the vault's persisted unlock-failure counter and logged with the
  next successful unlock. Not part of backups; a new setup or factory reset
  starts it empty.
- The last 200 events (oldest dropped; the record is capped at 16 KiB).
  Encoding: `keyra_api/src/activity.cpp` (host-tested).
- **Floods cannot erase it.** *Noise* is what a session, a token or a tag's
  URL can repeat without a press or the passphrase: `rotate_started`,
  `rotate_ended`, `agent_listed`, `agent_armed`, `agent_generated`,
  `tag_tapped`, `tag_refused`. At most 40 noise events are kept, and when
  room is needed (the 41st noise event, the 201st event, or the 16 KiB cap)
  the oldest noise goes first. `rotate_*`, `agent_listed`, `agent_generated`
  and `tag_refused` are also counted: one with the same kind, id, title and
  detail as one of the newest 16 events adds to that event's `n` (an event
  without one counts as 1), which moves to the end with the new time. So
  turning "change every password" on and off, listing or generating with a
  token, or tapping with a wrong secret cannot push an unlock, a reveal, a
  typing or a token's creation out of the log. The stored format is
  unchanged; this is only which events are kept.
- `GET /api/activity` (session) →
  `{events:[{kind, at, id?, n?, detail, title?}], max, aside?}`; `at` unix seconds
  (0 = clock unknown). Kinds: `unlock` (detail 0 passphrase, 1 recovery key),
  `failed_unlocks` (n), `lock` (detail 0 manual, 1 idle, 2 USB gone, 3
  Bluetooth host gone, 4 Keyra's button), `typed` / `text_typed` (detail 0
  USB, 1 Bluetooth), `revealed`, `backup`, `restore` (n; detail 1 = replace),
  `passphrase`, `recovery_created`, `recovery_removed`, `ble_pairing`,
  `ble_forgot`, `trusted_removed`, `entry_deleted`, `entry_burned` (§16),
  `rotate_started`, `rotate_ended` (§13.1), `token_created`, `token_revoked`,
  `agent_listed`, `agent_armed`, `agent_saved`, `agent_generated` (§17),
  `tag_created`, `tag_revoked`, `tag_tapped`, `tag_refused` (§18),
  `nvs_reset` (detail 0 no free pages, 1 newer NVS format; §5);
  `unknown` for a kind this firmware does not name.
- There is no endpoint to clear it: a borrowed or stolen session cannot hide
  what it did.
- **An unreadable log is never written over.** When `activity.bin` fails its
  check (or does not decode), the next event first renames it, byte for byte,
  to `activity.bad` and starts a new log; `GET /api/activity` then adds
  `aside: true` and the app says so. Only one is kept: if a second log turns
  unreadable while `activity.bad` exists, nothing more is logged (it is not
  overwritten). A read that fails for another reason (flash error) logs
  nothing and changes nothing. A new setup or factory reset removes both.
- `POST /api/unlock` and `/api/unlock/recovery` answer
  `{csrf, failedAttempts}`; the app warns once when it is above 0.

## 16. Delete after typing

An entry can delete itself after its password has been typed a set number of
times (one-time recovery codes, temporary passwords). `burnAfter` (0–99, 0 =
keep) is part of the entry: entry format 4 adds it as one byte after the
sequence (formats 1–3 still read, as 0), backups carry it when non-zero, and
`GET/POST/PUT /api/entries…` read and write it.

- Counted when Keyra types the password: `password`, `both`, or the last part
  of a sequence. Username, 2FA code, test and free text do not count.
- On the use that brings it to zero the entry file is removed and the
  activity log records `entry_burned` (id, title). Nothing is asked first —
  that was decided when the count was set; the account screen says how many
  uses are left.
- The use is taken before the first key is sent: the count saved, or on the
  last use the entry removed (and `entry_burned` logged). If the vault cannot
  record it, nothing is typed and the result is `failed`, so a one-time code
  never goes out while it could still be typed again.
- Typing still needs the press. A cancelled or expired action, and one refused
  before its first key (a character the layout cannot type, an empty field),
  uses nothing; one that fails after typing started (the computer went away
  mid-way) has used it.


## 17. Access tokens and the Agent Gate

Apps and AI agents may ask Keyra to type a login; they never read one. Design
and threat model: [research/TOKENS.md](research/TOKENS.md); the MCP server for
AI agents is `tools/keyra-mcp/`. This section is a contract the Android app and
NFC tags build on.

- **Token.** `keyra_` + 32 characters of RFC 4648 base32 (lowercase, no
  padding) = 160 bits from the hardware RNG, shown once at creation. Keyra
  stores only SHA-256 of the whole string, with its metadata, in the vault
  record `tokens.bin` (sealed with the DEK, AAD `keyra/tokens/v1`; plaintext
  format in `keyra_api/src/tokens.cpp`). A record this firmware cannot read
  (another format version, e.g. left by a newer firmware before a rollback, or
  damage) is never treated as empty or written over: every token call answers
  500 `unsupported_format` or `corrupt` until a firmware that reads it runs
  (`keyra_api/src/records.cpp`). Not part of backups; kept across
  passphrase changes and restores (scoped ids that no longer exist simply
  match nothing); gone with a new setup or factory reset. At most **8**.
- **Metadata.** `{id, name (1–48 bytes UTF-8), kind:"agent"|"app"|"extension" (§9.4),
  scope:"all"|[entry id…] (1–32), created, lastUsed}` (unix seconds, 0 =
  unknown/never; `lastUsed` is written at most once a minute).
- **Managing** (session + CSRF, like every other session route):
  - `GET /api/tokens` → `{tokens:[metadata…], max:8}`
  - `POST /api/tokens {name, kind, scope}` → 202 press (op `token_create`,
    §12.5a) → the same call again (same body) within 30 s → 201 `{token, …metadata}` (§12.5b).
    Checked before the press: 400 `invalid` (name, kind, scope; a scope id
    that is not an account), 409 `tokens_full`.
  - `DELETE /api/tokens/{id}` → 204 (no press; 404 `not_found`). Whatever the
    token has waiting for the button is withdrawn with it.
- **Using** — `/api/agent/…` with `Authorization: Bearer <token>`; no session
  cookie, no CSRF header. The `Origin` rule of §5 still applies to non-GET,
  widened for these routes only to browser extensions (`chrome-extension://…`,
  `moz-extension://…`, `safari-web-extension://…`, §9.4).
  Every call first answers:
  - 401 `locked` while the vault is locked (the hashes cannot be read);
  - 401 `invalid_token` (+ `WWW-Authenticate: Bearer`) for a malformed,
    unknown or revoked token;
  - 429 `rate_limited` `{retryAfterMs}` + `Retry-After` beyond **10 requests
    in any 10 s** per token (all unrecognised tokens share one more such
    budget). Once this unlock has read `tokens.bin`, a token whose hash it
    does not hold is refused against that shared budget before any flash
    read or GCM open (`records::loadFor`); only a token that may be stored
    is read and checked. A malformed one costs no hash either.
  Token requests do not count as user activity for auto-lock.

| Method & path | Kinds | Body → Response |
|---|---|---|
| GET `/api/agent/entries` | all | → `{entries:[{id, title, host}]}` for the entries in scope; `host` = the URL's host name only (lowercase, no scheme, user, port or path). Never usernames or secrets. |
| POST `/api/agent/type` | all | `{id, what:"username"\|"password"\|"both"\|"totp", target?, submit?, switchLang?, host?, anyHost?}` → 202 `{pending:Pending, expiresIn, requestId}` (§12.6a). Arms exactly like `POST /api/type` (same 60 s, press, targets §8.1, layout and Caps Lock rules, 409 `no_time` for a code without a clock); an id outside the scope → 404 `not_found` like an unknown one; 409 `busy` while anyone else's item waits; the token's own waiting item is replaced (ends `cancelled`). No sequences, test, probe or free text. **Extension tokens** must send `host` (the tab's host name, 1–253 visible ASCII characters; else 400 `invalid`); when the entry's URL host does not match it by the §9.4 host rule → 409 `host_mismatch`, unless `anyHost: true` — then the item is armed with `pending.host` = the page's host (normalised) and the activity entry names it. `host`/`anyHost` are ignored for other kinds. |
| GET `/api/agent/status` | all | `?requestId=` optional (§12.6a) → this token's last request, or the one named: `{state, request:"type"\|"save", id?, title?, what?, code?, expiresIn?, requestId?}`; a requestId not of this token → `{state:"none"}`. `state`: `none` (nothing, or too long ago), `armed` (waits for the press), `waiting` (a Bluetooth target still connecting, or typing/saving now), `typed`, `saved` (`id` = the new or updated entry), `cancelled` (long press, replaced, lock, revoke; `code:"superseded"` when this token's newer request replaced it), `expired`, `failed` (`code` = the §5 Result code, e.g. `no_usb`). |
| POST `/api/agent/cancel` | all | optional `{requestId}` (§12.6a) → 204, or 409 `not_cancelled` when nothing of this token (or not that request) waits; 409 `superseded` when that request had been replaced by a newer one of this token. |
| POST `/api/agent/save` | app, extension | `{title, url?, username?, password?, replace?}` (vault limits) → 202 `{awaiting:"button", op:"agent_save", mode:"create"\|"update", expiresIn, requestId}`. Without `replace` the press creates the entry (status `saved` with its `id`); a scoped token gets the new id added to its scope while there is room. With `replace: <entry id>` (`password` required, `title`/`url` ignored) the press sets that entry's password and, when a non-empty `username` was sent, its username; the old password goes to the entry's history (§9.3) and status is `saved` with that `id`. A `replace` id outside the scope or unknown → 404 `not_found`; an entry deleted before the press → status `failed`. 403 `forbidden` for an agent token. |
| POST `/api/agent/generate` | app, extension | Same body and answer as `POST /api/generate` (§9.1). The password is not stored: the app needs it for a sign-up form, and keeping it needs `/api/agent/save` (a press). 403 `forbidden` for an agent token. |
| POST `/api/agent/match` | extension | `{host, username?}` (`host` as for type) → `{entries:[{id, title, host, sameUser?}]}`: the entries in scope whose URL host matches `host` by the §9.4 host rule, in vault order, at most 20. `sameUser` only when `username` was sent: true when the entry's username equals it exactly (case-sensitive). Never usernames or secrets; passwords are never compared. Logged as the token's `agent_listed`, counted with its listings (§15), not one line per call. 403 `forbidden` for other kinds. |
| GET `/api/agent/targets` | app, extension | → `{usb, ble, default, pairing:{active, expiresIn}, bonds:[{addr, name, connected, os}]}` (since 0.4.2): where a type action can go. `usb` = a computer is on USB now; `ble` = Bluetooth is on; `default` = what an action without `target` uses (`"usb"`, a bond address, or null = nothing, §8.1); `bonds` as `GET /api/ble` (`connected` = linked now). The app sends one of these as `target` with `/api/agent/type`. 403 `forbidden` for an agent token. |
| POST `/api/agent/ble/pair` | app, extension | → 202 `{awaiting:"button", op:"ble_pair", cancel, requestId, expiresIn}` (since 0.4.2): exactly `POST /api/ble/pair` (§8.1), owned by the token: after the press Keyra is pairable for 120 s, which `targets.pairing` shows; same refusals (409 `ble_disabled`, `bonds_full`, 503 `ble_unavailable`, 409 `busy`). 403 `forbidden` for an agent token. |

- **The phone sees who asked.** `state.pending` (and the 202 above) carries
  `by: <token name>` when a token armed the action, `state.presence` the same
  `by` while a token's save or pairing waits (session only), and `host: <page host>`
  when an extension armed a login for a page it does not match (`anyHost`).
- **Owner.** Items a token arms belong to `token:<id>` in the §12.5a sense:
  never replaced by a browser and never replacing one; a long press, the
  phone's cancel, a lock or revoking the token ends them.
- **Activity log** (§15) kinds: `token_created` (title = name, detail 0
  agent / 1 app / 2 extension), `token_revoked` (title), `agent_listed` (id =
  token id, title = name, `n` = lists and matches, counted on one line as in
  §15), `agent_armed` (id = entry, title = token name, detail 0 username /
  1 password / 2 both / 3 code; for an extension's `anyHost` typing detail
  + 4 and title = `<token name> → <page host>`, the name shortened first so
  the host fits the 64-byte title), `agent_saved` (id = the new or updated
  entry, title = token name, detail 0 created / 1 updated),
  `agent_generated` (id = token id, `n` as for lists). The typing itself is
  the usual `typed`. Status and cancel calls are not logged; the token is
  never logged anywhere.

## 18. NFC tap tags

An NFC sticker holds a URL on Keyra; a phone that reads it (iPhone XS or newer
in the background, Android with NFC on) opens it, and while the phone is on
Keyra's network that arms **one account** for typing — exactly like
`POST /api/type`. It never shows or returns a secret. Design and threat model:
[research/NFC-TAGS.md](research/NFC-TAGS.md). Keyra has no NFC hardware.

- **Kinds.**
  - *Simple* (any NTAG213/215/216): `http://keyra.local/t/<id>/<secret>`,
    `<secret>` = 24 characters of RFC 4648 base32 (lowercase) = 120 bits from
    the hardware RNG. Keyra keeps only SHA-256 of the secret. Anyone who copies
    the URL can arm that account (never read it); the press is still needed.
  - *Secure* (NTAG 424 DNA, SUN/SDM, NXP AN12196):
    `http://keyra.local/t/<id>?p=<PICCData>&m=<SDMMAC>` — `p` = 32 hex digits
    of encrypted PICCData (AES-128 with the SDM meta-read key; plaintext tag
    byte `0xC7`, 7-byte UID, 3-byte SDMReadCtr LSB first, padding), `m` = 16
    hex digits of SDMMAC: the odd-numbered bytes of AES-CMAC(K<sub>S</sub>, empty
    input), K<sub>S</sub> = AES-CMAC(SDM file-read key, `3CC3 0001 0080 ‖ UID ‖
    SDMReadCtr`). Accepted only when the MAC matches, the UID equals the one
    bound by the first good tap, and the counter is **greater** than the last
    accepted one (each accepted counter is stored before arming: a URL never
    works twice). Both keys are random per tag and shown once.
- **Storage.** Vault record `tags.bin`, sealed with the DEK (AAD
  `keyra/tags/v1`; plaintext format in `keyra_api/src/tags.cpp`). At most
  **16**. An unreadable record is handled like `tokens.bin` (§17): 500
  `unsupported_format` / `corrupt`, never overwritten. Per tag: `{id, name (1–48 bytes UTF-8), kind:"simple"|"secure",
  entry, what:"username"|"password"|"both"|"totp", target:null|"usb"|bond
  address, created, lastUsed}`, plus the secret's hash (simple) or both AES
  keys, the bound UID and the last counter (secure). Not part of backups; kept
  across passphrase changes and restores (a tag whose account is gone answers
  404 `not_found`); gone with a new setup or factory reset.
- **Managing** (session + CSRF):
  - `GET /api/tags` → `{tags:[{id, name, kind, entry, what, target, created,
    lastUsed, bound?, counter?}], max:16}` — never a secret or key.
  - `POST /api/tags {name, kind, entry, what, target?}` → 202 press (op
    `tag_create`, §12.5a) → the same call again (same body) within 30 s (§12.5b) → 201 `{…metadata,
    url, keys?:{meta, file}}` (`url`: a simple tag's full URL with its secret,
    or a secure tag's template with zeros where the tag mirrors `p` and `m`;
    `keys`: 32 hex digits each, secure only), shown once. Checked before the
    press: 400 `invalid` (name, kind, what, an account that does not exist or
    lacks that field, target), 409 `ble_disabled`, 404 `not_found` (target),
    409 `tags_full`.
  - `DELETE /api/tags/{id}` → 204 (no press; 404 `not_found`). Whatever the tag
    has waiting for the button is withdrawn.
- **Tapping** — no session, no CSRF (the `Origin` rule of §5 applies):
  - `GET /t/<id>/<secret>`, `GET /t/<id>?p=…&m=…` → a small self-contained
    HTML page (no external assets; Arabic or English from the browser's
    language). **A GET changes nothing** (link previews fetch URLs). Its
    script removes the secret from the address bar, POSTs the tap, then polls
    the status and shows "Press Keyra's button" → "Typed".
  - `POST /api/tag/tap {id, secret}` or `{id, p, m}` → 202 `{state:"armed",
    title, what, expiresIn, ticket, requestId}` (§12.6a). Arms exactly like `POST /api/type` (same
    60 s, press, targets §8.1, layout and Caps Lock rules) with the tag's
    account, what and target; owner `tag:<id>` (§12.5a: never replaced by a
    browser, a token or another tag; replaces only its own item). Refusals:
    401 `locked` (the vault is locked: nothing can be checked), 401
    `invalid_tag` (unknown or revoked tag, wrong secret, wrong MAC, another
    chip), 409 `replayed` (a counter not above the last one), 429
    `rate_limited` `{retryAfterMs}` + `Retry-After` beyond **10 taps in any
    10 s** per tag (unknown tags and wrong secrets/MACs share one more such
    budget). Once this unlock has read `tags.bin`, an unknown tag id (or one
    of the other kind) is refused against the shared budget before any flash
    read or GCM open (`records::loadFor`). A known tag's budget is spent
    before its secret or MAC is checked and before anything is logged, so
    right, wrong and replayed taps all count and a flood past it costs no
    MAC check and no log write (only the record's read). 409 `busy`, 404 `not_found` (the account is gone), 400 `invalid`
    (it lost the field), 409 `no_time` (a code without a clock), 409
    `ble_disabled`.
  - `POST /api/tag/status {id, ticket, requestId?}` → `{state, code?, expiresIn?}` for that
    tap (a `requestId` that is not this tap's → `none`): `armed`, `waiting`, `typed`, `cancelled`, `expired`, `failed` (`code`
    = the §5 Result code), `none` (unknown ticket or too long ago).
  Taps are not user activity for auto-lock.
- **The phone sees who asked.** `state.pending.by` = the tag's name.
- **Activity log** (§15) kinds: `tag_created` (title = name, detail 0 simple /
  1 secure), `tag_revoked` (title), `tag_tapped` (id = entry, title = tag
  name, detail as `agent_armed`), `tag_refused` (id = tag id, title, detail 0
  wrong secret or MAC / 1 replayed / 2 another chip; `n` = how many, counted on
  one line per tag and reason as in §15). The typing itself is the usual `typed`. Secrets, keys and URLs are
  never logged.
