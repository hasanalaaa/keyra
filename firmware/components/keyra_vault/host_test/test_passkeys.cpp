// Passkey records and the FIDO wrapping key (vault_passkeys.cpp).
#include <algorithm>
#include <cstring>
#include <functional>

#include "check.hpp"
#include "rig.hpp"

using namespace keyra::vault;
using namespace keyra::vault::test;

namespace {
std::vector<uint8_t> blob(const char* s) { return std::vector<uint8_t>(s, s + std::strlen(s)); }
// The key new credentials are wrapped with.
Status firstKey(Vault& v, uint8_t out[32]) {
  uint8_t keys[kMaxPasskeyWrapKeys][32];
  size_t n = 0;
  const Status s = v.passkeyWrapKeys(keys, n);
  if (s == Status::Ok) CHECK(n == 1);
  if (s == Status::Ok) std::memcpy(out, keys[0], 32);
  return s;
}
}  // namespace

TEST(passkeys_need_unlock) {
  auto r = Rig::ready();
  (*r)->lock();
  std::vector<PasskeyRecord> out;
  uint32_t id = 0;
  uint8_t k[32];
  CHECK((*r)->passkeyList(out) == Status::Locked);
  CHECK((*r)->passkeyPut(id, blob("x")) == Status::Locked);
  CHECK((*r)->passkeyRemove(1) == Status::Locked);
  CHECK(firstKey(*r->v, k) == Status::Locked);
  CHECK((*r)->passkeyReset() == Status::Locked);
}

TEST(passkeys_round_trip_encrypted_and_survive_reboot) {
  auto r = Rig::ready();
  uint32_t id = 0;
  CHECK((*r)->passkeyPut(id, blob("github.com/hasan")) == Status::Ok);
  CHECK(id != 0);
  char name[16];
  std::snprintf(name, sizeof name, "f/%08x.bin", id);
  CHECK(r->storage.files.count(name) == 1);
  const auto& file = r->storage.files[name];
  CHECK(std::search(file.begin(), file.end(), std::begin("github"), std::end("github") - 1) == file.end());

  r->reboot();
  CHECK((*r)->init() == Status::Ok);
  CHECK((*r)->unlock(kPass, nullptr) == Status::Ok);
  std::vector<PasskeyRecord> out;
  CHECK((*r)->passkeyList(out) == Status::Ok);
  CHECK(out.size() == 1 && out[0].id == id && out[0].data == blob("github.com/hasan"));

  CHECK((*r)->passkeyPut(id, blob("replaced")) == Status::Ok);
  CHECK((*r)->passkeyList(out) == Status::Ok && out.size() == 1 && out[0].data == blob("replaced"));
  uint32_t missing = id + 1;
  CHECK((*r)->passkeyPut(missing, blob("y")) == Status::NotFound);
  CHECK((*r)->passkeyRemove(id) == Status::Ok);
  CHECK((*r)->passkeyRemove(id) == Status::NotFound);
  CHECK((*r)->passkeyList(out) == Status::Ok && out.empty());
}

TEST(passkey_record_bound_to_its_name) {
  auto r = Rig::ready();
  uint32_t a = 0, b = 0;
  CHECK((*r)->passkeyPut(a, blob("A")) == Status::Ok);
  CHECK((*r)->passkeyPut(b, blob("B")) == Status::Ok);
  char na[16], nb[16];
  std::snprintf(na, sizeof na, "f/%08x.bin", a);
  std::snprintf(nb, sizeof nb, "f/%08x.bin", b);
  r->storage.files[na] = r->storage.files[nb];  // swap a ciphertext under another id
  r->reboot();
  CHECK((*r)->init() == Status::Ok);
  CHECK((*r)->unlock(kPass, nullptr) == Status::Ok);  // entries unaffected
  // The swapped one does not open and has no contents; the other still works.
  std::vector<PasskeyRecord> out;
  CHECK((*r)->passkeyList(out) == Status::Ok && out.size() == 2);
  for (const auto& p : out) CHECK(p.data == (p.id == b ? blob("B") : std::vector<uint8_t>{}));
}

// One damaged record used to disable every passkey. It is left out, kept as it
// is, and only the owner removes it.
TEST(a_damaged_passkey_record_leaves_the_others_working) {
  const std::string backupPass = "backup pass phrase";
  auto path = [](uint32_t id) {
    char n[16];
    std::snprintf(n, sizeof n, "f/%08x.bin", id);
    return std::string(n);
  };
  const std::function<void(std::vector<uint8_t>&)> damages[] = {
      [](std::vector<uint8_t>& f) { f[20] ^= 1; },  // a flipped bit
      [](std::vector<uint8_t>& f) { f.resize(f.size() / 2); },
      [](std::vector<uint8_t>& f) { f.clear(); },
      [](std::vector<uint8_t>& f) { f[0] = 9; },  // a format this firmware does not know
  };
  for (const auto& damage : damages) {
    auto r = Rig::ready();
    uint32_t good = 0, bad = 0, other = 0;
    CHECK((*r)->passkeyPut(good, blob("good")) == Status::Ok && (*r)->passkeyPut(bad, blob("bad")) == Status::Ok &&
          (*r)->passkeyPut(other, blob("other")) == Status::Ok);
    std::string whole;  // from before the damage
    CHECK((*r)->exportBackup(backupPass, whole, true, 5) == Status::Ok);
    damage(r->storage.files[path(bad)]);
    const auto kept = r->storage.files[path(bad)];
    r->reboot();
    CHECK((*r)->init() == Status::Ok && (*r)->unlock(kPass, nullptr) == Status::Ok);

    auto contents = [&] {
      std::map<uint32_t, std::vector<uint8_t>> m;
      std::vector<PasskeyRecord> out;
      CHECK((*r)->passkeyList(out) == Status::Ok);
      for (auto& p : out) m[p.id] = p.data;
      return m;
    };
    auto now = contents();
    CHECK(now.size() == 3 && now[good] == blob("good") && now[other] == blob("other") && now[bad].empty());

    // Never written over: not by its id, and no new record gets it. It still takes its place.
    CHECK((*r)->passkeyPut(bad, blob("x")) == Status::Corrupt);
    CHECK((*r)->passkeyPut(good, blob("good 2")) == Status::Ok);
    uint32_t id = 0;
    for (size_t n = 3; n < kMaxPasskeys; ++n, id = 0) CHECK((*r)->passkeyPut(id, blob("new")) == Status::Ok && id != bad);
    CHECK((*r)->passkeyPut(id, blob("one too many")) == Status::Full);
    CHECK(r->storage.files[path(bad)] == kept);

    // A backup carries the others once the owner accepts that one is missing; an older
    // one brings the lost passkey back.
    std::string backup;
    CHECK((*r)->exportBackup(backupPass, backup, true, 5) == Status::Corrupt && backup.empty());
    CHECK((*r)->exportBackup(backupPass, backup, false) == Status::Ok);  // no passkeys: nothing is missing
    CHECK((*r)->exportBackup(backupPass, backup, true, 5, true) == Status::Ok);
    auto fresh = Rig::ready();
    PasskeyRestore pk;
    CHECK((*fresh)->importBackup(backupPass, backup, true, nullptr, nullptr, &pk) == Status::Ok);
    CHECK(pk.added == kMaxPasskeys - 1);
    now = contents();
    for (const auto& [x, data] : now)
      if (data == blob("new")) CHECK((*r)->passkeyRemove(x) == Status::Ok);
    CHECK((*r)->importBackup(backupPass, whole, false, nullptr, nullptr, &pk) == Status::Ok && pk.added == 2);  // "good" was edited
    now = contents();
    CHECK(std::any_of(now.begin(), now.end(), [](const auto& p) { return p.second == blob("bad"); }));
    CHECK(now[bad].empty() && r->storage.files[path(bad)] == kept);

    CHECK((*r)->passkeyRemove(bad) == Status::Ok && r->storage.files.count(path(bad)) == 0);
    CHECK(contents().count(bad) == 0);
  }
}

// A record that could not be read may be perfectly good: nothing goes on without it.
TEST(a_failed_read_of_a_passkey_record_is_not_a_damaged_one) {
  auto r = Rig::ready();
  uint32_t id = 0;
  CHECK((*r)->passkeyPut(id, blob("A")) == Status::Ok);
  char name[16];
  std::snprintf(name, sizeof name, "f/%08x.bin", id);
  r->reboot();
  CHECK((*r)->init() == Status::Ok && (*r)->unlock(kPass, nullptr) == Status::Ok);
  r->storage.failRead = name;
  const auto files = r->storage.files;
  std::vector<PasskeyRecord> out;
  uint32_t fresh = 0;
  std::string backup;
  CHECK((*r)->passkeyList(out) == Status::StorageError && out.empty());
  CHECK((*r)->passkeyPut(fresh, blob("B")) == Status::StorageError);
  CHECK((*r)->passkeyRemove(id) == Status::StorageError);
  CHECK((*r)->exportBackup("backup pass phrase", backup, true, 5) == Status::StorageError);  // never one short
  CHECK(r->storage.files == files);
  r->storage.failRead.clear();
  CHECK((*r)->passkeyList(out) == Status::Ok && out.size() == 1 && out[0].data == blob("A"));
}

TEST(passkey_limits) {
  auto r = Rig::ready();
  uint32_t id = 0;
  CHECK((*r)->passkeyPut(id, {}) == Status::Invalid);
  CHECK((*r)->passkeyPut(id, std::vector<uint8_t>(kMaxPasskeyRecord + 1, 1)) == Status::Invalid);
  for (size_t i = 0; i < kMaxPasskeys; ++i) {
    id = 0;
    CHECK((*r)->passkeyPut(id, blob("r")) == Status::Ok);
  }
  id = 0;
  CHECK((*r)->passkeyPut(id, blob("r")) == Status::Full);
}

TEST(wrap_key_stable_until_reset) {
  auto r = Rig::ready();
  uint8_t k1[32], k2[32], k3[32];
  CHECK(firstKey(*r->v, k1) == Status::Ok);
  CHECK(r->storage.files.count("fido.bin") == 1);
  CHECK((*r)->changePassphrase(kPass, "another long passphrase") == Status::Ok);
  r->reboot();
  CHECK((*r)->init() == Status::Ok);
  CHECK((*r)->unlock("another long passphrase", nullptr) == Status::Ok);
  CHECK(firstKey(*r->v, k2) == Status::Ok);
  CHECK(std::memcmp(k1, k2, 32) == 0);

  uint32_t id = 0;
  CHECK((*r)->passkeyPut(id, blob("x")) == Status::Ok);
  CHECK((*r)->passkeyReset() == Status::Ok);
  std::vector<PasskeyRecord> out;
  CHECK((*r)->passkeyList(out) == Status::Ok && out.empty());
  CHECK(firstKey(*r->v, k3) == Status::Ok);
  CHECK(std::memcmp(k1, k3, 32) != 0);
}

TEST(factory_reset_and_setup_drop_passkeys) {
  auto r = Rig::ready();
  uint32_t id = 0;
  uint8_t k[32];
  CHECK((*r)->passkeyPut(id, blob("x")) == Status::Ok);
  CHECK(firstKey(*r->v, k) == Status::Ok);
  CHECK((*r)->factoryReset() == Status::Ok);
  CHECK((*r)->setup(kPass) == Status::Ok);
  std::vector<PasskeyRecord> out;
  CHECK((*r)->passkeyList(out) == Status::Ok && out.empty());
  CHECK(r->storage.files.count("fido.bin") == 0);
}

TEST(fido_pin_record_encrypted_known_while_locked_gone_with_reset) {
  auto r = Rig::ready();
  std::vector<uint8_t> out;
  CHECK(!(*r)->fidoPinSet());
  CHECK((*r)->fidoPinRead(out) == Status::NotFound);
  CHECK((*r)->fidoPinWrite(blob("pin-record-secret")) == Status::Ok);
  const auto& file = r->storage.files["fidopin.bin"];
  CHECK(std::search(file.begin(), file.end(), std::begin("secret"), std::end("secret") - 1) == file.end());
  CHECK((*r)->fidoPinWrite(std::vector<uint8_t>(kMaxFidoPinRecord + 1, 1)) == Status::Invalid);

  r->reboot();
  CHECK((*r)->init() == Status::Ok);
  CHECK((*r)->fidoPinSet());  // locked: only whether one exists
  r->storage.dead = true;  // unreadable is not "no PIN": that would let anyone set a new one
  CHECK((*r)->fidoPinSet());
  r->storage.dead = false;
  CHECK((*r)->fidoPinRead(out) == Status::Locked);
  CHECK((*r)->fidoPinWrite(blob("x")) == Status::Locked);
  CHECK((*r)->unlock(kPass, nullptr) == Status::Ok);
  CHECK((*r)->fidoPinRead(out) == Status::Ok && out == blob("pin-record-secret"));

  // A tampered file is Corrupt, not a missing PIN.
  r->storage.files["fidopin.bin"][20] ^= 1;
  CHECK((*r)->fidoPinRead(out) == Status::Corrupt);
  CHECK((*r)->fidoPinWrite(blob("again")) == Status::Ok);

  CHECK((*r)->passkeyReset() == Status::Ok);  // authenticatorReset takes the PIN too
  CHECK(!(*r)->fidoPinSet());
  CHECK((*r)->fidoPinWrite(blob("again")) == Status::Ok);
  CHECK((*r)->fidoPinWrite({}) == Status::Ok);  // empty = remove
  CHECK(!(*r)->fidoPinSet() && r->storage.files.count("fidopin.bin") == 0);
}

TEST(fido_pin_survives_replace_restore) {
  auto r = Rig::ready();
  uint32_t id = 0;
  CHECK((*r)->passkeyPut(id, blob("rp/user")) == Status::Ok);
  std::string backup;
  CHECK((*r)->exportBackup("backup pass phrase", backup, true, 5) == Status::Ok);
  CHECK(backup.find("fidopin") == std::string::npos);
  CHECK((*r)->fidoPinWrite(blob("pin")) == Status::Ok);
  CHECK((*r)->importBackup("backup pass phrase", backup, true, nullptr, nullptr, nullptr) == Status::Ok);
  std::vector<uint8_t> out;
  CHECK((*r)->fidoPinRead(out) == Status::Ok && out == blob("pin"));
}

TEST_MAIN()
