<div align="center">

<a href="#readme">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/brand/readme/banner-dark.svg">
    <img src="docs/brand/readme/banner-light.svg" width="100%" alt="Keyra: the password vault you can hold. It types only when you press its button.">
  </picture>
</a>

<h3>Your passwords stay on the device.<br>Keyra types them for you, only when you press its button.</h3>

<a href="https://hasanalaaa.github.io/keyra/">Website</a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="#how-it-works">How it works</a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="#quick-start">Quick start</a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="#security-model">Security</a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="#hardware">Hardware</a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="#faq">FAQ</a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="README.ar.md">العربية</a>
<br><br>

<a href="https://github.com/hasanalaaa/keyra/actions/workflows/ci.yml"><img alt="CI" src="https://img.shields.io/github/actions/workflow/status/hasanalaaa/keyra/ci.yml?branch=main&style=flat-square&label=CI&labelColor=3A3B40&color=16171A"></a>
<a href="https://github.com/hasanalaaa/keyra/releases"><img alt="Release" src="https://img.shields.io/github/v/release/hasanalaaa/keyra?style=flat-square&labelColor=3A3B40&color=16171A"></a>
<a href="LICENSE"><img alt="MIT" src="https://img.shields.io/badge/license-MIT-16171A?style=flat-square&labelColor=3A3B40"></a>
<a href="docs/HARDWARE.md"><img alt="ESP32-S3" src="https://img.shields.io/badge/ESP32--S3-ESP--IDF%206.0-16171A?style=flat-square&labelColor=3A3B40"></a>

</div>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/hero-dark.jpg">
  <img src="docs/images/hero-light.jpg" width="100%" alt="Keyra, a graphite stick with one ivory button and a blue light ring, on ivory paper">
</picture>
<p align="center"><sub>Concept render of a future enclosure. Today Keyra runs on a bare ESP32-S3 dev board: see <a href="#hardware">Hardware</a>.</sub></p>

---

<div dir="rtl">

## بالعربي

**Keyra** خزنة كلمات مرور صغيرة بحجم الـ USB، مبنية على لوحة ESP32-S3. تبقى كلماتك مشفّرة داخل الجهاز، وتديرها من متصفح هاتفك عبر شبكة الجهاز نفسه (`http://keyra.local`)، وعند الحاجة **يكتب Keyra اسم المستخدم وكلمة المرور** في الكمبيوتر كأنه لوحة مفاتيح، **ولكن فقط بعد أن تضغط زر الجهاز بيدك**. لا حساب، لا سحابة، لا إنترنت.

اقرأ الشرح كاملاً بالعربية: **[README.ar.md](README.ar.md)**

</div>

---

## Why Keyra

Most password managers live in the same computer and browser that attackers target. Keyra moves the secret somewhere else.

- **Your vault never lives on the computer.** Nothing is stored or synced there: the computer only sees a keyboard typing the one credential you chose, at the moment you chose. No clipboard, no app to install. (The optional browser extension only *asks* Keyra to type; it never holds a password.)
- **Malware cannot make it type.** Every action needs a physical press of the button on the device. No press, no typing.
- **No cloud, no account, no subscription.** The vault is encrypted on the device and managed over the device's own Wi-Fi. Nothing leaves your desk.
- **Works on any computer.** If it accepts a USB keyboard (a work laptop, a locked-down kiosk, a TV, a console), Keyra works there. Phones, tablets and computers without a free port can pair with it over Bluetooth. Nothing to install.
- **Open and cheap.** MIT licensed firmware for a development board that costs a few dollars. Read it, build it, change it.
- **Easy enough to use daily.** A phone-first app in Arabic and English, built to feel as simple as the password manager on your phone.

Keyra is a convenience-and-isolation device, not a magic shield. Read the [security model](#security-model) for exactly what it does and does not protect.

## How it works

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/brand/readme/how-it-works-dark.svg">
  <img src="docs/brand/readme/how-it-works-light.svg" width="100%" alt="Plug in, pick an account on your phone, press the button, it types">
</picture>

https://github.com/user-attachments/assets/99ea60c0-720a-45a1-a4e3-737aead647fd

<p align="center"><sub>The press, 8 s: blue while it waits, green once it has typed. Concept render.</sub></p>

1. **Plug in.** Connect Keyra's USB port to the computer. It shows up as a keyboard. (Or pair it once over Bluetooth: see below.)
2. **Join the Wi-Fi.** On your phone, join the network **Keyra-XXXX** and open **http://keyra.local**. (No sign-in sheet pops up; see the [FAQ](#faq).)
3. **Pick an account and what to type.** Unlock with your master passphrase, tap an account, and choose **Username**, **Password**, **Both** or **Code** (2FA).
4. **Press the button.** Click the login field on your computer, press Keyra's button, and it types. The LED flashes green and your phone says **Typed**.

A long press (1.5 seconds) cancels a pending action, or locks the vault if nothing is pending.

```mermaid
sequenceDiagram
    autonumber
    participant P as Your phone
    participant K as Keyra
    participant C as Computer
    P->>K: Type the password of "GitHub" (Wi-Fi, keyra.local)
    Note over K: Armed for 60 s. LED breathes blue.
    Note over K: You press the button
    K->>C: Types it as a USB or Bluetooth keyboard
    K-->>P: Typed
    Note over C: The computer never sees the vault
```

**Bluetooth.** In **Device → Bluetooth**, tap **Pair a new device** and press Keyra's button. For the next 2 minutes Keyra shows up as a keyboard in your phone's, tablet's or computer's Bluetooth settings, and its light pulses cyan; pick it there. After that, **Type into: Auto** types over USB when Keyra is plugged in and otherwise into the Bluetooth device you used last (or pick one in the account sheet). Keyra connects to it only for the action, and the Ready screen tells you which device it is.

## Features

| | |
|---|---|
| **Types like a keyboard** | USB and Bluetooth keyboard. Handles Caps Lock and always releases keys, even on errors. |
| **Any input language** | Tell Keyra each computer's system once: on Windows it types character codes that ignore the active language; on a Mac or iPhone in Arabic it switches to English, types, and switches back. |
| **Updates over Wi-Fi** | **Device → Firmware update** checks GitHub for a new version and installs it after a press of Keyra's button. Only firmware signed with Keyra's release key is accepted, never an older version, and a version that fails to start rolls back by itself. |
| **Passkeys and security key (USB)** | Keyra is also a FIDO2/U2F security key: create and use passkeys, or use it as a second factor, on sites that support security keys. Press the button when the light double-blinks white. Up to 50 passkeys, listed in **Security → Passkeys**. Optional security key PIN (set from the computer), `hmac-secret` and `credProtect`; passkeys travel in encrypted backups by default. Not FIDO certified; see [docs/FIDO.md](docs/FIDO.md). |
| **Browser extension (optional)** | Keyra Companion for Chrome 116+, Edge, Brave, Opera, Vivaldi and Firefox 128+: a Keyra key in login fields lists the logins for that site, warns before typing a login on another site, fills a strong password from Keyra in sign-up forms and offers **Save to Keyra?** afterwards. Connects with one press; never sees a stored password. See [extension/README.md](extension/README.md). |

<details>
<summary><b>All features</b> (activity log, password health, passkeys, NFC tags, recovery key, generator, import, backup and more)</summary>
<br>

| | |
|---|---|
| **Delete after typing** | Mark an account to delete itself after its password is typed once (or a set number of times): one-time recovery codes and temporary passwords clean themselves up. |
| **Activity log** | **Security → Activity** shows unlocks, wrong passphrase attempts, locks and why, what was typed and when, backups and more. Encrypted on Keyra, never a password, and it can't be cleared from the app. |
| **Password health** | **Security → Password health** lists reused, weak and year-old passwords. Keyra checks them itself; only the list of accounts reaches the phone, never a password. |
| **Bluetooth keyboard** | Bluetooth LE (HID over GATT) for phones, tablets and computers, with the same typing engine. Pairing only opens for 2 minutes after a button press; up to 4 devices; forget any of them from the app. |
| **Android app (optional)** | Keyra for Android (build it from `android/`): autofill suggestions that ask Keyra to type (you still press the button), **Save to Keyra**, and a password generator. It never receives a stored password. See [android/README.md](android/README.md). |
| **Access tokens and AI agents** | **Device → Apps and agents** makes revocable tokens for the Android app, the browser extension or an AI agent. A token can list account names and ask Keyra to type or save, never read a password, and every action still waits for your press. [`tools/keyra-mcp`](tools/keyra-mcp/README.md) lets an MCP client such as Claude Code log in this way. |
| **NFC tags** | **Device → NFC tags** makes stickers: tap one with your phone to get one account ready to type, then press Keyra's button. NTAG 424 DNA tags cannot be cloned. |
| **Recovery key** | Optional. **Security → Recovery kit** makes a key you can print or split into shares; it opens the vault again if you forget the passphrase. |
| **Reveal only after a press** | By default passwords, 2FA secrets and backups reach the phone only after you press Keyra's button, so a stolen browser session reads nothing. |
| **Lock when unplugged** | The vault locks about a second after the USB computer is unplugged or goes to sleep (on by default); optionally also when the Bluetooth device disconnects. |
| **Phone-first web app** | Installable to the home screen. Search, favorites, recents and a strength meter. |
| **Password generator** | Keyra makes new passwords with its hardware random generator: 8 to 128 characters, choose a–z / A–Z / 0–9 / symbols, minimum numbers and symbols, avoid look-alikes. Shows the exact strength in bits. Type it, type it twice (for "confirm password" fields), copy it, or save it. |
| **Password history** | Changing a password keeps the old one: the last 10, with dates, inside the encrypted account. Reveal or copy any of them. |
| **Type any text** | Keyra as a remote keyboard: type up to 256 characters (a Wi-Fi key, a one-off code) after a button press. Keyra forgets the text right after. |
| **Arabic and English** | Full RTL support, auto-detected, switchable at any time. |
| **2FA codes** | Built-in TOTP (SHA-1/256/512, 6 or 8 digits, 30 or 60 seconds). Keyra can type the code too. Add the key by pasting a setup key or `otpauth://` link, or with **Scan QR from a photo**. |
| **Encrypted vault** | PBKDF2-HMAC-SHA256 (about 1.2 s on the device) and per-entry AES-256-GCM. |
| **Unlock rate limiting** | Failed attempts are counted before the key derivation runs; power-cycling does not reset the delay. |
| **Import** | Move from Apple Passwords, Chrome, Bitwarden or 1Password CSV exports, or move 2FA keys from a Google Authenticator export QR. |
| **Encrypted backup** | A passphrase-protected JSON file (format version 3) with accounts, password history and, by default, passkeys; restore by merging or replacing. Older backup files still import. |
| **Physical confirmation** | Typing, passkey and security-key sign-ins, setup, Wi-Fi changes, Bluetooth pairing, firmware installs, saves from apps, deleting an account or passkey, changing the recovery key and factory reset all need a button press. |
| **Home Wi-Fi (optional)** | Keyra can join your home network so `keyra.local` opens from any device on it. Each new browser there is approved once with the button. |
| **Status LED** | Locked, ready, typing, success and error, readable at a glance. |
| **Auto-lock** | Locks after idle (1 to 120 minutes) and zeroizes keys in RAM. |
| **No lock-in** | Standard formats, open protocol ([docs/SPEC.md](docs/SPEC.md)), MIT license. |

</details>

## Screenshots

| Accounts | Ready: press the button | Typed | Security |
|:--:|:--:|:--:|:--:|
| <picture><source media="(prefers-color-scheme: dark)" srcset="web/screenshots/vault-en-dark.png"><img src="web/screenshots/vault-en.png" width="200" alt="Accounts"></picture> | <picture><source media="(prefers-color-scheme: dark)" srcset="web/screenshots/ready-en-dark.png"><img src="web/screenshots/ready-en.png" width="200" alt="Ready: press the button"></picture> | <picture><source media="(prefers-color-scheme: dark)" srcset="web/screenshots/typed-en-dark.png"><img src="web/screenshots/typed-en.png" width="200" alt="Typed"></picture> | <picture><source media="(prefers-color-scheme: dark)" srcset="web/screenshots/security-en-dark.png"><img src="web/screenshots/security-en.png" width="200" alt="Security"></picture> |

| Type | Device | Search finds settings too | Typing to |
|:--:|:--:|:--:|:--:|
| <picture><source media="(prefers-color-scheme: dark)" srcset="web/screenshots/typing-en-dark.png"><img src="web/screenshots/typing-en.png" width="200" alt="Type"></picture> | <picture><source media="(prefers-color-scheme: dark)" srcset="web/screenshots/settings-en-dark.png"><img src="web/screenshots/settings-en.png" width="200" alt="Device"></picture> | <picture><source media="(prefers-color-scheme: dark)" srcset="web/screenshots/search-actions-en-dark.png"><img src="web/screenshots/search-actions-en.png" width="200" alt="Search finds settings too"></picture> | <picture><source media="(prefers-color-scheme: dark)" srcset="web/screenshots/target-en-dark.png"><img src="web/screenshots/target-en.png" width="200" alt="Typing to"></picture> |

<p align="center"><img src="web/screenshots/vault-desktop-dark.png" width="85%" alt="Desktop layout, Arabic, dark"></p>

Arabic (right-to-left) and English, light and dark, phone and desktop — all generated from the real app by `npm --prefix web run e2e` (every screen is in [web/screenshots](web/screenshots)).

## Security model

<img src="docs/images/press.jpg" width="100%" alt="A finger presses Keyra's button while its light ring glows blue">

The short version. The full threat model, cryptographic design and rate-limit schedule are in **[SECURITY.md](SECURITY.md)**.

**What Keyra does**

- Encrypts every entry with AES-256-GCM under a random data key, itself protected by a key derived from your passphrase (PBKDF2-HMAC-SHA256, calibrated to about 1.2 s).
- Rate-limits unlock attempts and counts them durably.
- Types only after a physical button press. The computer never gets a storage or network channel from Keyra.
- Signs passkey and security-key requests only while unlocked and after a button press; passkey keys are encrypted with the vault key ([docs/FIDO.md](docs/FIDO.md)).
- Lets a new Bluetooth device pair only during a 2-minute window opened by a button press; the rest of the time only already-paired devices can even connect.
- Keeps decrypted data in RAM only while unlocked, and zeroizes it on lock. It also locks by itself when the USB computer is unplugged or sleeps.
- Shows passwords, 2FA secrets and backups on the phone only after a button press (**Protect reveal**, on by default), so a stolen browser session cannot read them. Deleting an account or passkey, and changing the recovery key, always need a press.
- Gives apps, the browser extension and AI agents arm-only tokens: they can ask Keyra to type or save, never read, and each action needs a press.
- Lets you set a recovery key (optional). Without one, a forgotten passphrase cannot be recovered; with one, it opens the vault again.

**What it does not do (honest limits)**

- **The phone link is plain HTTP over WPA2**, not TLS. Someone who knows your Keyra Wi-Fi password and is on the network can observe the traffic. Keep the Wi-Fi password private.
- **No secure element.** With physical access to the board, an attacker can dump the flash and guess your passphrase offline. Use a long passphrase.
- **Flash encryption and secure boot are optional** and off by default. They are irreversible eFuse steps ([docs/HARDWARE.md](docs/HARDWARE.md#optional-hardening-irreversible)).
- **Keyra has not been independently audited.**
- A keylogger on the computer can still see what Keyra types, as with any keyboard.
- **The security key is not FIDO certified** and uses self attestation; without a secure element its keys are as safe as your passphrase. Unless you set a security key PIN (from the computer), "user verification" means Keyra is unlocked, not a PIN or fingerprint for each sign-in.
- **Bluetooth pairing is "Just Works"** (Keyra has no screen to show a code). Someone within radio range during the 2-minute pairing window could pair their own device, or try to sit in the middle of yours. Pair where you can see who is around, and check the device list afterwards. Details in [SECURITY.md](SECURITY.md#bluetooth).

If you need to report a vulnerability, please use a **private GitHub Security Advisory** as described in [SECURITY.md](SECURITY.md#reporting-a-vulnerability).

## Hardware

<img src="docs/images/desk.jpg" width="100%" alt="Keyra plugged into a laptop on a desk, its light ring glowing blue">
<p align="center"><sub>Concept render. The board you can build today is described below.</sub></p>

Keyra runs on a stock **ESP32-S3** dev board with at least **8 MB flash**. No soldering.

| | |
|---|---|
| **Reference board** | ESP32-S3-DevKitC-1 **N16R8** (PSRAM is optional) |
| **Button** | GPIO0 (the board's **BOOT** button) |
| **Status LED** | WS2812 on **GPIO38** (DevKitC-1 v1.1) or **GPIO48** (v1.0), set with `CONFIG_KEYRA_LED_GPIO` |
| **USB** | Plug the board's native **USB** port into the computer (not the UART port) |

Pin details, flashing options and the optional hardening steps: **[docs/HARDWARE.md](docs/HARDWARE.md)**.

### Enclosure

<p align="center"><img src="hardware/enclosure/previews/Cable.jpg" width="70%" alt="The printed Keyra case: a big mechanical button with a light ring, and the Contour debossed in the lid"></p>

A printable case for the dual USB-C YD-ESP32-S3 board: five parts, a big mechanical button that presses the board's own BOOT switch, a clear ring that carries the LED's light around it, and the Contour debossed in the lid. No screws, no extra electronics. Cable and USB-C dongle versions, the parametric OpenSCAD source and print settings: **[hardware/enclosure](hardware/enclosure)**. A vented version with a steadier button, not printed yet: **[Keyra Air](hardware/enclosure/air)**.

## Quick start

### Option A: flash a prebuilt release

1. Download the release files from the [Releases page](https://github.com/hasanalaaa/keyra/releases): `bootloader.bin`, `partition-table.bin`, `ota_data_initial.bin`, `keyra-firmware.bin`, `flash-offsets.txt` and `SHA256SUMS`.
2. Put the board in download mode (hold **BOOT**, plug in the **USB** port, release **BOOT**), or use the **UART** port, which needs no button.
3. Flash with [esptool](https://docs.espressif.com/projects/esptool/en/latest/) (the offsets are in `flash-offsets.txt`, one of the release files):

```sh
esptool.py --chip esp32s3 -p <PORT> --before default-reset --after hard-reset \
  write_flash --flash-mode dio --flash-size 8MB --flash-freq 80m \
  0x0 bootloader.bin 0x8000 partition-table.bin 0xf000 ota_data_initial.bin 0x20000 keyra-firmware.bin
```

That is needed once. After it, **Device → Firmware update** installs new versions over Wi-Fi (Keyra on your home network): it checks the [Releases page](https://github.com/hasanalaaa/keyra/releases), downloads, verifies the signature and installs after a press of Keyra's button.

### Option B: build from source

You need [ESP-IDF 6.0.x](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/get-started/) installed and exported in your shell (CI uses v6.0.2).

```sh
git clone https://github.com/hasanalaaa/keyra.git
cd keyra/firmware

# Release build: plain keyboard, logging off. Recommended for daily use.
idf.py -B build-release -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.release" build
idf.py -B build-release -p <PORT> flash

# Dev build: adds a USB serial log port and the 1200-baud reboot-to-ROM hook.
idf.py build
idf.py -p <PORT> flash monitor
```

The built web app is committed in `firmware/components/keyra_api/www/`, so you do **not** need Node.js to build the firmware. To rebuild the web app and refresh those files:

```sh
npm --prefix web ci && npm --prefix web run build
```

### First-time setup

1. Plug Keyra's **USB** port into a computer.
2. On your phone, join Wi-Fi **Keyra-XXXX** (the last four characters of the board's address). The factory password is **`keyra1234`**, and it is public. Setup makes you change it.
3. Open **http://keyra.local** (or `http://192.168.4.1`). Tap **Share, then Add to Home Screen** to make it one tap next time.
4. Follow the three steps: choose a **master passphrase** (10 characters or more; longer is better), choose a **new Wi-Fi password**, then **press the button on Keyra** to prove you are holding it.
5. Add accounts, or import a CSV from your current password manager (delete the CSV afterwards, it is unencrypted).

### Home Wi-Fi (optional)

Keyra can also join your home network, so you can open it from any phone or laptop at home without switching Wi-Fi.

1. In **Device → Home Wi-Fi**, turn on **Use home Wi-Fi** and pick your network. Keyra only joins password-protected (WPA2/WPA3) networks.
2. Enter the network's password, tap **Join**, then **press Keyra's button**. The sheet shows **Connected**, Keyra's address on your network and the signal strength.
3. From any device on that network, open **http://keyra.local**. If a device cannot resolve `.local` names, use the address shown in the sheet.
4. The first time each browser unlocks Keyra through the home network, Keyra asks you to **press its button to trust that browser**. Trusted browsers (up to 8) are listed in **Device → Trusted browsers**, where you can remove them. Removing one signs it out.

### Updating

1. Join Keyra to your home Wi-Fi (see above): checking for updates needs the internet.
2. Open **Device → Firmware update** and tap **Check for updates**.
3. If a newer version is listed, tap **Download and install**, then **press Keyra's button** when the sheet asks. Keyra restarts with the new version; unlock it again.

Your accounts stay as they are (the vault has its own storage). Keyra accepts only firmware signed with Keyra's release key, never an older version, and if the new version fails to start it goes back to the previous one by itself. Without home Wi-Fi, **Install from a file** takes a downloaded `keyra-firmware.bin`.

### New password for a website

1. On the website's sign-up or change-password page, open Keyra's **Type** tab and tap **Generate password**. Keyra makes a password (20 characters by default; the sheet remembers your settings in this browser).
2. Click the website's first password field, tap **Type twice**, then **press Keyra's button**. Keyra types the password, presses Tab, and types it again into the confirm field.
3. Tap **Save**: **New account** opens a filled-in form, or **Update an account** replaces that account's password. The old password stays in the account's **Password history**.

To type something that isn't saved in Keyra, open the **Type** tab, then **Type text**, enter up to 256 characters, tap **Type it** and press the button. **Type it twice** can put a Tab or an Enter between the two copies.

**Keep Keyra's own Wi-Fi on** is on by default. Turn it off and Keyra's own Wi-Fi switches off about 15 seconds after Keyra joins your home network; it comes back if the home network has been unavailable for 60 seconds, or 30 seconds after power-up if Keyra has not joined by then, so Keyra stays reachable. Keyra has one radio: its own Wi-Fi moves to your home network's channel, and phones joined to it may reconnect once. While home Wi-Fi is connected, Keyra sets its clock from the internet (NTP), so 2FA codes work without a phone having set the time.

### NFC tags

Stick an NFC tag on your desk; tapping it with your phone gets one account ready to type, and you press Keyra's button. The phone must be on Keyra's network (its own Wi-Fi or your home network), and Keyra must be unlocked.

1. In **Device → NFC tags**, tap **New tag**, pick the account, what to type and **Any NFC tag**, tap **Create tag** and press Keyra's button.
2. On iPhone, open **NFC Tools → Write → Add a record → URL**, paste the link Keyra shows (once), tap **Write** and hold the tag near the top of the phone. NXP TagWriter works too.
3. Tap the tag: Safari opens a small Keyra page that says **Press Keyra's button**. Press it and Keyra types.

Anyone who copies a simple tag's link can ask Keyra to type that account (never see it), so your press is still the check. An **NTAG 424 DNA** tag can't be copied: choose it in step 1 and set the keys and SDM offsets Keyra shows in NXP TagWriter. Details: [docs/research/NFC-TAGS.md](docs/research/NFC-TAGS.md).

### Browser extension

<p align="center"><img src="extension/screenshots/menu-en.png" width="49%" alt="Keyra key in a login field with the site's logins"> <img src="extension/screenshots/press-en-dark.png" width="49%" alt="Press Keyra's button card"></p>

1. Build it (`npm --prefix extension ci && npm --prefix extension run build`) and load `extension/dist/chrome` in `chrome://extensions` (Developer mode → **Load unpacked**; Chrome 116+, Edge, Brave, Opera and Vivaldi), or `extension/dist/firefox` in Firefox 128+'s `about:debugging`. Safari is not shipped.
2. Click the Keyra button in the toolbar, enter Keyra's address and click **Connect**. A Keyra tab opens: unlock, tap **Create token** and **press Keyra's button**. The tab closes by itself.
3. On a website, click into the login field and then the small Keyra key: pick the login and **press Keyra's button**. After a sign-up or a password change, the extension asks **Save to Keyra?** or **Update the password?** — again a press.

Only logins for the page's own site are offered; choosing one for another site shows a warning that names both. Install, privacy and permissions: [extension/README.md](extension/README.md).

## Project layout

```
keyra/
├── firmware/                  ESP-IDF 6.0 project (C++17)
│   ├── main/                  app_main: wiring only
│   ├── components/
│   │   ├── keyra_vault/       crypto, encrypted storage, TOTP, backup (host-tested)
│   │   ├── keyra_hid/         typing engine over USB (TinyUSB) or Bluetooth, dev CDC port
│   │   ├── keyra_ble/         Bluetooth LE keyboard (NimBLE, HID over GATT), pairing and bonds
│   │   ├── keyra_fido/        USB security key: CTAPHID, CTAP2 + U2F, passkeys (host-tested)
│   │   ├── keyra_io/          button (GPIO0) and RGB status LED
│   │   ├── keyra_net/         Wi-Fi access point, DNS, mDNS (keyra.local)
│   │   └── keyra_api/         HTTP server, REST API, sessions, pending-action state machine
│   ├── test/host/             host test runner (CMake + ctest, no board needed)
│   ├── partitions.csv         8 MB layout: 2 app slots + LittleFS vault
│   └── sdkconfig.defaults / sdkconfig.release   dev and release profiles
├── web/                       Preact + TypeScript app, built into one gzipped file
├── android/                   Keyra for Android: autofill and save through access tokens (Kotlin)
├── extension/                 Keyra Companion: browser extension (Manifest V3; Chrome, Edge, Brave, Opera, Vivaldi, Firefox)
├── tools/
│   ├── keyra-mcp/             MCP server: lets an AI agent ask Keyra to type a login
│   ├── release.sh             build, sign and publish a release
│   ├── sign_release.sh        sign a firmware image for network updates
│   ├── ci_local.sh            the CI jobs, run locally
│   └── devctl.py, fido_harness.py   flash/reset/log; python-fido2 vs. the FIDO core
├── docs/                      SPEC.md, DESIGN.md, HARDWARE.md, FIDO.md, IMAGE_PROMPTS.md, images/
│   ├── brand/                 logo, colours, type and motion (BRAND.md), README art
│   └── research/              design notes: tokens, NFC tags, host matching, passkey backup, roadmap
└── .github/                   CI, issue and PR templates
```

[docs/SPEC.md](docs/SPEC.md) is the contract between firmware and web app (REST API, behavior, security model). [docs/DESIGN.md](docs/DESIGN.md) is the design system.

## Development

```sh
# Host tests: vault, TOTP, key map, action state machine, FIDO core. No board needed.
# Requires CMake, a C++17 compiler and OpenSSL 3 headers (libssl-dev, or openssl@3 on Homebrew).
cmake -S firmware/test/host -B build/host && cmake --build build/host && ctest --test-dir build/host

# The FIDO core against python-fido2's client and server (fake HID link, no board)
python3 -m venv .venv && .venv/bin/pip install fido2==2.3.0
.venv/bin/python tools/fido_harness.py build/host/keyra_fido/fido_harness

# Web: typecheck and unit tests
npm --prefix web ci
npm --prefix web run typecheck
npm --prefix web test

# Web UI without a board: a mock of the device API (demo passphrase: keyra demo vault)
npm --prefix web run mock

# End-to-end run in a headless browser (Playwright); regenerates the screenshots
npm --prefix web run e2e

# Browser extension: typecheck, unit tests, build, and an end-to-end run in Chromium
npm --prefix extension ci
npm --prefix extension run typecheck && npm --prefix extension test && npm --prefix extension run build
npm --prefix extension run e2e
```

CI runs the host tests, the web checks and both firmware profiles on every push and pull request; `tools/ci_local.sh` runs the same jobs locally. See [CONTRIBUTING.md](CONTRIBUTING.md).

## Roadmap

Ideas, not promises. Priorities follow what real users on real boards report.
The current work plan, with what is done and what comes next, is in [docs/research/ROADMAP.md](docs/research/ROADMAP.md).

- [x] 0.1: encrypted vault, USB typing, phone app (EN/AR), TOTP, import, backup, CI
- [x] 0.2.0: Bluetooth LE keyboard, USB passkeys / FIDO2 + U2F security key, over-the-air firmware updates (signed, with rollback)
- [x] 0.3.0: security key PIN (ClientPIN, separate from the master passphrase), `hmac-secret` and `credProtect`, passkeys in encrypted backups (format version 3)
- [x] 0.3.0: Android app, Keyra Companion browser extension, access tokens and the agent gate (`tools/keyra-mcp`), NFC tap tags
- [x] Board matrix and a prebuilt image for each of seven boards (0.4.5; [docs/HARDWARE.md](docs/HARDWARE.md); hardware-tested so far: YD-ESP32-S3)
- [x] Browser-based flashing for every board from [the website](https://hasanalaaa.github.io/keyra/)
- [x] Printable enclosure ([hardware/enclosure](hardware/enclosure))
- [x] A purpose-built PCB, designed and ready to order: [Keyra Stick](hardware/pcb/keyra-stick) (not yet built)
- [ ] Independent security review (an internal review and its fixes shipped in 0.4.5: [docs/research/SECURITY-REVIEW-2026-10.md](docs/research/SECURITY-REVIEW-2026-10.md))

## FAQ

<details>
<summary><b>Why doesn't my phone show a "sign in to Wi-Fi" popup?</b></summary>

On purpose. Keyra answers your phone's connectivity checks as "online" so the phone joins like any normal network and does not open a cramped captive-portal sheet (which often cannot run the app properly or keep cookies). Just open **http://keyra.local** in your regular browser. If that name does not resolve, use `http://192.168.4.1`.

</details>

<details>
<summary><b>My computer is in Arabic (or another language). Will Keyra type the right characters?</b></summary>

Yes, once Keyra knows the computer's system (Device → Keyboard, Device → Bluetooth per device; iPhones, iPads and Macs are recognised when they pair). On **Windows** it types each character as an Alt code, which comes out the same in every input language. On a **Mac, iPhone or iPad**, set "Its language now" to Arabic under "Type into": Keyra presses Ctrl+Space to switch to English, types, and switches back. On **Android**, set the physical keyboard "Keyra" to English (US) once. No keyboard can *read* a computer's language, which is why Apple hosts need that one tap. Characters a layout cannot type are refused with a clear message, never typed wrong.

</details>

<details>
<summary><b>Can Keyra type into my phone or tablet?</b></summary>

Yes, over Bluetooth. Pair it once from **Device → Bluetooth** (see [How it works](#how-it-works)). iPhone and iPad hide their on-screen keyboard while any Bluetooth keyboard is connected, so by default (**Connect: When typing**, recommended) Keyra connects only for each action: it shows "Connecting to your device…" for a moment, types after your press, and lets go about 20 seconds later. Choose **Always** if you prefer instant typing and do not mind the hidden on-screen keyboard. The account sheet's **Type into** picker chooses USB or a paired device; this browser remembers the choice.

</details>

<details>
<summary><b>I forgot my master passphrase. Can I recover my passwords?</b></summary>

Only with a recovery key you made earlier (**Security → Recovery kit**; make one while you still remember the passphrase). On the unlock screen choose **Use recovery key**, enter it and pick a new passphrase. Without a recovery key, no: that is the point of encryption, and there is no backdoor. You can **erase the device and start over**: on the unlock screen choose **Forgot passphrase?**, then press Keyra's button to confirm. All accounts are deleted. Restore from a backup if you have one.

</details>

<details>
<summary><b>Is it safe to type a password with a button press? What if the wrong window is focused?</b></summary>

The action is armed for 60 seconds and runs once on the press. Click the right field first. A long press cancels.

</details>

<details>
<summary><b>Why HTTP and not HTTPS?</b></summary>

A device on its own network cannot get a certificate that browsers trust without installing something on each phone, and a browser warning teaches people to ignore warnings. The link is protected by WPA2 and a private Wi-Fi password instead. This is a real limit: see [SECURITY.md](SECURITY.md).

</details>

<details>
<summary><b>Can I add a 2FA key from a QR code?</b></summary>

Yes. In the account form, tap **Scan QR from a photo**, then take a photo of the QR or choose a saved picture. The picture is decoded inside your phone's browser; it is never sent to Keyra or anywhere else. Keyra's page is plain HTTP, so browsers do not allow a live camera view there, hence the photo. Plain `otpauth://totp/…` QR codes fill the 2FA field (and the name and user name if they are empty). For Google Authenticator, use **Import**, then **Google Authenticator export**: it lists the accounts in the export QR (several QR codes for big exports, one scan each) and either adds them as new accounts or adds the key to existing accounts that match by name and user name. Keyra only makes time-based codes, so counter-based (HOTP) entries, MD5 and unusual digit counts or periods are rejected or skipped with a message. Delete any photo or screenshot of the QR afterwards: it holds your keys unencrypted.

</details>

<details>
<summary><b>Do I need an internet connection?</b></summary>

No. Keyra creates its own Wi-Fi network, and your phone does not need internet while connected to it (it may keep using mobile data for other apps). If you turn on home Wi-Fi, Keyra uses the internet, on your home network only, for the time (NTP) and to check for and download firmware updates from GitHub when you ask it to, and for nothing else; your vault never leaves the device.

</details>

<details>
<summary><b>Do I still need Keyra's own Wi-Fi once home Wi-Fi works?</b></summary>

Not for everyday use at home: open http://keyra.local on your home network instead. Keyra's own Wi-Fi is still useful. It is how you set Keyra up and how you reach it when the home network is down (with **Keep Keyra's own Wi-Fi on** turned off, it comes back after a minute without the home network). It is also the safer way to unlock on a network you do not fully trust, because traffic on it is visible only to devices that know Keyra's Wi-Fi password (see [SECURITY.md](SECURITY.md#home-wi-fi-optional)). If you never want it while at home, turn **Keep Keyra's own Wi-Fi on** off.

</details>

<details>
<summary><b>Can the computer read my vault?</b></summary>

Keyra presents a keyboard and a security key to the computer. It has no storage interface and no network path to it. The computer sees what gets typed, and it can ask the security key to sign a website's challenge, which needs your button press; it can never read the vault or a key. Over Bluetooth a paired device sees a keyboard, Keyra's name and maker, and a battery level, nothing more.

</details>

<details>
<summary><b>Is Keyra a YubiKey replacement?</b></summary>

No. Keyra can create and use passkeys and act as a security key over USB, and for many personal accounts that works well. But a YubiKey keeps its keys in a secure chip that cannot be read out, is FIDO certified, asks for its PIN on every sign-in, and works over NFC. Keyra has no secure chip (its keys are as safe as your passphrase and the flash encryption setting), is not certified, treats "unlocked" as user verification unless you set an optional security key PIN, and works only by USB (phones need a USB connection). Some sites, mostly corporate ones, refuse uncertified keys. Register a second key or keep another sign-in method on every account. Details in [docs/FIDO.md](docs/FIDO.md).

</details>

<details>
<summary><b>Which passkey sites work?</b></summary>

Any site that accepts a USB security key or "passkey on a security key", in Chrome, Edge, Safari or Firefox on macOS, Windows and Linux. Passkeys need Keyra plugged in and unlocked; keep the phone app handy to unlock it. Encrypted backups carry the passkeys too (Security → "Passkeys in backups", on by default), so a restored Keyra signs in where the old one did.

</details>

<details>
<summary><b>What does it cost?</b></summary>

A compatible ESP32-S3 board is usually a few dollars to about ten.

</details>

## Contributing

Bug reports, hardware test reports, translations and pull requests are welcome. Start with [CONTRIBUTING.md](CONTRIBUTING.md) and the [Code of Conduct](CODE_OF_CONDUCT.md). For security issues, use a private advisory ([SECURITY.md](SECURITY.md)).

## License

[MIT](LICENSE) © 2026 hasanalaaa. Third-party components keep their own licenses (ESP-IDF, TinyUSB, LittleFS, cJSON, Preact). The app and the wordmark use [Readex Pro](https://fonts.google.com/specimen/Readex+Pro) (SIL OFL 1.1). Logo and brand: [docs/brand/BRAND.md](docs/brand/BRAND.md).
