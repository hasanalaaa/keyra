#include "actions.hpp"

#include "keyra/vault.hpp"

namespace keyra::actions {
namespace {

// Status views of the slot never hold the free text, so it stays in one place.
Pending view(const TypeRequest& req, int64_t expiresInMs, const std::string& owner) {
  Pending p{req, expiresInMs, owner};
  p.req.text.reset();
  return p;
}

}  // namespace

FreeText::~FreeText() { vault::wipe(text); }

uint32_t Machine::nextSerialLocked() {
  if (++lastSerial_ == 0) lastSerial_ = 1;  // 0 means "none"
  return lastSerial_;
}

void Machine::finishedLocked(uint32_t serial, bool presence, Code code, OpCode opCode, bool superseded) {
  if (serial == 0) return;
  finished_[finishedNext_] = {serial, presence, code, opCode, superseded};
  finishedNext_ = (finishedNext_ + 1) % finished_.size();
}

void Machine::lastLocked(const TypeRequest& req, Code code, int64_t at, bool superseded) {
  hasLast_ = true;
  last_ = {code == Code::Typed, code, 0, req.title, req.what};
  lastAt_ = at;
  finishedLocked(req.serial, false, code, OpCode::Failed, superseded);
}

std::string Machine::issueLocked(uint32_t serial, const std::string& owner) {
  std::string id = token_ ? token_() : std::string();
  if (id.empty()) return id;  // no generator (some host tests): nothing to track by
  issued_[issuedNext_] = {serial, id, owner};
  issuedNext_ = (issuedNext_ + 1) % issued_.size();
  return id;
}

const Machine::Issued* Machine::findIssuedLocked(const std::string& requestId, const std::string& caller) const {
  if (requestId.empty()) return nullptr;
  const Issued* found = nullptr;
  for (const Issued& i : issued_) {  // every slot, compared in constant time
    if (i.serial == 0 || i.requestId.size() != requestId.size()) continue;
    uint8_t diff = 0;
    for (size_t k = 0; k < requestId.size(); ++k) diff |= static_cast<uint8_t>(i.requestId[k] ^ requestId[k]);
    if (diff == 0) found = &i;
  }
  if (!found || (!found->owner.empty() && found->owner != caller)) return nullptr;
  return found;
}

Machine::Withdraw Machine::staleLocked(uint32_t serial) const {
  for (const Finished& f : finished_) {
    if (f.serial == serial && f.superseded) return Withdraw::Superseded;
  }
  return Withdraw::NotCancelled;
}

bool Machine::takeSlotLocked(const std::string& owner, int64_t now, bool presence) {
  expireLocked(now);
  if (presence && running_) return false;  // an approved op is still committing
  if (kind_ == Kind::None) return true;
  if (owner.empty() || owner != owner_) return false;
  if (kind_ == Kind::Type) {
    lastLocked(req_, Code::Cancelled, now, true);
  } else {
    recordOpLocked(op_, OpCode::Cancelled, now, true);
  }
  clearSlotLocked();
  return true;
}

std::optional<Pending> Machine::arm(TypeRequest req, const std::string& owner) {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t now = now_();
  if (!takeSlotLocked(owner, now, false)) return std::nullopt;
  owner_ = owner;
  kind_ = Kind::Type;
  req_ = std::move(req);
  req_.usbSession = req_.target.kind == Target::Kind::Usb && usbMounted_ ? usbSession_ : 0;
  req_.serial = serial_ = nextSerialLocked();
  req_.requestId = requestId_ = issueLocked(serial_, owner_);
  deadline_ = now + kExpiryMs;
  freshFrom_ = now;
  return view(req_, kExpiryMs, owner_);
}

Machine::Withdraw Machine::cancel(const std::string& caller,
                                  const std::function<bool(const std::string& owner)>& foreign,
                                  const std::string& requestId) {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t now = now_();
  expireLocked(now);
  if (caller.empty()) return Withdraw::NotCancelled;
  const auto mayCancel = [&](const std::string& owner) {
    return caller == owner || (!owner.empty() && foreign && foreign(owner));
  };
  if (!requestId.empty()) {
    // Someone else's id answers like an unknown one: no hint that it exists.
    const Issued* i = findIssuedLocked(requestId, caller);
    if (!i && foreign) {
      for (const Issued& j : issued_) {
        if (j.serial != 0 && j.requestId == requestId && !j.owner.empty() && foreign(j.owner)) i = &j;
      }
    }
    if (!i || !mayCancel(i->owner)) return Withdraw::NotCancelled;
    if (kind_ != Kind::Type || serial_ != i->serial) return staleLocked(i->serial);
  }
  if (kind_ != Kind::Type || !mayCancel(owner_)) return Withdraw::NotCancelled;
  lastLocked(req_, Code::Cancelled, now);
  clearSlotLocked();
  return Withdraw::Cancelled;
}

Machine::Withdraw Machine::cancelOwnedRequest(const std::string& owner, const std::string& requestId) {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t now = now_();
  expireLocked(now);
  const Issued* i = owner.empty() ? nullptr : findIssuedLocked(requestId, owner);
  if (!i || i->owner != owner) return Withdraw::NotCancelled;
  if (kind_ == Kind::None || serial_ != i->serial) return staleLocked(i->serial);
  if (kind_ == Kind::Type) {
    lastLocked(req_, Code::Cancelled, now);
  } else {
    recordOpLocked(op_, OpCode::Cancelled, now);
  }
  clearSlotLocked();
  return Withdraw::Cancelled;
}

bool Machine::cancelOwned(const std::string& owner) {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t now = now_();
  expireLocked(now);
  if (owner.empty()) return false;
  // What is being typed stops before its next key or text, and a sequence's
  // next part is not armed again for an owner that is gone.
  const bool typingOwned = typing_ && typingOwner_ == owner;
  if (typingOwned) typingWithdrawn_ = true;
  if (kind_ == Kind::None || owner != owner_) return typingOwned;
  if (kind_ == Kind::Type) {
    lastLocked(req_, Code::Cancelled, now);
  } else {
    recordOpLocked(op_, OpCode::Cancelled, now);
  }
  clearSlotLocked();
  return true;
}

Machine::Withdraw Machine::cancelPresence(Op op, const std::string& token, const std::string& requestId) {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t now = now_();
  expireLocked(now);
  if (!requestId.empty() && (kind_ != Kind::Presence || requestId != requestId_)) {
    // The cancel token is the authorisation here: the id alone only says the
    // request is gone, and only to whoever holds it.
    for (const Issued& i : issued_) {
      if (i.serial != 0 && i.requestId == requestId) return staleLocked(i.serial);
    }
    return Withdraw::NotCancelled;
  }
  if (kind_ != Kind::Presence || op_ != op || cancelToken_.empty() || token.size() != cancelToken_.size())
    return Withdraw::NotCancelled;
  uint8_t diff = 0;  // constant time over the token
  for (size_t i = 0; i < token.size(); ++i) diff |= static_cast<uint8_t>(token[i] ^ cancelToken_[i]);
  if (diff != 0) return Withdraw::NotCancelled;
  recordOpLocked(op, OpCode::Cancelled, now);
  clearSlotLocked();  // drops the commit: nothing runs on a later press
  return Withdraw::Cancelled;
}

std::optional<Machine::Armed> Machine::awaitPresence(Op op, Commit commit, const std::string& owner) {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t now = now_();
  if (!takeSlotLocked(owner, now, true)) return std::nullopt;
  owner_ = owner;
  kind_ = Kind::Presence;
  op_ = op;
  commit_ = std::move(commit);
  cancelToken_ = token_ ? token_() : std::string();
  serial_ = nextSerialLocked();
  requestId_ = issueLocked(serial_, owner_);
  deadline_ = now + kExpiryMs;
  freshFrom_ = now;
  return Armed{kExpiryMs, cancelToken_, serial_, requestId_};
}

void Machine::dropSessionItems() {
  std::lock_guard<std::mutex> lock(mu_);
  if (typing_) typingWithdrawn_ = true;  // nothing more of it after the lock
  const bool sessionOp = kind_ == Kind::Presence && (!owner_.empty() || !publicOp(op_));
  if (kind_ == Kind::Type) lastLocked(req_, Code::Cancelled, now_());
  if (sessionOp) recordOpLocked(op_, OpCode::Cancelled, now_());
  if (kind_ == Kind::Type || sessionOp) clearSlotLocked();
}

bool Machine::withdrawUnowned(Op op) {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t now = now_();
  expireLocked(now);
  if (kind_ != Kind::Presence || op_ != op || !owner_.empty()) return false;
  recordOpLocked(op_, OpCode::Cancelled, now);
  clearSlotLocked();
  return true;
}

void Machine::setLinkReady(bool ready) {
  std::lock_guard<std::mutex> lock(mu_);
  linkReady_ = ready;
}

void Machine::runLocked(Decision& d) {
  d.effect = Effect::Run;
  // Armed with nothing plugged in: the computer there now is the one it starts on.
  if (req_.target.kind == Target::Kind::Usb && req_.usbSession == 0 && usbMounted_) req_.usbSession = usbSession_;
  d.run = std::move(req_);
  typing_ = true;
  typingSerial_ = d.run.serial;
  typingOwner_ = owner_;  // a sequence's next part goes back to the same owner
  typingWithdrawn_ = false;
  clearSlotLocked();
}

Decision Machine::takeLatchedPress() {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t now = now_();
  expireLocked(now);
  Decision d;
  if (latchedAt_ == 0) return d;
  if (kind_ != Kind::Type || typing_ || now - latchedAt_ > kConnectLatchMs) {
    latchedAt_ = 0;
    return d;
  }
  if (linkReady_) runLocked(d);
  return d;
}

void Machine::setUsbMounted(bool mounted) {
  std::lock_guard<std::mutex> lock(mu_);
  if (mounted == usbMounted_) return;
  usbMounted_ = mounted;
  if (mounted) {
    if (++usbSession_ == 0) usbSession_ = 1;  // 0 means "unbound"
    return;
  }
  if (kind_ == Kind::Type && req_.usbSession != 0) {
    const int64_t now = now_();
    lastLocked(req_, Code::HostChanged, now);
    clearSlotLocked();
    flashLocked(Indicator::Error, now, kFlashMs);
  }
}

bool HostWatch::pollUsb(int64_t now, bool unlocked, bool usbMounted, bool enabled) {
  if (!unlocked) {
    usbSeen_ = false;
    usbGoneAt_ = -1;
    bleUsed_.reset();
    return false;
  }
  if (usbMounted) {
    usbSeen_ = true;
    usbGoneAt_ = -1;
    return false;
  }
  if (!usbSeen_ || !enabled) return false;
  if (usbGoneAt_ < 0) usbGoneAt_ = now;
  if (now - usbGoneAt_ < kUsbGoneMs) return false;
  usbSeen_ = false;
  usbGoneAt_ = -1;
  return true;
}

bool HostWatch::bleLost(const BtAddr& addr, bool unlocked, bool enabled) {
  const bool hit = unlocked && enabled && bleUsed_ && *bleUsed_ == addr;
  if (hit) bleUsed_.reset();
  return hit;
}

bool Machine::comesBeforeFido(bool unlocked) {
  std::lock_guard<std::mutex> lock(mu_);
  expireLocked(now_());
  return !unlocked && kind_ == Kind::Presence && (op_ == Op::TrustBrowser || op_ == Op::Setup);
}

bool Machine::pressedBeforeCommitEnd(int64_t pressedAt) {
  std::lock_guard<std::mutex> lock(mu_);
  return pressedAt < committedAt_;
}

Decision Machine::onButton(Button b, bool unlocked, int64_t pressedAt) {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t now = now_();
  expireLocked(now);
  Decision d;
  if (pressedAt < freshFrom_) return d;  // Effect::None: queued before what is armed now
  if (b == Button::Short) {
    if (kind_ == Kind::Presence) {
      d.effect = Effect::Approve;
      d.op = op_;
      d.commit = std::move(commit_);
      running_ = op_;
      runningSerial_ = serial_;
      clearSlotLocked();
    } else if (kind_ == Kind::Type && !typing_ && req_.target.kind == Target::Kind::Ble && !linkReady_) {
      // Still connecting: typing now could only fail. Keep the action armed and
      // the press, which runs it if the host is ready soon (takeLatchedPress).
      latchedAt_ = now;
      d.effect = Effect::Blink;
      flashLocked(Indicator::Off, now, kBlinkMs);
    } else if (kind_ == Kind::Type && !typing_) {
      runLocked(d);
    } else if (!typing_) {
      d.effect = Effect::Blink;
      flashLocked(Indicator::Off, now, kBlinkMs);
    }
    return d;
  }
  if (kind_ == Kind::Type) lastLocked(req_, Code::Cancelled, now);
  if (kind_ == Kind::Presence) recordOpLocked(op_, OpCode::Cancelled, now);
  if (kind_ != Kind::None) {
    d.effect = Effect::Cancelled;
    clearSlotLocked();
  } else if (typing_ || running_) {
    d.effect = Effect::None;  // typing/committing cannot be interrupted midway
  } else if (unlocked) {
    d.effect = Effect::Lock;
  } else {
    d.effect = Effect::Blink;
    flashLocked(Indicator::Off, now, kBlinkMs);
  }
  return d;
}

Code Machine::mayGoOnLocked(const TypeRequest& req) const {
  if (req.usbSession != 0 && (!usbMounted_ || req.usbSession != usbSession_)) return Code::HostChanged;
  return typingWithdrawn_ ? Code::Cancelled : Code::Typed;
}

Code Machine::mayGoOn(const TypeRequest& req) {
  std::lock_guard<std::mutex> lock(mu_);
  return mayGoOnLocked(req);
}

void Machine::typingFinished(const TypeRequest& req, Code code) {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t now = now_();
  typing_ = false;
  typingSerial_ = 0;
  const std::string owner = std::move(typingOwner_);
  typingOwner_.clear();
  if (code == Code::Typed && req.what == What::Sequence && req.seq && req.part + 1 < req.seq->parts) {
    code = mayGoOnLocked(req);
    if (kind_ == Kind::None && code == Code::Typed) {  // waits for the {PRESS}: same request, next part
      kind_ = Kind::Type;
      owner_ = owner;  // still that session's: it alone may replace or cancel it (SPEC §12.5a)
      req_ = req;
      ++req_.part;
      serial_ = req_.serial;
      requestId_ = req_.requestId;
      deadline_ = now + kExpiryMs;
      freshFrom_ = now;  // {PRESS} means a new press, not one made while typing
      return;
    }
    if (code == Code::Typed) code = Code::Cancelled;  // replaced while this part typed
  }
  lastLocked(req, code, now);
  flashLocked(code == Code::Typed ? Indicator::Success : Indicator::Error, now, kFlashMs);
}

void Machine::commitFinished(bool ok) {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t now = now_();
  if (running_) {
    recordOpLocked(*running_, ok ? OpCode::Done : OpCode::Failed, now);
    finishedLocked(runningSerial_, true, Code::Failed, ok ? OpCode::Done : OpCode::Failed);
  }
  running_.reset();
  runningSerial_ = 0;
  freshFrom_ = committedAt_ = now;  // presses queued during the commit are dropped
  flashLocked(ok ? Indicator::Success : Indicator::Error, now, kFlashMs);
}

std::optional<OpResult> Machine::opResult() {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t now = now_();
  expireLocked(now);
  if (!opResult_) return std::nullopt;
  OpResult r = *opResult_;
  r.agoMs = now - opResultAt_;
  return r;
}

// Every presence op that ends without running (cancelled, expired, replaced)
// comes through here while it is still in the slot, so serial_ is its serial.
void Machine::recordOpLocked(Op op, OpCode code, int64_t at, bool superseded) {
  opResult_ = OpResult{op, code, 0};
  opResultAt_ = at;
  if (kind_ == Kind::Presence) finishedLocked(serial_, true, Code::Failed, code, superseded);
}

Machine::Track Machine::track(uint32_t serial) {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t now = now_();
  expireLocked(now);
  return trackLocked(serial, now);
}

std::optional<Machine::Track> Machine::trackRequest(const std::string& requestId, const std::string& caller) {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t now = now_();
  expireLocked(now);
  const Issued* i = findIssuedLocked(requestId, caller);
  if (!i) return std::nullopt;
  return trackLocked(i->serial, now);
}

Machine::Track Machine::trackLocked(uint32_t serial, int64_t now) {
  Track t;
  if (serial == 0) return t;
  if (kind_ != Kind::None && serial_ == serial) {
    t.presence = kind_ == Kind::Presence;
    const bool connecting = kind_ == Kind::Type && req_.target.kind == Target::Kind::Ble && !linkReady_;
    t.stage = connecting ? Track::Stage::Connecting : Track::Stage::Armed;
    t.expiresInMs = deadline_ - now;
    return t;
  }
  if ((typing_ && typingSerial_ == serial) || (running_ && runningSerial_ == serial)) {
    t.stage = Track::Stage::Running;
    t.presence = running_ && runningSerial_ == serial;
    return t;
  }
  // Newest first: a sequence part that typed and was armed again is not "finished".
  for (size_t i = 0; i < finished_.size(); ++i) {
    const Finished& f = finished_[(finishedNext_ + finished_.size() - 1 - i) % finished_.size()];
    if (f.serial != serial) continue;
    t.stage = Track::Stage::Finished;
    t.presence = f.presence;
    t.code = f.code;
    t.opCode = f.opCode;
    t.superseded = f.superseded;
    return t;
  }
  return t;
}

std::optional<Pending> Machine::pending() {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t now = now_();
  expireLocked(now);
  if (kind_ != Kind::Type) return std::nullopt;
  return view(req_, deadline_ - now, owner_);
}

std::optional<Result> Machine::last() {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t now = now_();
  expireLocked(now);
  if (!hasLast_) return std::nullopt;
  Result r = last_;
  r.agoMs = now - lastAt_;
  return r;
}

std::optional<Presence> Machine::presence() {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t now = now_();
  expireLocked(now);
  if (kind_ == Kind::Presence) return Presence{op_, true, deadline_ - now, owner_};
  if (running_) return Presence{*running_, false, 0, {}};
  return std::nullopt;
}

Indicator Machine::indicator(bool initialized, bool unlocked, bool blePairing) {
  std::lock_guard<std::mutex> lock(mu_);
  const int64_t now = now_();
  expireLocked(now);
  if (kind_ == Kind::Presence) return Indicator::AwaitPresence;
  if (typing_ || running_) return Indicator::Typing;
  if (kind_ == Kind::Type) return Indicator::Pending;
  if (now < flashUntil_) return flash_;
  if (blePairing) return Indicator::Pairing;
  if (!initialized) return Indicator::Setup;
  return unlocked ? Indicator::Idle : Indicator::Locked;
}

void Machine::expireLocked(int64_t now) {
  if (kind_ == Kind::None || now < deadline_) return;
  if (kind_ == Kind::Type) {
    // A Bluetooth host that never showed up is the more useful explanation.
    const bool noHost = req_.target.kind == Target::Kind::Ble && !linkReady_;
    lastLocked(req_, noHost ? Code::NoHost : Code::Expired, deadline_);
  } else {
    recordOpLocked(op_, OpCode::Expired, deadline_);
  }
  clearSlotLocked();
}

void Machine::clearSlotLocked() {
  kind_ = Kind::None;
  req_ = {};          // drops the slot's hold on any free text (wiped with the last one)
  commit_ = nullptr;  // destroys captured secrets of a dropped presence op
  cancelToken_.clear();
  requestId_.clear();
  latchedAt_ = 0;
  owner_.clear();
  serial_ = 0;
  deadline_ = 0;
}

void Machine::flashLocked(Indicator ind, int64_t now, int64_t ms) {
  flash_ = ind;
  flashUntil_ = now + ms;
}

bool validRequestId(const std::string& s) {
  if (s.size() != 32) return false;
  for (char c : s) {
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  return true;
}

const char* trackState(const Machine::Track& t) {
  using Stage = Machine::Track::Stage;
  switch (t.stage) {
    case Stage::Unknown: return "none";
    case Stage::Armed: return "armed";
    case Stage::Connecting:
    case Stage::Running: return "waiting";
    case Stage::Finished: break;
  }
  if (t.presence) return opCodeName(t.opCode);
  switch (t.code) {
    case Code::Typed: return "typed";
    case Code::Cancelled: return "cancelled";
    case Code::Expired: return "expired";
    default: return "failed";
  }
}

const char* trackCode(const Machine::Track& t) {
  if (t.stage != Machine::Track::Stage::Finished) return nullptr;
  if (t.superseded) return "superseded";
  return t.presence ? opCodeName(t.opCode) : codeName(t.code);
}

const char* whatName(What w) {
  switch (w) {
    case What::Username: return "username";
    case What::Password: return "password";
    case What::Both: return "both";
    case What::Totp: return "totp";
    case What::Test: return "test";
    case What::Text: return "text";
    case What::Sequence: return "sequence";
    case What::Probe: return "probe";
  }
  return "username";
}

std::optional<What> parseWhat(const std::string& s) {
  if (s == "username") return What::Username;
  if (s == "password") return What::Password;
  if (s == "both") return What::Both;
  if (s == "totp") return What::Totp;
  if (s == "sequence") return What::Sequence;
  return std::nullopt;  // "test", "text", "probe" are requested via {test|probe:true} / {text}, never via `what`
}

const char* opName(Op op) {
  switch (op) {
    case Op::Setup: return "setup";
    case Op::Wifi: return "wifi";
    case Op::Restore: return "restore";
    case Op::FactoryReset: return "factory_reset";
    case Op::HomeWifi: return "home_wifi";
    case Op::TrustBrowser: return "trust_browser";
    case Op::BlePair: return "ble_pair";
    case Op::Reveal: return "reveal";
    case Op::Backup: return "backup";
    case Op::Recovery: return "recovery";
    case Op::Unprotect: return "unprotect";
    case Op::Update: return "update";
    case Op::DeleteEntry: return "delete_entry";
    case Op::DeletePasskey: return "delete_passkey";
    case Op::PasskeysBackupOn: return "passkeys_backup_on";
    case Op::TokenCreate: return "token_create";
    case Op::AgentSave: return "agent_save";
    case Op::TagCreate: return "tag_create";
  }
  return "setup";
}

std::optional<Op> parseOp(const std::string& s) {
  for (Op op : {Op::Setup, Op::Wifi, Op::Restore, Op::FactoryReset, Op::HomeWifi, Op::TrustBrowser,
                Op::BlePair, Op::Reveal, Op::Backup, Op::Recovery, Op::Unprotect, Op::Update,
                Op::DeleteEntry, Op::DeletePasskey, Op::PasskeysBackupOn, Op::TokenCreate, Op::AgentSave,
                Op::TagCreate}) {
    if (s == opName(op)) return op;
  }
  return std::nullopt;
}

const char* opCodeName(OpCode c) {
  switch (c) {
    case OpCode::Done: return "done";
    case OpCode::Failed: return "failed";
    case OpCode::Expired: return "expired";
    case OpCode::Cancelled: return "cancelled";
  }
  return "failed";
}

const char* codeName(Code c) {
  switch (c) {
    case Code::Typed: return "typed";
    case Code::Cancelled: return "cancelled";
    case Code::Expired: return "expired";
    case Code::NoUsb: return "no_usb";
    case Code::NoHost: return "no_host";
    case Code::UnsupportedChar: return "unsupported_char";
    case Code::Failed: return "failed";
    case Code::HostChanged: return "host_changed";
    case Code::EntryChanged: return "entry_changed";
  }
  return "failed";
}

}  // namespace keyra::actions
