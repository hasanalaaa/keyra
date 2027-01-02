#pragma once
// The decisions of keyra_ble as pure functions (host-tested): what to
// advertise, who may pair, the pairing window, name and address text.
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "keyra/ble.hpp"
#include "peer_store.hpp"

namespace keyra::ble {

enum class Adv {
  Off,
  Open,        // pairing window: discoverable, anyone may connect
  BondedOnly,  // not discoverable; the controller's filter accept list admits bonded hosts only
};

// One host types at a time: nothing is advertised while it is linked, except
// inside the pairing window, where a second slot takes the host being paired
// (`guest`; nothing is advertised while that slot is taken). `wanted`: an
// armed action is waiting for one bonded host (then only that host is put on
// the accept list). OnDemand advertises for nothing else; Always also lets
// any bonded host reconnect while idle.
Adv advertising(bool enabled, bool pairing, size_t bonds, bool linked, bool guest, Connect mode, bool wanted);

// A host that connected in the pairing window while another was linked, once
// its link is encrypted and bonded: whether it takes over the keyboard (the
// linked host is let go) or is let go itself. `fresh`: it has just paired (a
// new or replaced bond) rather than reconnected with an old one.
bool guestTakesOver(bool fresh, const std::optional<Addr>& wanted, const Addr& linked, const Addr& guest);

// Whether an established link may stay up. Untrusted links (not yet bonded and
// encrypted) only live inside the pairing window. A trusted link must be the
// wanted host when an action waits for one; with nothing wanted, OnDemand
// drops it (iOS hides its on-screen keyboard while a keyboard is connected).
bool keepLink(Connect mode, bool pairing, bool trusted, const std::optional<Addr>& wanted, const Addr& peer);

// The host Keyra should be connected to for typing: set when an action is
// armed for it, held kLingerMs after typing so a quick second action reuses
// the link, cleared at once on cancel / expiry / lock.
class Demand {
 public:
  static constexpr int64_t kLingerMs = 20000;
  void want(const Addr& a) {
    addr_ = a;
    active_ = true;
    lingerUntil_ = 0;
  }
  void done(int64_t nowMs) {
    if (!active_) return;
    active_ = false;
    lingerUntil_ = nowMs + kLingerMs;
  }
  void drop() {
    active_ = false;
    lingerUntil_ = 0;
  }
  std::optional<Addr> target(int64_t nowMs) const {
    if (active_ || nowMs < lingerUntil_) return addr_;
    return std::nullopt;
  }
  int64_t lingerLeftMs(int64_t nowMs) const { return !active_ && nowMs < lingerUntil_ ? lingerUntil_ - nowMs : 0; }

 private:
  Addr addr_{};
  bool active_ = false;
  int64_t lingerUntil_ = 0;
};

// Whether a pairing request may proceed. `known`: this host already has a
// bond here and is re-pairing (its old keys get replaced, so it never needs a
// free slot). New hosts need the window and a free slot.
bool mayPair(bool windowOpen, bool known, size_t bonds);

// What a bonded host asking for new keys has shown of being that host.
enum class Proof {
  None,            // it sends from the bond's address, which anyone in range can copy
  PrivateAddress,  // it sends from a private address only the bond's identity key makes
  OldKeys,         // its link is encrypted with the bond's own keys
};

// Whether the bond may make room for the new keys. One renewal at a time
// (`another`: a different link's is under way): the old keys of only one host
// are kept to go back to.
bool mayReplaceBond(bool windowOpen, Proof proof, bool another);

// Whether a pairing may store its bond under `claimed`, the identity the host
// names at the end of it. NimBLE takes the host's word and files the new keys
// over whatever bond is there, so without this rule any host let in to pair
// could take another's bond, or its address with the other type: the app, tags
// and tokens choose a target by the address alone. `renewing`: the host whose
// old bond was dropped for this very pairing; it has to come back as itself.
bool mayTakeIdentity(const peers::Key& claimed, const std::vector<peers::Key>& bonds,
                     const std::optional<peers::Key>& renewing);

// Whether a freshly connected host may stay connected before it encrypts.
// Outside the window only bonded hosts get through the accept list; this is
// the same rule checked again in software.
bool mayConnect(bool enabled, bool windowOpen, bool known);

class Window {
 public:
  void open(int64_t nowMs) { deadline_ = nowMs + kPairingWindowMs; }
  void close() { deadline_ = 0; }
  bool active(int64_t nowMs) const { return deadline_ != 0 && nowMs < deadline_; }
  int64_t leftMs(int64_t nowMs) const { return active(nowMs) ? deadline_ - nowMs : 0; }

 private:
  int64_t deadline_ = 0;
};

// Longest prefix of a UTF-8 name within `maxBytes` that does not split a
// character (advertising packets are 31 bytes; names may be Arabic).
std::string_view fitName(std::string_view name, size_t maxBytes);

// A host's self-reported name made safe to store and show: invalid UTF-8 and
// control characters dropped, outer spaces trimmed, then fitName().
std::string cleanName(std::string_view raw, size_t maxBytes);

}  // namespace keyra::ble
