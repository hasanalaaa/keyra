// Damaged accounts (docs/SPEC.md §6.1): what was read whole and does not open
// keeps its file and its place, and keeps nobody out of the rest. Both layouts;
// the move to the tail is in test_migrate.cpp.
#include <algorithm>
#include <functional>
#include <memory>
#include <set>

#include "check.hpp"
#include "core/backup_format.hpp"
#include "core/backup_stream.hpp"
#include "rig.hpp"
#include "vault_state.hpp"

using namespace keyra::vault;
using namespace keyra::vault::test;

namespace {

using Files = std::map<std::string, std::vector<uint8_t>>;
constexpr char kBackupPass[] = "backup pass phrase";

std::string fileOf(uint32_t id) { return bucketLayout() ? bucket::path(bucket::of(id)) : entryFile(id); }
bool together(uint32_t a, uint32_t b) { return fileOf(a) == fileOf(b); }

// A flipped bit in the account's own record; in layout 2 the bucket still parses.
void damageRecord(MemStorage& s, uint32_t id) {
  auto rec = entryRecord(s, id);
  rec.back() ^= 1;
  setEntryRecord(s, id, rec);
}

void fill(Vault& v, size_t n, const std::string& prefix = "account ") {
  for (size_t i = 0; i < n; ++i) {
    Entry e = sample(prefix + std::to_string(i));
    CHECK(v.put(e) == Status::Ok);
  }
}

// An account with a neighbour in the same bucket (layout 2), and that neighbour
// (layout 1, where there is none: any other account).
std::pair<uint32_t, uint32_t> neighbours(Vault& v) {
  const auto all = entriesOf(v);
  for (const auto& [a, e] : all)
    for (const auto& [b, f] : all)
      if (a != b && (together(a, b) || !bucketLayout())) return {a, b};
  std::abort();
}

Status relock(Rig& r) {
  r->lock();
  return r->unlock(kPass, nullptr);
}

// A v3 backup of exactly these accounts.
std::string backupOf(OpenSslCrypto& crypto, const std::vector<Entry>& entries) {
  SecureString plain = "{\"entries\":[";
  for (const Entry& e : entries) {
    if (&e != &entries.front()) plain += ',';
    backup::writeEntry(plain, e);
  }
  plain += "]}";
  backup::Envelope env;
  env.iterations = kTestIterations;
  CHECK(crypto.random(env.salt, sizeof env.salt) && crypto.random(env.iv, sizeof env.iv));
  uint8_t key[32];
  CHECK(crypto.pbkdf2Sha256(kBackupPass, env.salt, sizeof env.salt, env.iterations, key, sizeof key));
  env.data.resize(plain.size() + 16);
  CHECK(crypto.gcmSeal(key, env.iv, nullptr, 0, reinterpret_cast<const uint8_t*>(plain.data()), plain.size(),
                       env.data.data()));
  wipe(plain);
  return backup::writeEnvelope(env);
}

bool sameEntries(const std::map<uint32_t, Entry>& a, const std::map<uint32_t, Entry>& b) {
  return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const auto& x, const auto& y) {
           return x.first == y.first && same(x.second, y.second);
         });
}

// Opens no account (the crypto engine fails), or hands out scripted ids first.
struct TestCrypto : OpenSslCrypto {
  bool engineDown = false;
  std::vector<uint32_t> ids;  // the next 4-byte draws, last first
  Open gcmOpen(const uint8_t key[32], const uint8_t iv[12], const uint8_t* aad, size_t aadLen, const uint8_t* in,
               size_t n, uint8_t* out) override {
    if (engineDown && std::string(reinterpret_cast<const char*>(aad), aadLen).compare(0, 8, "keyra/e/") == 0)
      return Open::Error;
    return OpenSslCrypto::gcmOpen(key, iv, aad, aadLen, in, n, out);
  }
  bool random(uint8_t* out, size_t n) override {
    if (n != 4 || ids.empty()) return OpenSslCrypto::random(out, n);
    std::copy_n(reinterpret_cast<const uint8_t*>(&ids.back()), 4, out);
    ids.pop_back();
    return true;
  }
};

}  // namespace

// (a) An account that could not be read may be perfectly good: nothing goes on without it.
TEST(an_error_is_not_damage_and_still_stops_the_unlock) {
  auto r = Rig::ready();
  fill(*r->v, 5);
  Entry big = sample("big");
  big.notes = std::string(1777, 'n');  // its plaintext has a size of its own
  CHECK((*r)->put(big) == Status::Ok);
  const auto all = entriesOf(*r->v);
  const Files files = r->storage.files;

  r->storage.failRead = fileOf(big.id);
  CHECK(relock(*r) == Status::StorageError && !(*r)->unlocked());
  r->storage.failRead.clear();

  failAllocOf = entryRecord(r->storage, big.id).size() - 29;
  CHECK(relock(*r) == Status::StorageError && !(*r)->unlocked());
  failAllocOf = 0;

  TestCrypto crypto;
  Vault v(Platform{r->storage, r->counter, crypto, r->clock}, Vault::Options{kTestIterations});
  CHECK(v.init() == Status::Ok);
  crypto.engineDown = true;
  CHECK(v.unlock(kPass, nullptr) == Status::StorageError && !v.unlocked());
  crypto.engineDown = false;
  CHECK(v.unlock(kPass, nullptr) == Status::Ok && v.damage().files == 0);

  CHECK(!r->counter.damaged && r->storage.files == files);
  CHECK(relock(*r) == Status::Ok && (*r)->damage().files == 0 && sameEntries(entriesOf(*r->v), all));
}

// (b) A vault of which nothing opens is a wrong key or a lost filesystem.
TEST(nothing_that_opens_is_still_corrupt) {
  auto r = Rig::ready();
  fill(*r->v, 3);
  Entry last = sample("last");
  last.burnAfter = 1;
  CHECK((*r)->put(last) == Status::Ok);
  std::vector<uint32_t> ids;
  for (const auto& [id, e] : entriesOf(*r->v))
    if (id != last.id && !(bucketLayout() && together(id, last.id))) ids.push_back(id);
  const Files good = r->storage.files;
  for (const auto& [path, bytes] : good)
    if (path.compare(0, 2, "e/") == 0 || path.compare(0, 2, "b/") == 0) r->storage.files[path].resize(3);
  CHECK(relock(*r) == Status::Corrupt && !(*r)->unlocked());
  CHECK(r->counter.value == 0);  // the passphrase was right

  // One that opens is enough. It cannot be removed, by hand or by its last use:
  // the next unlock would find nothing that opens and keep the owner out.
  r->storage.files[fileOf(last.id)] = good.at(fileOf(last.id));
  CHECK(relock(*r) == Status::Ok);
  for (const auto& [id, e] : entriesOf(*r->v))
    if (id != last.id) CHECK((*r)->remove(id) == Status::Ok);  // in layout 2 it may have had company
  const Files before = r->storage.files;
  CHECK((*r)->checkChange(last.id, true) == Status::Corrupt && (*r)->checkChange(last.id, false) == Status::Ok);
  CHECK((*r)->remove(last.id) == Status::Corrupt);
  bool burned = true;
  CHECK((*r)->touch(last.id, 1900000000, true, &burned) == Status::Corrupt && !burned);
  CHECK(r->storage.files == before);
  CHECK(relock(*r) == Status::Ok && entriesOf(*r->v).count(last.id) == 1);
}

// (c) Nothing the owner does with the other accounts changes a damaged file,
// gives its id away or is half done because of it.
TEST(a_damaged_file_is_never_written) {
  auto r = Rig::ready();
  fill(*r->v, 150);
  const auto [bad, beside] = neighbours(*r->v);
  const auto all = entriesOf(*r->v);
  damageRecord(r->storage, bad);
  const std::string path = fileOf(bad);
  const auto kept = r->storage.files.at(path);
  CHECK(relock(*r) == Status::Ok);
  auto now = entriesOf(*r->v);
  CHECK(now.size() == all.size() - 1 && now.count(bad) == 0 && now.count(beside) == 1);  // its neighbours are read
  for (const auto& [id, e] : now) CHECK(same(e, all.at(id)));

  // The damaged account itself is not there to be changed.
  Entry e = all.at(bad);
  CHECK((*r)->put(e) == Status::NotFound && (*r)->remove(bad) == Status::NotFound);
  CHECK((*r)->touch(bad, 1, false, nullptr) == Status::NotFound && (*r)->checkChange(bad, true) == Status::NotFound);

  // Its neighbours in the bucket are refused, with nothing changed; the others work.
  size_t refused = 0;
  for (auto [id, old] : now) {
    Entry edit = old;
    edit.password = "edited";
    const Files before = r->storage.files;
    const Status want = bucketLayout() && together(id, bad) ? Status::Corrupt : Status::Ok;
    CHECK((*r)->checkChange(id, false) == want);
    CHECK((*r)->put(edit) == want && (*r)->touch(id, 1900000000, false, nullptr) == want);
    if (want == Status::Ok) continue;
    ++refused;
    CHECK((*r)->remove(id) == Status::Corrupt);
    CHECK(r->storage.files == before);
    Entry still;
    CHECK((*r)->get(id, still) == Status::Ok && same(still, old));
  }
  CHECK((refused > 0) == bucketLayout());

  // New accounts go elsewhere, also when the draw is the damaged id.
  fill(*r->v, 300, "new ");
  for (const auto& [id, x] : entriesOf(*r->v)) CHECK(now.count(id) || !together(id, bad));
  TestCrypto crypto;
  Vault v(Platform{r->storage, r->counter, crypto, r->clock}, Vault::Options{kTestIterations});
  CHECK(v.init() == Status::Ok && v.unlock(kPass, nullptr) == Status::Ok);
  crypto.ids = {bad, bad};
  Entry drawn = sample("drawn");
  CHECK(v.put(drawn) == Status::Ok && crypto.ids.empty() && !together(drawn.id, bad));

  CHECK(r->storage.files.at(path) == kept);
  CHECK(relock(*r) == Status::Ok && (*r)->damage().files == 1);
}

// (c) Damaged accounts keep their places under the limit, for new accounts and a merge.
TEST(damaged_accounts_count_toward_the_limit) {
  auto r = Rig::ready();
  const size_t max = (*r)->maxEntries();
  std::vector<Entry> entries;
  for (size_t i = 0; i < max; ++i) {
    entries.push_back(sample("account " + std::to_string(i)));
    entries.back().id = uint32_t(i + 1) * 2654435761u;  // distinct, scattered over the buckets
  }
  CHECK((*r)->importBackup(kBackupPass, backupOf(r->crypto, entries), true, nullptr, nullptr) == Status::Ok);
  const std::string one = backupOf(r->crypto, {sample("merged")});
  const uint32_t bad = entries[7].id;
  const auto whole = r->storage.files.at(fileOf(bad));

  damageRecord(r->storage, bad);
  CHECK(relock(*r) == Status::Ok && entriesOf(*r->v).size() == max - 1);
  Entry e = sample("one too many");
  CHECK((*r)->put(e) == Status::Full);
  CHECK((*r)->importBackup(kBackupPass, one, false, nullptr, nullptr) == Status::Full);
  for (const Entry& x : entries)
    if (!together(x.id, bad)) {
      CHECK((*r)->remove(x.id) == Status::Ok);
      break;
    }
  CHECK((*r)->put(e) == Status::Ok);
  e.id = 0;
  CHECK((*r)->put(e) == Status::Full);

  // A bucket that does not even say how many it holds counts as its share of a full vault.
  if (!bucketLayout()) return;
  r->storage.files[fileOf(bad)] = whole;
  r->storage.files[fileOf(bad)].push_back(0);
  CHECK(relock(*r) == Status::Ok && entriesOf(*r->v).size() < max - 30);
  CHECK((*r)->put(e) == Status::Full);
}

// (e) A backup that misses an account never passes for a whole one.
TEST(a_backup_beside_damage_has_to_be_accepted) {
  auto r = Rig::ready();
  fill(*r->v, 40);
  const uint32_t bad = entriesOf(*r->v).begin()->first;
  CHECK((*r)->checkExport(true, false) == Status::Ok);
  damageRecord(r->storage, bad);
  CHECK(relock(*r) == Status::Ok);
  const auto readable = entriesOf(*r->v);

  size_t sent = 0;
  auto count = [&sent](const char*, size_t n) { return sent += n, true; };
  CHECK((*r)->checkExport(false, false) == Status::Corrupt && (*r)->checkExport(true, false) == Status::Corrupt);
  CHECK((*r)->exportBackupStream(kBackupPass, count) == Status::Corrupt && sent == 0);

  CHECK((*r)->checkExport(false, true) == Status::Ok);
  std::string backup;
  CHECK((*r)->exportBackup(kBackupPass, backup, false, 0, true) == Status::Ok);
  // The same v3 file as ever: the strict reader that every v3 firmware has takes it.
  auto fresh = Rig::ready();
  BackupImport prepared;
  size_t pos = 0;
  CHECK((*fresh)->prepareBackupStream(kBackupPass, [&](char* out, size_t cap, size_t& got) {
          got = std::min(cap, backup.size() - pos);
          std::copy_n(backup.data() + pos, got, out);
          pos += got;
          return true;
        }, prepared) == Status::Ok);
  CHECK((*fresh)->commitPreparedBackup(prepared, true, nullptr, nullptr, nullptr) == Status::Ok);
  CHECK(sameEntries(entriesOf(*fresh->v), readable));
}

// (f) The way out: a replace-restore clears the damage in the commit it always
// had. Cut anywhere, it is the old vault, damaged file and all, or the new one.
TEST(replace_clears_the_damage_all_or_nothing) {
  auto r = Rig::ready();
  fill(*r->v, 30);
  std::string backup;
  CHECK((*r)->exportBackup(kBackupPass, backup) == Status::Ok);
  const auto saved = entriesOf(*r->v);
  fill(*r->v, 5, "later ");
  // Damaged: an account of the backup, one that is not in it, and a whole bucket.
  const auto all = entriesOf(*r->v);
  std::set<std::string> damaged;
  for (const auto& [id, e] : all) {
    const bool later = e.title == "later 0";
    if (!later && id != saved.begin()->first) continue;
    damaged.insert(fileOf(id));
    damageRecord(r->storage, id);
  }
  if (bucketLayout()) {
    const std::string path = fileOf(saved.rbegin()->first);
    damaged.insert(path);
    r->storage.files[path].pop_back();
  }
  CHECK(relock(*r) == Status::Ok && (*r)->damage().files == damaged.size());
  const auto old = entriesOf(*r->v);
  const Files files = r->storage.files;

  bool done = false;
  int cuts = 0;
  for (; !done && cuts < 1000; ++cuts) {
    Rig t;
    t.storage.files = files;
    CHECK(t->init() == Status::Ok && t->unlock(kPass, nullptr) == Status::Ok);
    t.storage.crashAfter = cuts;
    done = t->importBackup(kBackupPass, backup, true, nullptr, nullptr) == Status::Ok;
    t.reboot();
    CHECK(t->init() == Status::Ok && t->unlock(kPass, nullptr) == Status::Ok);
    const bool isNew = t->damage().files == 0;
    CHECK(sameEntries(entriesOf(*t.v), isNew ? saved : old));
    CHECK(isNew || !done);
    if (!isNew)
      for (const auto& path : damaged) CHECK(t.storage.files.at(path) == files.at(path));
  }
  CHECK(done);
  std::printf("replace beside damage: %d cut points\n", cuts - 1);

  // And at once, without a new unlock: everything can be changed and backed up again.
  CHECK((*r)->importBackup(kBackupPass, backup, true, nullptr, nullptr) == Status::Ok);
  CHECK((*r)->damage().files == 0 && !r->counter.damaged && (*r)->checkExport(true, false) == Status::Ok);
  for (const auto& [id, e] : saved) CHECK((*r)->remove(id) == Status::Ok);
}

// (f) A merge brings the account back beside its damaged file, and a newer copy of
// a neighbour that cannot be rewritten; merging again adds nothing.
TEST(merge_works_and_leaves_the_damage_alone) {
  auto r = Rig::ready();
  fill(*r->v, 150);
  const auto [bad, beside] = neighbours(*r->v);
  const auto all = entriesOf(*r->v);
  std::vector<Entry> theirs;
  for (auto [id, e] : all) {
    if (id == beside) e.password = "newer", e.updated += 100;
    theirs.push_back(e);
  }
  const std::string backup = backupOf(r->crypto, theirs);
  damageRecord(r->storage, bad);
  const auto kept = r->storage.files.at(fileOf(bad));
  CHECK(relock(*r) == Status::Ok);

  size_t added = 0, updated = 0;
  CHECK((*r)->importBackup(kBackupPass, backup, false, &added, &updated) == Status::Ok);
  CHECK(added == (bucketLayout() ? 2u : 1u) && updated == (bucketLayout() ? 0u : 1u));
  CHECK(relock(*r) == Status::Ok && (*r)->damage().files == 1);
  CHECK(r->storage.files.at(fileOf(bad)) == kept);
  const auto now = entriesOf(*r->v);
  auto holds = [&now](const std::string& title, const std::string& password) {
    return std::count_if(now.begin(), now.end(),
                         [&](const auto& p) { return p.second.title == title && p.second.password == password; });
  };
  for (const Entry& e : theirs) CHECK(holds(e.title, e.password) == 1);
  CHECK(now.count(bad) == 0);
  if (bucketLayout()) CHECK(same(now.at(beside), all.at(beside)));

  CHECK((*r)->importBackup(kBackupPass, backup, false, &added, &updated) == Status::Ok && added == 0 && updated == 0);
  CHECK(r->storage.files.at(fileOf(bad)) == kept);

  // All of it is back, so now a backup of what opens and a replace make the vault whole.
  std::string whole;
  CHECK((*r)->exportBackup(kBackupPass, whole, false, 0, true) == Status::Ok);
  CHECK((*r)->importBackup(kBackupPass, whole, true, nullptr, nullptr) == Status::Ok && (*r)->damage().files == 0);
  CHECK(sameEntries(entriesOf(*r->v), now));
}

// (g) What the owner is told: how many files, and how many accounts when they can be counted.
TEST(damage_is_reported_only_while_unlocked) {
  auto r = Rig::ready();
  fill(*r->v, 150);
  const auto [bad, beside] = neighbours(*r->v);
  CHECK((*r)->damage().files == 0);
  damageRecord(r->storage, bad);
  damageRecord(r->storage, beside);
  CHECK((*r)->damage().files == 0);  // found by the next unlock
  (*r)->lock();
  CHECK((*r)->unlock("not the passphrase", nullptr) == Status::WrongPassphrase && (*r)->damage().files == 0);
  CHECK((*r)->unlock(kPass, nullptr) == Status::Ok);
  Damage d = (*r)->damage();
  CHECK(d.files == (bucketLayout() ? 1u : 2u) && d.accounts == 2 && d.counted);
  CHECK(r->counter.damaged == !bucketLayout());
  if (bucketLayout()) {
    r->storage.files[fileOf(bad)].push_back(0);
    CHECK(relock(*r) == Status::Ok);
    d = (*r)->damage();
    CHECK(d.files == 1 && d.accounts == 0 && !d.counted);
  }
  (*r)->lock();
  CHECK((*r)->damage().files == 0);
  CHECK((*r)->factoryReset() == Status::Ok && (*r)->setup(kPass) == Status::Ok && (*r)->damage().files == 0);
  CHECK(!r->counter.damaged);
}

// A backup over the restore cap is refused before its first byte, and every
// backup that is made fits a restore request whatever its passphrase.
TEST(a_backup_too_big_to_restore_is_not_made) {
  auto r = Rig::ready();
  const size_t max = (*r)->maxEntries();
  std::vector<Entry> entries;
  for (size_t i = 0; i < max; ++i) {
    Entry e = sample("account " + std::to_string(i));
    e.id = uint32_t(i + 1) * 2654435761u;
    e.notes = std::string(bucketLayout() ? 1000 : kMaxNotes, bucketLayout() ? 'n' : '\x01');  // \x01 is 6 bytes as JSON
    if (!bucketLayout() && i >= 480) e.notes.clear();
    entries.push_back(e);
  }
  CHECK((*r)->importBackup(kBackupPass, backupOf(r->crypto, entries), true, nullptr, nullptr) == Status::Ok);
  CHECK((*r)->checkExport(false, false) == Status::Ok);
  // Up to the cap in small steps: the last one that is made must restore.
  size_t sent = 0;
  std::string last;
  Status s = Status::Ok;
  for (size_t i = entries.size(); i > entries.size() - 100 && s == Status::Ok; --i) {  // it is less than 100 away
    Entry e = entries[i - 1];
    e.notes = std::string(kMaxNotes, '\x01');
    CHECK((*r)->put(e) == Status::Ok);
    s = (*r)->checkExport(false, false);
    if (s != Status::Ok) {  // the cap is somewhere in this account's notes
      size_t fits = 0;
      for (size_t step = kMaxNotes; step > 0; step /= 2) {
        e.notes = std::string(fits + step, '\x01');
        if (e.notes.size() > kMaxNotes) continue;
        CHECK((*r)->put(e) == Status::Ok);
        if ((*r)->checkExport(false, false) == Status::Ok) fits += step;
      }
      e.notes = std::string(fits, '\x01');
      CHECK((*r)->put(e) == Status::Ok && (*r)->exportBackup(kBackupPass, last) == Status::Ok);
      e.notes += '\x01';
      CHECK((*r)->put(e) == Status::Ok);
    }
  }
  CHECK(s == Status::Full);
  CHECK((*r)->exportBackupStream(kBackupPass, [&](const char*, size_t n) { return sent += n, true; }) == Status::Full);
  CHECK(sent == 0);

  constexpr size_t kRestoreBody = 8u * 1024 * 1024;  // keyra_api http::kMaxRestoreBody
  const size_t request = last.size() + 8 * 1024 + 64;  // the longest passphrase field and the other members
  std::printf("biggest backup: %zu bytes, %zu under the restore cap\n", last.size(), kRestoreBody - last.size());
  CHECK(last.size() > kRestoreBody - 20 * 1024 && request <= kRestoreBody);
  auto fresh = Rig::ready();
  BackupImport prepared;
  size_t pos = 0;
  CHECK((*fresh)->prepareBackupStream(kBackupPass, [&](char* out, size_t cap, size_t& got) {
          got = std::min(cap, last.size() - pos);
          std::copy_n(last.data() + pos, got, out);
          pos += got;
          return true;
        }, prepared) == Status::Ok);
}

// A CSV file with accounts alike in title, username and url: each is an account,
// whatever their order, and the same file again adds nothing.
TEST(import_rows_that_look_alike_are_not_lost) {
  auto row = [](const std::string& password, const std::string& notes = "", const std::string& totp = "") {
    Entry e = sample("Router");
    e.password = password, e.notes = notes, e.totp = totp;
    e.created = e.updated = 0;
    return e;
  };
  auto import = [](Rig& r, const std::vector<Entry>& rows) {  // as keyra_api importEntries()
    std::vector<bool> known;
    CHECK(r->findKnown(rows, known) == Status::Ok && known.size() == rows.size());
    size_t added = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
      if (known[i]) continue;
      Entry e = rows[i];
      e.created = e.updated = 1800000000;
      CHECK(r->put(e) == Status::Ok);
      ++added;
    }
    return added;
  };
  const std::vector<Entry> file{row("admin"), row("guest"), row("guest", "the second"), row("", "", "JBSWY3DPEHPK3PXP"),
                                row("admin")};  // the last is the first again
  auto r = Rig::ready();
  std::vector<bool> known;
  (*r)->lock();
  CHECK((*r)->findKnown(file, known) == Status::Locked);
  CHECK((*r)->unlock(kPass, nullptr) == Status::Ok);
  CHECK(import(*r, file) == 4);
  CHECK(import(*r, file) == 0);
  CHECK(import(*r, {file.rbegin(), file.rend()}) == 0);

  // Changed in Keyra since: still the same accounts.
  for (auto [id, e] : entriesOf(*r->v)) {
    if (e.password != "guest") continue;
    e.password = "changed " + std::to_string(id), e.updated += 50;
    CHECK((*r)->put(e) == Status::Ok);
  }
  CHECK(import(*r, file) == 0);

  // A row takes the account it is, not a look-alike's: what an earlier import lost comes in.
  for (const auto& order : {std::vector<Entry>{file[0], file[1]}, std::vector<Entry>{file[1], file[0]}}) {
    auto half = Rig::ready();
    CHECK(import(*half, {file[1]}) == 1);
    CHECK(import(*half, order) == 1);
    std::set<std::string> passwords;
    for (const auto& [id, e] : entriesOf(*half->v)) passwords.insert(e.password);
    CHECK(passwords == (std::set<std::string>{"admin", "guest"}));
  }
  // A repeated row does not take the place of one that only its name still ties to its account.
  auto far = Rig::ready();
  CHECK(import(*far, {file[0], file[1]}) == 2);
  for (auto [id, e] : entriesOf(*far->v)) {
    if (e.password != "guest") continue;
    for (size_t i = 0; i <= kMaxHistory; ++i) {
      e.password = "changed " + std::to_string(i);
      CHECK((*far)->put(e) == Status::Ok);
    }
  }
  CHECK(import(*far, {file[0], file[4], file[1]}) == 0);
  // One row for an account that has another password here is that account, as before.
  auto one = Rig::ready();
  CHECK(import(*one, {row("new")}) == 1 && import(*one, {row("old")}) == 0);
}

TEST_MAIN()
