# Security

Keyra stores secrets, so this document says plainly what it protects, how, and
where it does not. If you find a problem, see [Reporting a vulnerability](#reporting-a-vulnerability).

## Summary

| Question | Answer |
|---|---|
| Are my passwords encrypted at rest? | Yes. Every entry is AES-256-GCM encrypted with a random data key that your passphrase protects. |
| Can someone with the device guess my passphrase offline? | Yes, if they dump the flash, at the speed of PBKDF2 on their hardware. Use a long passphrase. |
| Is the phone-to-device link encrypted by TLS? | No. It is plain HTTP over the device's own WPA2 Wi-Fi, or over your home network if you turn on home Wi-Fi. |
| Can other devices on my home network reach Keyra? | Only if you turn on home Wi-Fi. They can load the page, but unlocking from a new browser there also needs a press of Keyra's button. |
| Can malware on the computer make Keyra type? | No. Every typing action needs a physical button press. |
| Can malware on the computer read the vault? | Not through Keyra. It sees only what is typed into it, like any keyboard input. |
| Can someone who steals my phone's browser session read my passwords? | Not by default. With **Protect reveal with Keyra's button** on (the default), passwords, 2FA secrets and backups reach the phone only after a press. See [Physical confirmation](#physical-confirmation). |
| What if I forget my passphrase? | Without a recovery key the vault cannot be opened; erase the device and restore a backup. If you made a **recovery key**, it opens the vault again. See [Forgotten passphrase](#forgotten-passphrase-and-the-recovery-key). |
| Can malware on the computer use my passkeys? | Only with your button press while Keyra is unlocked and its light double-blinks white. It can start a request and hope you press for it. See [Passkeys and security key](#passkeys-and-security-key-usb). |
| Can a stranger pair with Keyra over Bluetooth? | Only during a 2-minute window you open with a button press, and only Just Works pairing (no code). See [Bluetooth](#bluetooth). |
| Is there a secure element? | No. |
| Is flash encryption or secure boot on by default? | No. They are optional and irreversible; see [docs/HARDWARE.md](docs/HARDWARE.md). |

Keyra has not had an independent security audit.

## Threat model

### What Keyra is designed to resist

1. **A lost or stolen device (powered off or locked).** Without the passphrase,
   entries are AES-256-GCM ciphertext. The passphrase is stretched with
   PBKDF2-HMAC-SHA256 calibrated to take about 1.2 s on the device, and online
   guessing through the device is rate limited (below).
2. **Remote or in-browser abuse of the web app.** Requests need an `HttpOnly`,
   `SameSite=Strict` session cookie plus a CSRF header, foreign `Origin` values are
   rejected, and the page ships a strict Content Security Policy, `X-Frame-Options: DENY`
   and `Referrer-Policy: no-referrer`.
3. **Malicious software on the computer Keyra is plugged into.** Keyra
   presents a USB keyboard and a FIDO security key. It has no storage or network
   interface toward the computer, nothing is typed until a human presses the
   button on the device, and the security key signs nothing without a press
   either (and never while locked).
4. **A stranger within Wi-Fi range.** The access point uses WPA2-PSK. Setup forces
   you to replace the factory Wi-Fi password, and the vault stays encrypted and
   locked behind your passphrase regardless of Wi-Fi access.
5. **Power loss during a write.** Entry and metadata writes are atomic
   (temporary file, then rename). The failed-unlock counter is stored before the key
   derivation runs, so cutting power mid-attempt still counts it.

### What Keyra does not protect against

- **Someone who has the unlocked device and the button.** While unlocked, anyone
  who can use the phone session and press the button can type your credentials.
  Lock it (long-press the button, or wait for auto-lock; default 15 minutes).
- **An attacker on your Wi-Fi who sees traffic.** The web app uses HTTP, not HTTPS.
  A passive attacker who has the WPA2 passphrase, or who captured the WPA2
  handshake and later learns it, can read session traffic, including the master
  passphrase when you type it. Keep the Wi-Fi password private and rotate it if it leaks.
  Why no TLS: a device-local certificate cannot be trusted by browsers without
  per-device installation, and warnings would train users to click through.
- **Physical attacks on the chip.** There is no secure element and no tamper
  resistance. With flash encryption off, an attacker with physical access can read
  the flash and attack the passphrase offline. Fault injection and decapping are out of scope.
- **Keyloggers and screen capture on the host computer.** Typed text is ordinary
  keyboard input. Keyra cannot protect a password from software that already
  watches the keyboard.
- **Shoulder surfing and clipboard exposure.** The phone UI can show and copy
  fields. Copying puts the value in the phone's clipboard.
- **A weak master passphrase.** Offline guessing cost scales with passphrase
  strength. The minimum is 10 characters; longer is much better.
- **Supply-chain attacks** on the toolchain, dependencies, or the board itself. Build from a
  tagged source and verify what you flash.
- **Denial of service.** Anyone in Wi-Fi range or with the device can wipe it
  (see factory reset) or jam the radio.

### Home Wi-Fi (optional)

Home Wi-Fi is off by default. Turning it on, changing the network or turning it
off needs a button press, because it changes who can reach the device.

- **Plain HTTP on your home network is visible to that network.** WPA2/WPA3
  keeps out people who do not know the home Wi-Fi password. It does not protect
  you from other devices on the same network, from a compromised router, or from
  anyone who can intercept traffic there (for example by ARP spoofing). Such an
  attacker can read the master passphrase as you type it, the session and
  trusted-browser cookies, and any entry you open, and can copy those cookies to
  act as your browser. **On a network you do not control, unlock through Keyra's
  own Wi-Fi instead, or keep home Wi-Fi off.**
- **Trusted browsers.** A browser that unlocks through the home network must be
  approved once with the button. After the correct passphrase, Keyra answers
  `202` and gives the browser a random 256-bit `kt` cookie (`HttpOnly`,
  `SameSite=Strict`); only its SHA-256 is stored in NVS, and only after the
  press. A device on the network that learns or guesses the passphrase still
  cannot unlock without someone pressing the button. Wrong passphrases never ask
  for the button and count toward the rate limit. Up to 8 browsers are kept;
  adding a ninth forgets the least recently used one. Removing a browser in
  Settings ends its sessions. This does not stop the interception attacker
  above, who can copy a trusted browser's cookies.
- **Keyra's own Wi-Fi never asks for trust.** Joining it already requires its
  private WPA2 password, so a browser on it is treated as close by.
- **The same request checks apply on both networks.** Session cookie, CSRF
  header and `Origin` checks are unchanged; an `Origin` is accepted only for
  `http://keyra.local`, Keyra's own Wi-Fi address (`http://192.168.4.1` unless
  the home network uses that range, SPEC §8.2) or Keyra's current home-network
  address, and requests for any other `Host` are redirected, which blocks DNS
  rebinding. The catch-all DNS server is bound to Keyra's own Wi-Fi address and
  answers only its clients, and connectivity probes are answered only there; on
  the home network Keyra announces only `keyra.local` over mDNS.
- **Keyra joins only WPA2/WPA3 networks** and refuses to fall back to an open,
  WEP or WPA1 network with the same name.
- **Stored credentials.** The home Wi-Fi password is stored in NVS like Keyra's
  own Wi-Fi password: not encrypted unless you enable flash encryption. The API
  never returns it and it is never logged.
- **Clock.** While home Wi-Fi is connected, the clock comes from NTP
  (`pool.ntp.org`, `time.google.com`); once NTP has set it, browsers' clocks are
  ignored (for 3 hours after each sync). Otherwise a browser's clock is taken
  only from a request with a live session, from setup of an empty Keyra, or from an unlock with
  the right passphrase, never from a stranger on the network, a token or a
  tag. NTP is
  unauthenticated, so a network attacker could shift the clock and with it the
  2FA codes Keyra shows or types.
- **Denial of service from the home network.** While Keyra is locked, any
  device there can request a factory reset (it must work for a forgotten
  passphrase), which waits for a button press that you can refuse with a long
  press. Unlocking withdraws any such request, and a reset armed while locked
  can only wipe a still-locked Keyra, so your own unlock and the press that
  follows it can never be what approves a stranger's wipe. While Keyra is
  unlocked, only a signed-in browser can arm a reset at all (SPEC §5).

### Forgotten passphrase and the recovery key

Without the passphrase there is no way into the vault, and there is no
backdoor: nobody, including the maker, can read it from a flash dump. What
differs is whether you made a **recovery key** beforehand.

- **No recovery key: no recovery.** The only way forward is a factory reset
  (**Forgot passphrase?** on the unlock screen), which erases the vault; restore
  from a backup if you have one. The factory-reset endpoint needs no session,
  because a forgotten passphrase means no session, but it only does anything
  after a **physical button press**. Someone who holds the device can always
  wipe it; they cannot read it. The same reset is offered when Keyra cannot
  open its storage at all. One hardware fault limits it: on a 16 MB board whose
  old vault area no longer takes writes, the encrypted copy there stays
  (SPEC §6.1).
- **With a recovery key, the vault opens again** (SPEC §12.2). Settings →
  Recovery kit makes a random 20-byte (160-bit) key from the hardware RNG, shown
  once; Keyra stores a second wrap of the data key under
  HKDF-SHA-256 of that key (AES-256-GCM), never the key itself. On the unlock
  screen, **Use recovery key** accepts the key and sets a new passphrase; the
  key stays valid. Wrong keys count and are throttled like wrong passphrases.
  Creating, replacing or removing the key each need a button press, so a
  stolen session cannot plant a key of its own.
- **The recovery key is as powerful as the passphrase.** Anyone who has the key
  and the device can open the vault, so keep the printed kit (or the split
  shares the app can make in the browser) somewhere safe, never in a photo or
  online. A flash dump alone does not weaken anything: 160 random bits cannot
  be guessed.
- **Removing the recovery key or changing the passphrase works on Keyra, not
  against a copy of its flash.** Keyra stops accepting the old one at once, but
  the vault's data key stays the same and its old wrapped copy can remain in
  unused flash blocks. Someone with the old passphrase or a printed kit *and* a
  flash dump can still open the vault, including accounts saved later. If an old
  secret leaked, make a backup, factory reset (it erases every block) and
  restore.

## Cryptographic design

All values below are implemented in `firmware/components/keyra_vault/` and covered
by host tests in `firmware/components/keyra_vault/host_test/`.

| Item | Detail |
|---|---|
| Passphrase to key | PBKDF2-HMAC-SHA256, 16-byte random salt, 32-byte output (the KEK). |
| Iteration count | Calibrated on the device at setup to take about 1.2 s; never below 60,000 and capped at 2,000,000. Stored in the vault metadata. |
| Data key (DEK) | Random 256-bit key. The KEK wraps it with AES-256-GCM (AAD `keyra/meta/v1`); only the wrapped DEK is stored (`meta.bin`). |
| Changing passphrase | Re-wraps the DEK only. Entries are not re-encrypted. |
| Entries | One file per entry: AES-256-GCM under the DEK, random 96-bit IV per write, 128-bit tag, AAD `keyra/e/v1/<id>`, where `<id>` is the entry id as 8 hex digits. Binding the ID prevents swapping one entry's ciphertext into another's file. |
| Entry format and password history | The encrypted plaintext of an entry is a compact length-prefixed record, currently **format 4**: id, favorite flag, created, updated and last-used times, then title, URL, username, password, 2FA secret and notes; up to 10 previous passwords, each with the time it was replaced; the auto-type sequence; and the "burn after" use counter (0 to 99, 0 = keep). All of it lives **inside** the encrypted plaintext, so flash holds no history or counter in the clear. Only the vault adds to the history, when an update changes the password; clients cannot write or erase it. Entries written by earlier firmware (formats 1 to 3: no history, no sequence, no counter) are read as-is, with the missing fields empty, and rewritten as format 4 on their next change. |
| Storage | LittleFS on a dedicated `vault` partition. Mount failure never auto-formats. |
| Firmware updates | Secure Boot V2 RSA-3072 signatures checked by the running firmware before an image can be booted; older versions refused; installed only after a button press; rolled back if the new image fails its first boot (SPEC §14). No eFuses: someone holding the board can still flash it by USB. The signing key stays with the owner, outside the repository. |
| Backup | Separate backup passphrase (at least 12 characters), PBKDF2-HMAC-SHA256 with a fresh salt and AES-256-GCM, written as JSON (`keyra-backup`, version 3: accounts with password history and, unless you turned it off, the passkeys; versions 1 and 2 files still import). Files of 0.3.3 to 0.4.7 are not standard GCM (a driver fault); they restore, with their seal checked. Treat the file as sensitive. |
| Recovery key | Optional. 20 random bytes; the data key is wrapped a second time under HKDF-SHA-256 of it (AES-256-GCM, AAD `keyra/wrap/recovery/v1`). See [Forgotten passphrase](#forgotten-passphrase-and-the-recovery-key). |
| Randomness | `psa_generate_random`, which ESP-IDF backs with the ESP32-S3 hardware RNG. |
| Password generator | `POST /api/generate` draws from `esp_fill_random` (the hardware RNG, a true random source while the radio is on; Keyra's radio is always on). Each character is uniform over the enabled character classes by rejection sampling (no modulo bias); class minimums are met by discarding whole candidates, so every password that fits the settings is equally likely and no position is favoured. Settings where fewer than 1 candidate in 1,000 would qualify are refused. The reported entropy is exact (log2 of the number of possible passwords). Generated passwords are never logged and are not stored unless you save them. |
| Crypto library | mbedTLS through the PSA Crypto API, shipped with ESP-IDF. No custom primitives. |

### Unlock rate limiting

The failure counter is saved to NVS **before** the key derivation runs. After
`n` consecutive failures the next attempt is refused for:

| Consecutive failures | Delay before the next attempt |
|---|---|
| 1 to 4 | none (each attempt still costs about 1.2 s of PBKDF2) |
| 5 | 2 s |
| 6 | 4 s |
| 7 | 8 s |
| 8 | 16 s |
| 9 to 12 | 32 s, 64 s, 128 s, 256 s |
| 13 | 512 s |
| 14 or more | 900 s (15 min, the cap) |

Browsers you have trusted (see [Home Wi-Fi](#home-wi-fi-optional)) have a count
and a delay of their own on the same schedule, shared by all of them. So
somebody guessing from another device cannot keep you out, and a trusted
browser still cannot guess any faster. Someone who copied a trusted browser's
cookie gets that second set of tries too. Your own unlock from a trusted browser
starts both counts again, as any right passphrase does, but a delay the others
have run up is waited out in full.

A reboot restarts the full delay for the stored count, so power-cycling never
shortens it. If the NVS partition is unusable at boot and has to be erased
(SPEC §5, "Settings storage reset"), the count is assumed to be 14 (the
15-minute delay) rather than 0, and the owner is told in the app and the
activity log. A correct unlock resets the counter. Rate limiting protects the
device's own API; it does **not** slow an attacker who copies the flash and
runs PBKDF2 elsewhere. Only passphrase strength does.

### Memory handling

- Decrypted entries and keys exist in RAM only while the vault is unlocked.
- Locking (button long-press, auto-lock, factory reset, or lock from the app)
  zeroizes the DEK and decrypted entries with `mbedtls_platform_zeroize`, which the
  compiler cannot optimise away.
- Secrets are never written to logs. Release builds disable logging entirely.
- The list endpoint returns no secrets; passwords are fetched one entry at a time.
- Free text for **Type text** (SPEC §9.2) lives in one buffer that is zeroized when the typing finishes, is cancelled, expires, is replaced, or the vault locks. A host test swaps the allocator to prove no copy is freed un-wiped.

### Physical confirmation

Nothing is typed without a button press, and the press must happen within 60
seconds of the request and begin after it: a finger that was already on the
button when a request appeared does not approve it. Setup, Wi-Fi credential changes, joining, changing or
leaving the home network, trusting a browser on the home network, opening the
Bluetooth pairing window, creating an access token or an NFC tag, saving an account an app sent,
every restore (merge or replace), installing a firmware update, factory reset and every
passkey or security-key registration and sign-in also need a button press. The
button is GPIO0 (the BOOT button), and the firmware never restarts while it is
held low, to avoid latching ROM download mode.

**Secrets reach the phone only after a press (`protectReveal`, on by default).**
Without it, anyone who steals your phone's browser session after you unlocked
could read every password from the app. With it, the account screen shows no
password, 2FA secret, notes or old password until you press Keyra's button; that press
shows that one account, once, to the session that asked, and only to it (SPEC
§12.5b: the approval is bound to the account, its version and the session, and
is used up by that one answer). A press of its own is needed for:

- **downloading a backup** (single use, while `protectReveal` is on),
- **creating, replacing or removing the recovery key** (always, single use),
- **deleting an account or a passkey** (always; the press runs the deletion),
- **seeing which accounts share a password or have a weak one** in Password
  health (one answer per press; otherwise a stolen session could save a
  guess and ask whether it matches another account's password),
- **setting a new password on an account** unless this session was shown its
  current one (the editor reveals it first, so editing stays one press). The
  vault keeps the old password in the history only when it differs, so an
  unpressed change would tell a stolen session whether a guess was right
  (SPEC §5, §9.3). Every other write that can change a password needs a press
  too: restores, and saves from the extension or an app,
- **turning `protectReveal` off**, and **turning "Passkeys in backups" on**.

Typing itself needs no extra step: the press that types is already the
confirmation. The one deliberate exception is the current 2FA code, which needs
a session but no press (a code lives 30 s and is useless without the password;
SPEC §12.5a). A session cannot move Keyra's clock more than 5 minutes from the
time the last unlock, setup or SNTP sync gave it, so it cannot collect the codes
of later hours (SPEC §5 Clock). Every pending press belongs to the session that armed it, so a
second browser or a stolen session cannot swap what you are about to approve
(409 `busy`); this holds for every part of an auto-type sequence, not only the
first. A type action is bound to the version of the account it was armed for:
if anyone edits that account before the press, the press types nothing and
reports `entry_changed`. When a session ends without a lock (its trusted
browser removed, or pushed out by a fifth browser), whatever it left waiting
for the button is withdrawn, and a slow request it queued (restore, backup,
passphrase change) is refused if the session or the unlock ended before it ran.

**Lock when the computer goes away (`lockOnUsb`, on by default).** The vault
locks about a second after the USB computer it was used with is unplugged or
goes to sleep (never on charger-only power), and a type action armed for one
computer fails if that computer leaves before the press. Optionally
(`lockOnBle`, off by default) it also locks when the Bluetooth device Keyra
typed into drops the link by itself (SPEC §12.4).

## Bluetooth

Keyra can also type as a Bluetooth LE keyboard (HID over GATT, NimBLE). The
same button rule applies: nothing is typed over Bluetooth without a press.

**How pairing is gated.**

- A new device can pair only inside a **120-second window** that opens after an
  authenticated request (`POST /api/ble/pair`) *and* a press of Keyra's button.
  The LED pulses cyan while it is open. The window closes early as soon as one
  device has paired, when the vault is locked, and when Bluetooth is switched off.
- Outside the window Keyra is not discoverable. It advertises only for paired
  devices (by default only while an action waits for one, and then for that
  device alone), with a filter accept list in the radio controller, so only
  those devices can scan or connect. Their identity keys are in the
  controller's resolving list, so phones with rotating private addresses still match.
  The firmware checks the same rule again in software when a link comes up and
  removes any bond that appears outside the window. A paired device asking for
  new keys (re-pairing) is refused outside the window **unless its link is
  already encrypted with that bond's own keys**: iOS renews its keys after
  every reconnection, and holding the old keys proves it is the bonded host. If
  such a renewal does not finish, the old bond is restored, so a dropped link
  does not cost you the pairing. A stranger without the old keys is refused.
- A device that pairs cannot take the place of one you paired before. The
  identity it names is checked before its keys are stored: if it is the address
  of another paired device, nothing is stored, the link is ended and the old
  pairing stays. During the window a paired device that lost its keys can pair
  again only if Keyra recognises its private address; a device that uses its
  plain address, which a stranger could copy, has to be forgotten in the app
  first.
- Pairing uses **LE Secure Connections only** (legacy pairing is refused) with
  bonding. Keys are stored in NVS. At most **4** devices; when full, Keyra refuses
  new pairings instead of silently forgetting an old device, and you forget one in
  the app (`DELETE /api/ble/bonds/{addr}`). Factory reset forgets all of them.
- The HID *description* (Report Map, HID Information, Report References and the
  readable Protocol Mode) can be read before pairing: Apple and Espressif hosts
  read it first to recognise a keyboard and do not retry after an "insufficient
  encryption" error. It contains no secret. Keystroke reports and the LED
  report require an encrypted link (as do all writes), and Keyra sends keystrokes only to a **bonded** device on an
  encrypted link that has subscribed to keyboard reports.

**What it does not protect against.**

- **Man-in-the-middle during the pairing window.** Keyra has no screen or
  keypad, so pairing is "Just Works": it is encrypted but not authenticated. An
  attacker in radio range during those 2 minutes could pair a device of their own,
  or relay between Keyra and your device. If that happens they receive what Keyra
  types to that bond. Mitigations: the window is short, needs the button and an
  unlocked session, closes after the first pairing, and the app lists every paired
  device with its name so an unexpected one stands out. Pair in a place where you
  can see who is around, and forget anything you do not recognise.
- **A paired device that is compromised.** It receives the keystrokes you send
  it, exactly like a USB computer would. Forget devices you no longer use.
- **Radio tracking.** When it advertises, Keyra uses its fixed public Bluetooth
  address, so a nearby scanner can tell the same device is around. With the
  default **Connect: When typing** it advertises only while an action waits for
  a host (and during pairing); with **Always** it advertises whenever it has
  paired devices. Turn Bluetooth off in Settings if that matters to you.
- **The device name a host reports** (shown in the app) is chosen by that host
  and cannot be trusted as proof of identity.

## Passkeys and security key (USB)

Keyra is also a FIDO2 (CTAP 2.0) and U2F security key over USB. The design, the
exact key formats and the list of what is implemented are in
[docs/FIDO.md](docs/FIDO.md). In short:

- **Keys at rest.** Each credential's P-256 private key exists only inside its
  credential ID, encrypted with AES-256-GCM under a wrapping key derived from the
  vault's data key (HMAC-SHA256 with a random salt) and bound to the website's
  RP ID hash. Passkey records (site, user name, credential ID) are vault files
  encrypted like entries. Without the passphrase a flash dump reveals no key;
  with a weak passphrase it reveals all of them, exactly like your passwords.
- **Locked means no signatures.** While locked, requests wait up to 30 s for you
  to unlock from the phone, then fail.
- **Presence.** A short press while the light double-blinks white approves one
  request; a long press refuses it, and a second one within 30 s also locks
  Keyra, so software that keeps asking cannot stop you from locking. Nothing is signed by a credential without
  that press: a silent `up: false` probe is answered with a throwaway key,
  `hmac-secret` is refused without presence, and U2F "don't enforce presence"
  still waits for the press. While a request waits the button belongs to
  it (except that, while Keyra is locked and can sign nothing, a short press
  approves the browser that asks to be trusted, and the light shows that), so
  malware that starts a request just before you press for typing could
  get that press: if the light shows the FIDO pattern when you did not ask for
  a passkey, long-press. A press made before the request began (one that
  waited in the queue while Keyra was busy) never counts for it.
- **What software on the computer learns without a press,** while Keyra is
  unlocked. About a credential ID it already has (browsers filter their lists
  this way): whether it is on this Keyra, and for a passkey the user ID the site
  gave it, which CTAP requires; never the user or display name. `credProtect`
  hides nothing here while no PIN is set, since unlocked counts as verified.
  About a site it names: whether there is any passkey for it, because without one
  the answer comes at once and otherwise the light asks for the press (also CTAP).
  While all 50 places are taken, a registration is refused at once unless that
  site and user ID already have a passkey. And whether a PIN is set and how many tries
  are left. It cannot list passkeys: a silent request that names no credential
  is refused unless it proves the security key PIN. (Up to 0.4.7 it was
  answered: every credential ID and user ID of a named site, with no press.)
- **User verification is "unlocked", or the security key PIN.** By default
  Keyra reports built-in user verification and sets the UV flag because it
  never signs while locked, but the check is the master passphrase entered on
  the phone up to the auto-lock time earlier, not a PIN or fingerprint for each
  sign-in. Anyone holding an unlocked Keyra can use your passkeys. For sites
  that want more, Keyra supports **ClientPIN**: a security key PIN that you set
  from the computer (your browser's or OS's security-key settings). It is a
  separate secret from the master passphrase on purpose (a PIN hash next to the
  vault would give a flash dump a fast way to test passphrases), has 8 tries
  (counted before each check, so pulling the plug buys no guess; three wrong in
  a row block it until power-up), and once set it is the only thing that
  verifies the user. The vault must still be unlocked and the button pressed.
  `hmac-secret` and `credProtect` are supported too. Details: [docs/FIDO.md](docs/FIDO.md#clientpin).
- **Not certified, self attestation.** CTAP2 registrations use self attestation.
  U2F registration requires a certificate, so each Keyra generates its own
  P-256 attestation key on first use and self-signs a certificate for it (both
  in NVS, replaced by a factory reset). It is not vault-encrypted, because it
  only signs registration statements and never signs you in; it vouches for
  nothing beyond "this Keyra". Relying parties that require attested,
  certified authenticators will refuse Keyra.
- **Phishing.** The browser supplies the RP ID; a credential ID presented under
  another RP ID does not decrypt. Deleted passkeys stop working even if a site
  still holds their ID.
- **Counter.** One global signature counter, written before each signature,
  never reset. NVS holds it; a reservation sealed in the vault is raised before
  NVS may pass it, so an erased NVS partition does not send it back, and a
  restore reserves past the backup's counter before any restored passkey exists.
- **Reset.** `authenticatorReset` (within 10 s of power-up, with a press and the
  vault unlocked) deletes passkeys, removes the security key PIN and changes the
  wrapping key; factory reset destroys everything.
- **Backups.** Encrypted backups carry the passkeys by default (Settings →
  Passkeys in backups; turning it back on needs a press), so a Keyra restored
  from a backup signs in where the old one did ([docs/research/PASSKEY-BACKUP.md](docs/research/PASSKEY-BACKUP.md)). That makes
  the backup file as sensitive as the vault: anyone with the file and its
  passphrase gets your passkeys. Turn the setting off and the passkeys stay on
  this Keyra only. The security key PIN is never in a backup. Losing or
  resetting a Keyra without a backup loses its passkeys: keep a second sign-in
  method on every account.

## Access tokens for apps and AI agents

Settings → Apps and agents creates bearer tokens (SPEC §17; design and threat
model in [docs/research/TOKENS.md](docs/research/TOKENS.md)). What they can
and cannot do:

- **Three kinds.** *Agent* (an AI agent through `tools/keyra-mcp`): lists
  accounts and asks Keyra to type. *App* (the Android app): the same, plus
  saving an account and getting a generated password. *Extension* (Keyra
  Companion in a browser): the app's rights plus `POST /api/agent/match`, which
  offers the logins whose host matches the page.
- **Arm, never read.** A token lists account titles and website hosts in its
  scope and asks Keyra to type; no endpoint it can reach returns a password, a
  username or a 2FA secret. Every typing still needs the physical press. App
  and extension tokens can also save a new account or replace an existing
  account's password (`replace`; the old password goes to its history) and get
  a freshly generated password that was never stored. **Saving and updating
  need a press too**, so a stolen app or extension token can propose a save but
  cannot make one happen unseen; the phone shows which token asked.
- **Extension tokens are bound to the page's host.** An extension must name the
  host of the tab it types into; a login for another site is refused
  (409 `host_mismatch`) unless the user picked it from "Other login…"
  (`anyHost`), and then the page's host is shown on the phone and logged. The
  rule is one shared table (no public-suffix list; the same host or a
  subdomain either way; see [docs/research/HOST-MATCH.md](docs/research/HOST-MATCH.md)).
- **Origins.** `/api/agent/*` accepts `chrome-extension://`, `moz-extension://`
  and `safari-web-extension://` origins (a bearer token is required either way).
  The session routes, which use the cookie, refuse them: an extension can never
  use your browser session, only its own token.
- **At rest.** Keyra keeps only SHA-256 of each token, inside the vault and
  sealed with the data key, so tokens work only while unlocked (401 `locked`
  otherwise). Creating one needs a press; revoking needs none and withdraws
  anything it armed. Comparison is constant-time; tokens are never logged. The
  Android app keeps its token under a non-exportable Android Keystore key; the
  extension keeps it in its own extension storage. A stored token list this
  firmware cannot read (a newer format after a rollback, or damage) is
  reported, never replaced by a new empty one; the same holds for tags.
- **Plain HTTP and a spoofable name.** The extension and the Android app talk
  to `http://keyra.local` (or a private IP) without TLS. mDNS has no
  authentication: any host on the same network can answer for `keyra.local`,
  with no ARP-level interception needed, and the client cannot tell. On a
  network you do not control (or one with a hostile device on it), that host
  receives in clear the bearer token on every call, the host names of pages
  you visit, the **new password** of a sign-up or change-password form when you
  tap Save (`POST /api/agent/save`, sent before any press), and every password
  Keyra generates for a form (`/api/agent/generate`). With a sniffed or stolen
  token the thief gets the same arm-only power — the owner's press is still
  required, the phone shows which token asked, and the activity log records
  it. Use the extension and the app only on your own network or Keyra's own
  Wi-Fi; revoke a token you doubt; give each one only the accounts it needs.
  Authenticating the device and encrypting these fields with a key from
  pairing is planned, not built.
- **Approval hijack ("Loopjacking").** Someone who holds a token could arm a
  login right before the owner expects one. One item waits at a time and
  nobody can replace another's (409 `busy`), the phone names the account and
  the token, and the press types into whatever is focused. Press only for a
  login you asked for.
- **Abuse.** 10 requests per 10 s per token; unknown tokens share one more
  budget. What a token, a session or a tag's URL can repeat without a press
  (listings, generated passwords, arming and cancelling, rotate on/off, tag
  taps and refusals) is counted on one line where it repeats and keeps at
  most 40 of the 200 activity lines, dropped first, so it cannot push an
  unlock, a reveal, a typing or a token's creation out of the history
  (SPEC §15).

## NFC tap tags

Settings → NFC tags makes stickers whose URL arms one account (SPEC §18;
design and threat model in [docs/research/NFC-TAGS.md](docs/research/NFC-TAGS.md)):

- **Arm, never read.** Opening a tag's URL on Keyra's network gets one fixed
  account ready to type; nothing a tag reaches returns a secret, and the press
  is still required. A plain GET (a link preview) changes nothing.
- **Simple tags can be copied.** Anyone who reads the sticker, photographs the
  URL or sees it on the network can arm that account. Keyra keeps only a hash
  of the tag's secret. Revoke a tag you doubt.
- **Secure tags (NTAG 424 DNA)** carry a fresh AES-CMAC and counter on every
  read (SUN, NXP AN12196). A cloned or recorded URL fails once it has been used
  or a newer tap was seen (409 `replayed`); the same keys on a different chip
  fail (UID bound on the first tap). The two AES keys are random per tag,
  shown once, and stored only inside the vault sealed with the data key.
- **Locked = inert.** Without the data key Keyra cannot check a tag; the tap
  page says "Unlock Keyra first". Creating a tag needs a press; revoking needs
  none and withdraws anything it armed. Taps are rate limited (10 per 10 s per
  tag, counted before the check, so wrong and replayed taps count too, plus
  one shared budget for unknown tags and wrong codes) and logged.

## Known limits (internal review, October 2026)

An internal review ([docs/research/SECURITY-REVIEW-2026-10.md](docs/research/SECURITY-REVIEW-2026-10.md),
not an independent audit) found these; they are accepted for now and listed
so you can decide for yourself.

- **The factory Wi-Fi password is public during setup.** Until setup finishes
  the access point uses the published `keyra1234` (WPA2-PSK, no PMF). Anyone in
  range who captures your phone's handshake can read the setup traffic,
  including the master passphrase and the new Wi-Fi password you choose; a
  rogue access point with the same name and password can serve its own setup
  page; and anyone with the password can arm `POST /api/setup` first (your own
  setup then answers `busy`, and if you press the button for their request the
  vault is created with their passphrase). Set Keyra up where nobody else is in
  Wi-Fi range, press the button only for the setup you just sent, and if the
  vault does not open with your passphrase afterwards, erase it and start
  again. A per-device setup secret is planned.
- **The bearer token, saved and generated passwords go over plain HTTP to a
  name anyone on the LAN can claim.** See *Plain HTTP and a spoofable name*
  under access tokens above.
- **A stolen session can keep the vault open for up to 12 hours.** Auto-lock
  counts what a person does; requests the web app sends on its own (the account
  list refresh, the 2FA code, the Bluetooth list) do not count (SPEC §5), so a
  browser tab left open lets the vault lock. A thief who holds your session can
  send the same requests a person would, but no request can prove a person sent
  it: without a button press or a new unlock, the vault locks 12 hours after the
  last one. Unplugging USB, a long press, or locking from the app ends every
  session at once.
- **The security key PIN can be set or burned without a press** (FIDO.md,
  ClientPIN). Software with raw HID access on the computer, while Keyra is
  unlocked and has no PIN, can set a PIN you do not know, or use up the 8 PIN
  retries; only an `authenticatorReset` then clears it, and that deletes every
  passkey. CTAP 2.0 allows `setPIN` without user presence; requiring a press is
  planned.
- **A backup file is only as strong as its passphrase.** The backup key comes
  from PBKDF2-HMAC-SHA256 at the device-calibrated count (at least 60 000
  iterations, about 1.2 s on Keyra), not a memory-hard KDF. A file that leaves
  the device (phone, cloud, mail) can be attacked offline on GPUs. Use a long,
  unique backup passphrase (the minimum is 12 characters; four or more random
  words are better) and keep the file where you keep other secrets.
- **`/api/state` answers anyone who can reach Keyra**, but a client with no
  session, reaching Keyra over the home network, sees only whether it is set up,
  locked and busy, and the name of a button operation that belongs to nobody
  (setup, factory reset, trusting a browser). The home Wi-Fi name, Keyra's IP
  and MAC, the signal strength and the name of any other waiting operation
  (for example `token_create`) go only to a signed-in session, or to a client
  on Keyra's own Wi-Fi. No account title or secret is ever shown.
- **Sealed records have no rollback protection.** `tokens.bin`, `tags.bin`
  and the counter records are bound to their path, not to a version. Someone
  who can write the flash can put back an older copy: a revoked token works
  again, or an NFC tag's replay counter goes back. This needs physical access
  (flash encryption off makes it easy); with physical access the passphrase is
  attacked offline anyway.
- **A U2F press is not bound to one site.** A press latched for a legacy U2F
  request is handed to the next U2F poll from any application for 3 s. CTAP2
  (passkeys, all current browsers) is not affected: one request at a time,
  never handed on (FIDO.md, threat model).
- **A plain `idf.py build` is a developer build.** Its default
  (`KEYRA_DEV_CDC=y`) adds a USB serial port through which any process on the
  computer can restart Keyra into ROM download mode. Released images are built
  with `sdkconfig.release`, which turns it off; flash only released images, or
  build with `-D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.release"`.
- **One signing key is the update trust anchor of every Keyra.** Releases are
  signed by one RSA-3072 key (`tools/sign_release.sh`), and a Keyra accepts an
  update signed with the key its running firmware was signed with. Whoever
  holds it can make firmware every Keyra installs (still only after a press on
  each device); losing it means updates by USB only. Key rotation is not
  implemented. The key is not in the repository and CI never sees it; releases
  are signed on the maintainer's own computer. It should live on an encrypted
  volume that is mounted only to sign a release, with two encrypted copies on
  separate offline media and the passphrase stored apart from them. Nothing in
  this project enforces or proves that, so your trust in updates is also trust
  in that computer. A leaked key would be announced in a security advisory.
- **Denial of service** stays out of scope: one HTTP server task serves every
  client, so a flood from the network slows Keyra down. Unknown tokens and tags
  are now refused before any flash read or decryption (SPEC §17, §18), which
  removes the cheapest such flood. One cheaper nuisance remains: wrong
  passphrases from any device on the network delay every browser you have not
  trusted yet (up to 15 minutes, also for the recovery key).

## Optional hardening (not enabled by default)

Flash encryption and secure boot raise the cost of physical attacks. They are
**irreversible eFuse changes** that can make a board unflashable if done wrong.
Read the warnings in [docs/HARDWARE.md](docs/HARDWARE.md#optional-hardening-irreversible) first.

## Non-goals

Keyra is a convenience-and-isolation device for personal credentials. It is not:

- a replacement for a certified hardware security key with a secure element: its FIDO support
  (above) is a convenience for personal accounts, not a YubiKey substitute,
- a multi-user or enterprise secret manager,
- a defence against a nation-state with physical access and lab equipment,
- a way to sync secrets over the internet (there is no cloud and no remote access).

## Supported versions

Security fixes land on `main` and in the latest release only.

## Reporting a vulnerability

Please **do not open a public issue** for security problems.

1. Go to the [Security tab](https://github.com/hasanalaaa/keyra/security/advisories/new)
   and choose **Report a vulnerability** (a GitHub private security advisory).
2. Include the firmware version, the board, what you did, what you saw, and, if possible, a proof of concept. Do not include real secrets.

You can expect an acknowledgement within a few days. This is a volunteer
project; please allow reasonable time for a fix before public disclosure and
we will credit you in the advisory unless you prefer otherwise.

In scope: the firmware, the web app, the Android app, the browser extension,
`tools/keyra-mcp`, the build and release pipeline, and the documentation in this
repository. Out of scope: attacks needing a modified device,
vulnerabilities in ESP-IDF or third-party components themselves (report those upstream, but tell us if Keyra's use of them makes it worse), and the limits listed above.
