#include <chrono>
#include <thread>
#include <algorithm>
#include <array>
#include <string>

#include "check.hpp"
#include "core/backup_format.hpp"
#include "core/secure_buf.hpp"
#include "rig.hpp"

using namespace keyra::vault;
using namespace keyra::vault::test;

namespace {
constexpr char kBackupPass[] = "backup pass phrase";

std::string oldFile(Rig& rig, size_t count, size_t notes = 0, int version = 3) {
  backup::Envelope env;
  env.iterations = kTestIterations;
  for (size_t i = 0; i < sizeof env.salt; ++i) env.salt[i] = uint8_t(i + 1);
  for (size_t i = 0; i < sizeof env.iv; ++i) env.iv[i] = uint8_t(i + 31);
  SecureString plain;
  plain += version == 3 ? "{\"entries\":[" : "[";
  for (size_t i = 0; i < count; ++i) {
    Entry e = sample("account " + std::to_string(i));
    e.notes.assign(notes, 'n');
    if (i) plain += ',';
    backup::writeEntry(plain, e);  // the pre-streaming writer
    wipe(e);
  }
  plain += version == 3 ? "]}" : "]";
  uint8_t key[32] = {};
  CHECK(rig.crypto.pbkdf2Sha256(kBackupPass, env.salt, sizeof env.salt, env.iterations,
                                key, sizeof key));
  env.data.resize(plain.size() + 16);
  CHECK(rig.crypto.gcmSeal(key, env.iv, nullptr, 0,
                           reinterpret_cast<const uint8_t*>(plain.data()), plain.size(), env.data.data()));
  mem::zeroize(key, sizeof key);
  wipe(plain);
  std::string file = backup::writeEnvelope(env);  // the pre-streaming envelope writer
  if (version != 3) file.replace(file.find("\"v\":3"), 5, "\"v\":" + std::to_string(version));
  return file;
}

Status prepare(Rig& rig, const std::string& file, const std::string& pass, BackupImport& out,
               size_t chunkSize = 37) {
  size_t pos = 0;
  return rig->prepareBackupStream(pass, [&](char* dst, size_t cap, size_t& got) {
    got = std::min({chunkSize, cap, file.size() - pos});
    if (got) std::copy_n(file.data() + pos, got, dst);
    pos += got;
    return true;
  }, out);
}
}  // namespace

TEST(old_file_restores_with_streaming_reader_and_new_file_with_old_reader) {
  auto dst = Rig::ready();
  BackupImport prepared;
  const std::string old = oldFile(*dst, 3);
  CHECK(prepare(*dst, old, kBackupPass, prepared, 1) == Status::Ok);
  size_t added = 0, updated = 0;
  CHECK((*dst)->commitPreparedBackup(prepared, false, &added, &updated, nullptr) == Status::Ok);
  CHECK(added == 3 && updated == 0);
  std::string current;
  CHECK((*dst)->exportBackupStream(kBackupPass, [&current](const char* p, size_t n) {
    current.append(p, n);
    return true;
  }) == Status::Ok);
  auto second = Rig::ready();
  CHECK((*second)->importBackup(kBackupPass, current, true, &added, &updated) == Status::Ok);
  CHECK(added == 3);
}

TEST(streaming_writer_matches_old_v3_bytes_for_same_salt_and_iv) {
  auto src = Rig::ready();
  Entry a = sample("one"), b = sample("اثنان");
  CHECK((*src)->put(a) == Status::Ok && (*src)->put(b) == Status::Ok);
  std::string streamed;
  CHECK((*src)->exportBackupStream(kBackupPass, [&streamed](const char* p, size_t n) {
    streamed.append(p, n); return true;
  }) == Status::Ok);
  backup::Envelope env;
  CHECK(backup::readEnvelope(streamed, env));
  SecureString plain;
  plain += "{\"entries\":[";
  size_t count = 0;
  CHECK((*src)->forEach([&](const Entry& e) {
    if (count++) plain += ',';
    backup::writeEntry(plain, e);
    return true;
  }) == Status::Ok);
  plain += "]}";
  uint8_t key[32] = {};
  CHECK(src->crypto.pbkdf2Sha256(kBackupPass, env.salt, sizeof env.salt, env.iterations,
                                  key, sizeof key));
  env.data.resize(plain.size() + 16);
  CHECK(src->crypto.gcmSeal(key, env.iv, nullptr, 0,
                            reinterpret_cast<const uint8_t*>(plain.data()), plain.size(), env.data.data()));
  CHECK(streamed == backup::writeEnvelope(env));
  mem::zeroize(key, sizeof key);
  wipe(plain);
}

TEST(old_v1_v2_files_restore_with_streaming_reader) {
  for (int version : {1, 2}) {
    auto dst = Rig::ready();
    BackupImport prepared;
    CHECK(prepare(*dst, oldFile(*dst, 2, 0, version), kBackupPass, prepared, 13) == Status::Ok);
    size_t added = 0, updated = 0;
    CHECK((*dst)->commitPreparedBackup(prepared, false, &added, &updated, nullptr) == Status::Ok);
    CHECK(added == 2);
  }
}

TEST(streaming_passkeys_round_trip) {
  auto src = Rig::ready();
  uint32_t id = 0;
  CHECK((*src)->passkeyPut(id, std::vector<uint8_t>{1, 2, 3}) == Status::Ok);
  std::string file;
  CHECK((*src)->exportBackupStream(kBackupPass, [&file](const char* p, size_t n) {
    file.append(p, n); return true;
  }, true, 42) == Status::Ok);
  auto dst = Rig::ready();
  BackupImport prepared;
  CHECK(prepare(*dst, file, kBackupPass, prepared) == Status::Ok);
  size_t added = 0, updated = 0;
  PasskeyRestore pk;
  CHECK((*dst)->commitPreparedBackup(prepared, false, &added, &updated, &pk) == Status::Ok);
  CHECK(pk.present && pk.counter == 42 && pk.added == 1);
}

TEST(wrong_passphrase_precedes_plaintext_parse_errors) {
  auto dst = Rig::ready();
  for (size_t n : {size_t(0), size_t(1), size_t(17)}) {
    const std::string file = oldFile(*dst, n);
    BackupImport prepared;
    CHECK(prepare(*dst, file, "another wrong passphrase", prepared, 11) == Status::WrongPassphrase);
    std::vector<Entry> untouched;
    CHECK((*dst)->list(untouched) == Status::Ok && untouched.empty());
  }
}

TEST(modified_tag_never_changes_vault) {
  auto dst = Rig::ready();
  Entry existing = sample("keep");
  CHECK((*dst)->put(existing) == Status::Ok);
  backup::Envelope env;
  CHECK(backup::readEnvelope(oldFile(*dst, 2), env));
  env.data.back() ^= 0x40;
  BackupImport prepared;
  CHECK(prepare(*dst, backup::writeEnvelope(env), kBackupPass, prepared) == Status::WrongPassphrase);
  std::vector<Entry> after;
  CHECK((*dst)->list(after) == Status::Ok && after.size() == 1 && same(after[0], existing));
}

TEST(five_thousand_entries_authenticate_before_full) {
  auto dst = Rig::ready();
  Entry existing = sample("keep");
  CHECK((*dst)->put(existing) == Status::Ok);
  // One more than the limit (1000 in the partition, 5000 in bucket files).
  const std::string file = oldFile(*dst, std::max<size_t>(5000, (*dst)->maxEntries() + 1), 600);
  CHECK(file.size() > 4 * 1024 * 1024);
  BackupImport prepared;
  CHECK(prepare(*dst, file, "another wrong passphrase", prepared, 4096) == Status::WrongPassphrase);
  CHECK(prepare(*dst, file, kBackupPass, prepared, 4096) == Status::Full);
  std::vector<Entry> after;
  CHECK((*dst)->list(after) == Status::Ok && after.size() == 1 && same(after[0], existing));
}

// Boards without PSRAM have no 200 KB block to give for a file of two accounts.
TEST(a_small_restore_needs_no_big_block) {
  auto dst = Rig::ready();
  const std::string file = oldFile(*dst, 2);
  BackupImport prepared;
  largestAlloc = 0;
  CHECK(prepare(*dst, file, kBackupPass, prepared) == Status::Ok);
  CHECK(largestAlloc > 0 && largestAlloc < 32 * 1024);
}

TEST(lock_does_not_wait_for_a_slow_restore) {
  auto dst = Rig::ready();
  const std::string file = oldFile(*dst, 3);
  size_t pos = 0;
  BackupImport prepared;
  // A lock while the file is still arriving: on the same thread it would hang if the mutex were held.
  const Status s = (*dst)->prepareBackupStream(kBackupPass, [&](char* out, size_t cap, size_t& got) {
    if (pos == 0) (*dst)->lock();
    got = std::min({size_t{64}, cap, file.size() - pos});
    if (got) std::copy_n(file.data() + pos, got, out);
    pos += got;
    return true;
  }, prepared);
  CHECK(s == Status::Ok && !(*dst)->unlocked());
  size_t added = 0, updated = 0;
  CHECK((*dst)->checkPreparedBackup(prepared, false) == Status::Locked);
  CHECK((*dst)->commitPreparedBackup(prepared, false, &added, &updated, nullptr) == Status::Locked);
}

TEST(lock_stops_a_backup_being_sent) {
  auto src = Rig::ready();
  for (int i = 0; i < 40; ++i) {
    Entry e = sample("n" + std::to_string(i));
    e.notes = std::string(2000, 'x');
    CHECK((*src)->put(e) == Status::Ok);
  }
  std::thread locker;
  size_t chunks = 0;
  const Status s = (*src)->exportBackupStream(kBackupPass, [&](const char*, size_t) {
    if (++chunks == 2) {
      locker = std::thread([&] { (*src)->lock(); });
      std::this_thread::sleep_for(std::chrono::milliseconds(200));  // it is waiting by now
    }
    return true;
  });
  locker.join();
  CHECK(s != Status::Ok && chunks < 10);
  CHECK(!(*src)->unlocked());
}

TEST(truncated_file_never_changes_vault) {
  auto dst = Rig::ready();
  Entry existing = sample("keep");
  CHECK((*dst)->put(existing) == Status::Ok);
  std::string file = oldFile(*dst, 2);
  file.resize(file.size() - 10);
  BackupImport prepared;
  CHECK(prepare(*dst, file, kBackupPass, prepared) != Status::Ok);
  std::vector<Entry> after;
  CHECK((*dst)->list(after) == Status::Ok && after.size() == 1 && same(after[0], existing));
}

// A backup of dummy accounts that the chip itself wrote with the 0.4.7 exporter (YD-ESP32-S3, 2 January 2027).
constexpr char kChipPass[] = "backup fdcc1d62ccb7ef97";
constexpr char kChipFile[] =
    "{\"format\":\"keyra-backup\",\"v\":3,\"kdf\":{\"alg\":\"pbkdf2-sha256\",\"iter\":60000,\"salt\":\"LkiyXqYYXNXrcU0XlSPRag==\"},\"iv\":\"JqoNl+yvHdNQ1BuE\",\"data\":\""
    "FwmevwPIPIycY5BDDymsoUpuVQi/ZLgEkxIwQmQvWxMZ4MpPYyaaquRB4kaNLMtN123+J9bzJMOs7UuDS9D6b1lvAl9KwLX6ZDL5"
    "mKnhSydALHmCoH+ft4eMnAGZY288/GDZ8jpAiiQD5H+3DwOLG0B0LpylOgUrus/qnYPiVy+Lq2U7WjdmQpl/GJEvUZ/8ExvEVayz"
    "tonu24SgRSyvs6M9DtKpDEAQi/P94LHDyfw+DNBpp0wxf6Hdd1NPjtARHx9fkD4bclcq/1YrfQ2sT/uKkOwwvv3UiMg7lOfOqv44"
    "T6kYz5Wu8zO59SzIr2pldPf7mnbFcWWjD84r+B8nEg/FP5tm0XnIUlNYiexkxzYyWU2qVXY3pvAyZHe8DqIkWlhDb0Xjb6qsC3J9"
    "Ug2wtipkJ/vVQ50AUrxdGlB4PB9FrTEz7D0Om8T7uzXN7NOt+3S6MiMbgNNkgAWoUqQHXUwZIQi1Wldy9xrGCidu6pv+fE4hJkli"
    "q1I1zjvEY5NCndJeEyLmqoZLi1Zs6W3iTR+BbJbYJZpVLJTydyrIkrRgF3VlA+lBzEYJGyT9uh8XXflVWpiJyW+LdqFd25qqpO5I"
    "GNatempcdMrLl0VTX6pMhfYNjndJW7nyb8mZXSSplcX3MTMAXMeO2WZH0B3e9WljfY9Tev2VH5d7HEudUjoH+3B34FPd8wizg+Pe"
    "ZC47BvO2wBagQPJUYDKeNiGrCLV+BED/b9O5ntEi33UnBJR+4Q0HFVwtvFHdEMahtDI7ddQ1Jgb658Mp80Sxkmwxyg3ZIieNmxwn"
    "rUDdi+BSPvD/1bdNdL297HYQlELFd+zm3sRzrVRHxyg/vuNiDADL4+lQ1kzpdrwDzmzn5aD36XnX8SpmFYHSCCvQuYSE8TAoiTLc"
    "\"}";

std::string exported(Rig& rig, bool passkeys = false) {
  std::string file;
  CHECK(rig->exportBackupStream(kBackupPass, [&file](const char* p, size_t n) {
    file.append(p, n);
    return true;
  }, passkeys, 42) == Status::Ok);
  return file;
}

TEST(a_backup_the_chip_wrote_with_0_4_7_restores) {
  for (size_t chunk : {size_t(1), size_t(37), size_t(4096)}) {
    auto dst = Rig::ready();
    BackupImport prepared;
    CHECK(prepare(*dst, kChipFile, "backup of something else", prepared, chunk) == Status::WrongPassphrase);
    CHECK(prepare(*dst, kChipFile, kChipPass, prepared, chunk) == Status::Ok);
    size_t added = 0, updated = 0;
    CHECK((*dst)->commitPreparedBackup(prepared, false, &added, &updated, nullptr) == Status::Ok);
    std::vector<Entry> all;
    CHECK(added == 3 && (*dst)->list(all) == Status::Ok && all.size() == 3);
    CHECK(std::count_if(all.begin(), all.end(), [](const Entry& e) { return e.title == "بريد" && e.username == "سارة"; }) == 1);
  }
}

// What 0.3.3 to 0.4.7 wrote: no piece is a whole number of blocks, some are longer than one 4 KiB update.
TEST(old_pieces_restore_whatever_their_lengths) {
  for (size_t count : {size_t(0), size_t(1), size_t(41)})
    for (bool passkeys : {false, true}) {
      auto src = Rig::ready();
      uint32_t id = 0;
      if (passkeys) CHECK((*src)->passkeyPut(id, std::vector<uint8_t>(300, 7)) == Status::Ok);
      for (size_t i = 0; i < count; ++i) {
        Entry e = sample("]},{\"id\":" + std::to_string(i));  // a name that looks like the file around it
        e.notes.assign(i * 50, '"');  // two bytes each in the file
        CHECK((*src)->put(e) == Status::Ok);
      }
      src->crypto.rawPieces = true;
      const std::string file = exported(*src, passkeys);
      size_t added = 0, updated = 0;
      auto dst = Rig::ready();
      CHECK((*dst)->importBackup(kBackupPass, file, true, &added, &updated) == Status::WrongPassphrase);  // not GCM
      BackupImport prepared;
      CHECK(prepare(*dst, file, kBackupPass, prepared) == Status::Ok);
      PasskeyRestore pk;
      CHECK((*dst)->commitPreparedBackup(prepared, false, &added, &updated, &pk) == Status::Ok);
      CHECK(added == count && pk.added == (passkeys ? 1 : 0));
    }
}

TEST(a_changed_old_file_never_changes_the_vault) {
  auto src = Rig::ready();
  Entry e = sample("one");
  CHECK((*src)->put(e) == Status::Ok);
  src->crypto.rawPieces = true;
  backup::Envelope env;
  CHECK(backup::readEnvelope(exported(*src), env));
  for (size_t at = 0; at < env.data.size(); ++at) {
    env.data[at] ^= 0x01;
    auto dst = Rig::ready();
    BackupImport prepared;
    CHECK(prepare(*dst, backup::writeEnvelope(env), kBackupPass, prepared) == Status::WrongPassphrase);
    env.data[at] ^= 0x01;
  }
}

TEST(a_new_backup_is_standard_gcm_on_the_chip) {
  auto src = Rig::ready();
  for (int i = 0; i < 20; ++i) {
    Entry e = sample("n" + std::to_string(i));
    e.notes.assign(size_t(i) * 103, '"');
    CHECK((*src)->put(e) == Status::Ok);
  }
  auto dst = Rig::ready();
  size_t added = 0, updated = 0;
  CHECK((*dst)->importBackup(kBackupPass, exported(*src), true, &added, &updated) == Status::Ok && added == 20);
}

TEST_MAIN()
