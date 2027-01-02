// Auto-type sequences (SPEC §10.4) end to end on the host: parsed with the
// vault's grammar, run through the real typing engine over a fake keyboard
// link, and armed again by the actions machine at every {PRESS}.
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "actions.hpp"
#include "keymap.hpp"
#include "keyra_test.hpp"
#include "sequence_run.hpp"
#include "typer.hpp"

using namespace keyra;
using actions::Code;

namespace {

bool withdrew(keyra::actions::Machine::Withdraw w) { return w == keyra::actions::Machine::Withdraw::Cancelled; }

struct Report {
  uint8_t mod, key;
};

class FakeLink : public hid::Transport {
 public:
  std::vector<Report> sent;
  int failAt = -1;  // index of the one send that fails (a glitch); -1 = never
  int attempts = 0;
  bool ready() override { return true; }
  bool capsLock() override { return false; }
  void delayMs(uint32_t) override {}
  bool send(uint8_t mod, uint8_t key) override {
    if (attempts++ == failAt) return false;
    sent.push_back({mod, key});
    return true;
  }
  bool released() const { return !sent.empty() && sent.back().mod == 0 && sent.back().key == 0; }
  size_t presses() const {
    size_t n = 0;
    for (const Report& r : sent) n += r.key != 0;
    return n;
  }
  bool any(uint8_t key) const {
    for (const Report& r : sent)
      if (r.key == key) return true;
    return false;
  }
  bool onlyShiftOrAltGr() const {
    for (const Report& r : sent)
      if (r.mod & ~(hid::MOD_LEFT_SHIFT | hid::MOD_RIGHT_ALT)) return false;
    return true;
  }
};

Code fromHid(hid::Result r) {
  switch (r) {
    case hid::Result::Ok: return Code::Typed;
    case hid::Result::Unsupported: return Code::UnsupportedChar;
    case hid::Result::NotMounted: return Code::NoUsb;
    default: return Code::Failed;
  }
}

class EngineKeys : public api::seqrun::Keys {
 public:
  FakeLink link;
  hid::Typer typer;
  hid::Options opt;
  uint32_t waited = 0;
  std::function<Code()> mayGoOn = [] { return Code::Typed; };  // HidKeys asks Machine::mayGoOn
  std::function<void()> onDelay = [] {};
  bool typeable(const std::string& t) override { return hid::typeable(t.c_str(), opt.layout); }
  Code text(const std::string& t) override {
    const Code c = mayGoOn();
    return c == Code::Typed ? fromHid(typer.type(link, t.c_str(), opt)) : c;
  }
  Code key(uint8_t k) override {
    const Code c = mayGoOn();
    return c == Code::Typed ? fromHid(typer.tap(link, k, opt)) : c;
  }
  void delayMs(uint32_t ms) override {
    waited += ms;
    onDelay();
  }
};

std::shared_ptr<actions::SeqJob> job(const char* src) {
  auto j = std::make_shared<actions::SeqJob>();
  CHECK(api::seqrun::build(src, *j) == seq::Error::None);
  return j;
}

api::seqrun::Fields fields() { return {"ann", "pw!", "123456"}; }

void typesAPart() {
  auto j = job("{USERNAME}{TAB}{PASSWORD}{DELAY 500}{ENTER}");
  EngineKeys k;
  CHECK(api::seqrun::runPart(*j, 0, fields(), k) == Code::Typed);
  // a n n, Tab, p w Shift+1, Enter: every key released after it.
  CHECK_EQ(k.link.presses(), size_t{8});
  CHECK(k.link.any(0x2B) && k.link.any(0x28));
  CHECK(k.link.released() && k.link.onlyShiftOrAltGr());
  CHECK_EQ(k.waited, 500u);
  CHECK(j->preview == "{USERNAME}{TAB}{PASSWORD}{DELAY 500}{ENTER}");
}

void literalTextIsMaskedAndTyped() {
  auto j = job("{USERNAME}@corp{TAB}{TOTP}");
  CHECK(j->preview == "{USERNAME}\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2{TAB}{TOTP}");
  EngineKeys k;
  CHECK(api::seqrun::runPart(*j, 0, fields(), k) == Code::Typed);
  CHECK_EQ(k.link.presses(), size_t{3 + 5 + 1 + 6});
  auto n = api::seqrun::needs(*j);
  CHECK(n.username && !n.password && n.totp);
}

void unsupportedTypesNothing() {
  auto j = job("{USERNAME}{TAB}{PASSWORD}");
  EngineKeys k;
  CHECK(hid::findLayout("ar", k.opt.layout));  // no Latin letters on an Arabic host
  CHECK(api::seqrun::checkAll(*j, fields(), k) == Code::UnsupportedChar);
  CHECK(api::seqrun::runPart(*j, 0, fields(), k) == Code::UnsupportedChar);
  CHECK(k.link.sent.empty());
  // A password in a later part is checked at the first press too.
  auto j2 = job("123{PRESS}{PASSWORD}");
  CHECK(api::seqrun::checkAll(*j2, fields(), k) == Code::UnsupportedChar);
  api::seqrun::Fields empty = fields();
  empty.password.clear();  // the entry lost its password since it was armed
  k.opt.layout = hid::kLayoutUs;
  CHECK(api::seqrun::checkAll(*j2, empty, k) == Code::Failed);
}

void failureStopsAndReleases() {
  // A glitch at any key press: the part stops there (nothing after it is
  // typed, so no Enter submits a half-typed form) and every key is released.
  auto j = job("{USERNAME}{TAB}{PASSWORD}{ENTER}");
  EngineKeys whole;
  CHECK(api::seqrun::runPart(*j, 0, fields(), whole) == Code::Typed);
  for (size_t at = 0; at < whole.link.sent.size(); ++at) {
    if (whole.link.sent[at].key == 0) continue;  // glitches on key-downs (a failed release is retried)
    EngineKeys k;
    k.link.failAt = static_cast<int>(at);
    CHECK(api::seqrun::runPart(*j, 0, fields(), k) == Code::Failed);
    CHECK(k.link.released());
    CHECK(!k.link.any(0x28));  // Enter is the last key: a glitch anywhere means no submit
  }
}

void partsSplitAtPress() {
  auto j = job("{USERNAME}{ENTER}{PRESS}{PASSWORD}{ENTER}");
  CHECK_EQ(j->parts, 2);
  EngineKeys a, b;
  CHECK(api::seqrun::runPart(*j, 0, fields(), a) == Code::Typed);
  CHECK_EQ(a.link.presses(), size_t{4});  // a n n Enter
  CHECK(api::seqrun::runPart(*j, 1, fields(), b) == Code::Typed);
  CHECK_EQ(b.link.presses(), size_t{4});  // p w ! Enter
  EngineKeys c;
  CHECK(api::seqrun::runPart(*j, 2, fields(), c) == Code::Failed);
  CHECK(c.link.sent.empty());
}

void builtInMatchesBoth() {
  CHECK(api::seqrun::builtIn(false, false) == "{USERNAME}{TAB}{PASSWORD}");
  CHECK(api::seqrun::builtIn(true, true) == "{USERNAME}{ENTER}{PASSWORD}{ENTER}");
}

// The actions machine: one press per part, a fresh 60 s for each, and the
// result only at the end.
int64_t g_now = 1000;

void machineWaitsForEachPress() {
  actions::Machine m([] { return g_now; });
  actions::TypeRequest r{9, "Bank", actions::What::Sequence, false, {}, nullptr, job("a{PRESS}b{PRESS}c"), 0};
  m.arm(r, "s");
  auto p = m.pending();
  CHECK(p && p->req.part == 0 && p->req.seq->parts == 3);
  for (uint8_t part = 0; part < 3; ++part) {
    actions::Decision d = m.onButton(actions::Button::Short, true, g_now);
    CHECK(d.effect == actions::Effect::Run && d.run.part == part);
    CHECK(!m.pending().has_value());
    g_now += 5000;
    m.typingFinished(d.run, Code::Typed);
    p = m.pending();
    if (part < 2) {
      CHECK(p && p->req.part == part + 1 && p->expiresInMs == actions::kExpiryMs);
      CHECK(!m.last().has_value());
      CHECK(m.indicator(true, true, false) == actions::Indicator::Pending);
    } else {
      CHECK(!p.has_value());
      CHECK(m.last() && m.last()->code == Code::Typed);
    }
  }
}

void waitingPartExpiresOrCancels() {
  actions::Machine m([] { return g_now; });
  actions::TypeRequest r{9, "Bank", actions::What::Sequence, false, {}, nullptr, job("a{PRESS}b"), 0};
  m.arm(r, "s");
  actions::Decision d = m.onButton(actions::Button::Short, true, g_now);
  m.typingFinished(d.run, Code::Typed);
  g_now += actions::kExpiryMs;
  CHECK(!m.pending().has_value());
  CHECK(m.last()->code == Code::Expired);

  m.arm(r, "s");
  d = m.onButton(actions::Button::Short, true, g_now);
  m.typingFinished(d.run, Code::Typed);
  CHECK(m.onButton(actions::Button::Long, true, g_now).effect == actions::Effect::Cancelled);
  CHECK(m.last()->code == Code::Cancelled);

  // A failed part ends the sequence.
  m.arm(r, "s");
  d = m.onButton(actions::Button::Short, true, g_now);
  m.typingFinished(d.run, Code::UnsupportedChar);
  CHECK(!m.pending().has_value());
  CHECK(m.last()->code == Code::UnsupportedChar);

  // Something else armed while a part typed: the sequence does not come back.
  m.arm(r, "s");
  d = m.onButton(actions::Button::Short, true, g_now);
  actions::TypeRequest other{1, "Mail", actions::What::Password, false, {}, nullptr, nullptr, 0};
  m.arm(other, "s");
  m.typingFinished(d.run, Code::Typed);
  CHECK(m.pending() && m.pending()->req.id == 1);
  CHECK(m.last()->code == Code::Cancelled);

  // Lock drops a waiting sequence like any armed action.
  withdrew(m.cancel("s", nullptr));
  m.arm(r, "s");
  d = m.onButton(actions::Button::Short, true, g_now);
  m.typingFinished(d.run, Code::Typed);
  m.dropSessionItems();
  CHECK(!m.pending().has_value());
}

// The session that armed a sequence owns every part of it (SPEC §12.5a), not
// just the first: only it may replace or cancel a waiting part, and another
// session gets busy at every part.
void everyPartKeepsItsOwner() {
  actions::Machine m([] { return g_now; });
  actions::TypeRequest r{9, "Bank", actions::What::Sequence, false, {}, nullptr, job("a{PRESS}b{PRESS}c"), 0};
  actions::TypeRequest other{1, "Mail", actions::What::Password, false, {}, nullptr, nullptr, 0};
  m.arm(r, "s");
  for (uint8_t part = 0; part < 2; ++part) {
    actions::Decision d = m.onButton(actions::Button::Short, true, g_now);
    CHECK(d.effect == actions::Effect::Run && d.run.part == part);
    m.typingFinished(d.run, Code::Typed);
    auto p = m.pending();
    CHECK(p && p->req.part == part + 1 && p->owner == "s");
    CHECK(!m.arm(other, "t").has_value());  // someone else: busy
    CHECK(!m.cancelOwned("t"));
    CHECK(m.pending() && m.pending()->req.id == 9);
  }
  // The owner may cancel the waiting last part.
  CHECK(m.cancelOwned("s"));
  CHECK(!m.pending().has_value());
  CHECK(m.last()->code == Code::Cancelled);

  // ...or replace it with something else.
  m.arm(r, "s");
  actions::Decision d = m.onButton(actions::Button::Short, true, g_now);
  m.typingFinished(d.run, Code::Typed);
  auto p = m.arm(other, "s");
  CHECK(p && p->req.id == 1 && p->owner == "s");
  CHECK(m.last()->code == Code::Cancelled && m.last()->title == "Bank");
}

// A session that ends while a part is typing (trusted browser removed) does
// not get its next part armed again.
void endedOwnerGetsNoNextPart() {
  actions::Machine m([] { return g_now; });
  actions::TypeRequest r{9, "Bank", actions::What::Sequence, false, {}, nullptr, job("a{PRESS}b"), 0};
  m.arm(r, "s");
  actions::Decision d = m.onButton(actions::Button::Short, true, g_now);
  CHECK(!m.cancelOwned("t"));  // not theirs
  CHECK(m.cancelOwned("s"));
  m.typingFinished(d.run, Code::Typed);
  CHECK(!m.pending().has_value());
  CHECK(m.last()->code == Code::Cancelled);

  // The same after a lock.
  m.arm(r, "s");
  d = m.onButton(actions::Button::Short, true, g_now);
  m.dropSessionItems();
  m.typingFinished(d.run, Code::Typed);
  CHECK(!m.pending().has_value());
  CHECK(m.last()->code == Code::Cancelled);

  // And a withdrawal does not leak into the next sequence.
  m.arm(r, "s");
  d = m.onButton(actions::Button::Short, true, g_now);
  m.typingFinished(d.run, Code::Typed);
  CHECK(m.pending() && m.pending()->req.part == 1);
}

actions::TypeRequest usbSequence(const char* src) {
  actions::TypeRequest r{9, "Bank", actions::What::Sequence, false, {}, nullptr, job(src), 0};
  r.target.kind = api::Target::Kind::Usb;
  return r;
}

// Every part goes to the computer the sequence started on. Another one (or the
// same, plugged in again) while a part is typed ends it: no next part waits.
void sequenceStaysOnItsComputer() {
  for (const bool pluggedWhenArmed : {true, false}) {
    actions::Machine m([] { return g_now; });
    m.setUsbMounted(pluggedWhenArmed);
    m.arm(usbSequence("a{PRESS}b"), "s");
    m.setUsbMounted(true);  // armed with nothing plugged in: bound by the first press
    actions::Decision d = m.onButton(actions::Button::Short, true, g_now);
    CHECK(d.effect == actions::Effect::Run && m.mayGoOn(d.run) == Code::Typed);
    m.setUsbMounted(false);
    m.setUsbMounted(true);  // swapped just as the last key of the part went out
    m.typingFinished(d.run, Code::Typed);
    CHECK(!m.pending().has_value());
    CHECK(m.last() && m.last()->code == Code::HostChanged);
    CHECK(m.onButton(actions::Button::Short, true, g_now).effect == actions::Effect::Blink);

    // The next sequence is free of it.
    m.arm(usbSequence("a{PRESS}b"), "s");
    d = m.onButton(actions::Button::Short, true, g_now);
    m.typingFinished(d.run, Code::Typed);
    CHECK(m.pending() && m.pending()->req.part == 1);
  }
}

// A lock, or another computer, in the middle of a part: nothing after it is typed.
void partStopsAtALockOrAnotherComputer() {
  const auto s = usbSequence("{USERNAME}{TAB}{DELAY 1000}{PASSWORD}{ENTER}");
  for (const bool lock : {true, false}) {
    actions::Machine m([] { return g_now; });
    m.setUsbMounted(true);
    m.arm(s, "s");
    actions::Decision d = m.onButton(actions::Button::Short, true, g_now);
    EngineKeys k;
    k.mayGoOn = [&] { return m.mayGoOn(d.run); };
    k.onDelay = [&] {
      if (lock) return m.dropSessionItems();
      m.setUsbMounted(false);
      m.setUsbMounted(true);
    };
    const Code c = api::seqrun::runPart(*d.run.seq, 0, fields(), k);
    CHECK(c == (lock ? Code::Cancelled : Code::HostChanged));
    CHECK_EQ(k.link.presses(), size_t{4});  // a n n Tab
    CHECK(k.link.released());
    m.typingFinished(d.run, c);
    CHECK(m.last() && m.last()->code == c);
  }
}

}  // namespace

int main() {
  sequenceStaysOnItsComputer();
  partStopsAtALockOrAnotherComputer();
  typesAPart();
  literalTextIsMaskedAndTyped();
  unsupportedTypesNothing();
  failureStopsAndReleases();
  partsSplitAtPress();
  builtInMatchesBoth();
  machineWaitsForEachPress();
  waitingPartExpiresOrCancels();
  everyPartKeepsItsOwner();
  endedOwnerGetsNoNextPart();
  return KEYRA_TEST_RESULT();
}
