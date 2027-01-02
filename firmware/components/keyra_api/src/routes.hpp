#pragma once
// Request classification (SPEC §5): API routes, captive probes, own-host check.
// Pure functions, host-tested.
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace keyra::api {

enum class Method { Get, Post, Put, Delete, Other };

enum class Route {
  State, Setup, Unlock, Lock,
  ListEntries, CreateEntry, ImportEntries, Health, HealthReveal, HealthRotate, Activity, GetEntry, UpdateEntry, DeleteEntry, EntryTotp,
  Type, TypeCancel, PresenceCancel, GetSettings, PutSettings, Passphrase, Backup, Restore, FactoryReset,
  WifiScan, WifiHome, ListTrusted, DeleteTrusted,
  GetBle, BlePair, BleForget, BleSetOs,
  Generate,
  Keyboard,
  ListPasskeys, DeletePasskey,
  RevealEntry, GetRecovery, CreateRecovery, DeleteRecovery, UnlockRecovery,
  Update, UpdateCheck, UpdateDownload, UpdateApply,
  // Access tokens (SPEC §17): managed by a session, used with a bearer token.
  ListTokens, CreateToken, DeleteToken,
  AgentEntries, AgentType, AgentStatus, AgentCancel, AgentSave, AgentGenerate, AgentMatch, AgentTargets, AgentBlePair,
  // NFC tap tags (SPEC §18): managed by a session; tapped by anyone holding the tag.
  ListTags, CreateTag, DeleteTag, TagTap, TagStatus,
};

struct Match {
  enum class Kind { Found, NotFound, MethodNotAllowed } kind = Kind::NotFound;
  Route route = Route::State;
  uint32_t id = 0;  // entry, trusted-browser, passkey, token and tag routes
  std::array<uint8_t, 6> addr{};  // BleForget/BleSetOs: the bond's address
};

// `path` is the URI path without query string, e.g. "/api/entries/42/totp".
// Percent-escapes are decoded first (browsers may send "A4%3AC1…" for a bond
// address); a malformed escape or an encoded NUL or '/' is NotFound.
Match matchApi(Method m, std::string_view path);
// "%3A" → ':'. False on a malformed escape or a decoded NUL or '/'.
bool percentDecode(std::string_view in, std::string& out);
// `unlocked`: the vault is open. /api/factory-reset needs no session while it is
// locked (a forgotten passphrase), but a session and its CSRF token once it is
// open, so another client on the network cannot arm a wipe under the owner's
// hands (SPEC §5).
bool needsSession(Route r, bool unlocked);
bool needsCsrf(Method m, Route r, bool unlocked);
// Whether a session request counts as the user being there for auto-lock
// (SPEC §5). Not what the web app also sends on its own: the account list it
// refreshes when its tab comes back or after an action, the 2FA code it
// renews every 30 s and the Bluetooth list it polls while pairing. GET
// /api/state needs no session and never counts; neither do tokens or tags.
bool countsAsActivity(Method m, Route r);
// /api/agent/…: authorised by `Authorization: Bearer <token>`, never by a session.
bool isAgent(Route r);
// Whether a request's X-Keyra-Time may set the clock (SPEC §5): only from a
// browser holding a live session (`session`: cookie valid, vault unlocked).
// Setup (only on an empty Keyra) and unlock (only once the passphrase was
// right) adopt it in their handlers. Never a token, a tag or a stranger: the
// clock decides the 2FA codes Keyra shows and types and every activity time.
bool adoptsClientClock(Route r, bool session);
// /api/tag/…: the tap page's calls, authorised by the tag's secret or SUN message.
bool isTagTap(Route r);
// GET /t/<id>/<secret> and /t/<id>?p=…&m=…: the tap page (SPEC §18), which changes nothing.
bool isTapPage(std::string_view path);

// Keyra's own Wi-Fi address unless it had to move (net::apIp(), SPEC §8.2).
inline constexpr std::string_view kDefaultApIp = "192.168.4.1";
// Host header names that address the device itself (AP IP, mDNS name, or the
// current home-network IP when joined; any port). Anything else is refused so a
// DNS-rebinding page can't reach the API under a foreign name.
bool isOwnHost(std::string_view host, std::string_view homeIp = {}, std::string_view apIp = kDefaultApIp);
// Origin header of a state-changing request: absent, or this device over http.
// Blocks cross-site form posts to the CSRF-exempt routes (setup/unlock/reset).
bool isAllowedOrigin(std::string_view origin, bool present, std::string_view homeIp = {},
                     std::string_view apIp = kDefaultApIp);
// chrome-extension://…, moz-extension://… or safari-web-extension://… (SPEC §9.4).
bool isExtensionOrigin(std::string_view origin);
// The Origin rule for a state-changing request to `r`: isAllowedOrigin, and
// for /api/agent/… (a bearer token, which a browser never attaches by itself)
// also a browser extension. Session routes keep the stricter rule.
bool isAllowedOriginFor(Route r, std::string_view origin, bool present, std::string_view homeIp = {},
                        std::string_view apIp = kDefaultApIp);

struct Probe {
  const char* status;
  const char* contentType;
  const char* body;
};
// OS connectivity checks answered as "online" so no captive sheet appears.
std::optional<Probe> probeFor(std::string_view path);

}  // namespace keyra::api
