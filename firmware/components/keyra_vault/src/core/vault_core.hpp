// The vault state machine, independent of ESP-IDF. The public free functions in
// keyra/vault.hpp forward to one instance built from the device adapters.
//
// On-flash layout (paths relative to the vault filesystem root):
//
//   meta.bin   "KYR1" | u8 version=2 | u8 count | count × wrap        (SPEC §12.1)
//              wrap = u8 kind | u8 len | body[len]; each kind at most once.
//              Every wrap seals the same 32-byte DEK with AES-256-GCM:
//     kind 1 passphrase (required, len 80): u32 kdfIterations (LE) | salt[16]
//              | iv[12] | wrappedDEK[32] | tag[16]
//              KEK = PBKDF2-HMAC-SHA256(passphrase, salt, kdfIterations, 32),
//              AAD "keyra/meta/v1"
//     kind 2 recovery (optional, len 84): i64 created (unix s, LE) | salt[16]
//              | iv[12] | wrappedDEK[32] | tag[16]
//              KEK = HKDF-SHA256(ikm = 20-byte recovery key, salt,
//              info "keyra/recovery/v1"), AAD "keyra/wrap/recovery/v1"
//     kind 3 reserved for a device-bound wrap (eFuse HMAC key); not written yet.
//              Any other kind, a duplicate or a missing passphrase wrap is Corrupt:
//              firmware never drops a wrap it does not understand.
//              Version 1 (85 bytes: "KYR1" | 1 | the kind-1 body) is read as a
//              list of one passphrase wrap and rewritten as version 2 by the next
//              successful unlock.
//   e/<id>.bin u8 version=1 | iv[12] | ciphertext | tag[16]
//              <id> = 8 lowercase hex digits; AAD = "keyra/e/v1/" + <id>;
//              plaintext = entry_codec.hpp encoding
//   e/<id>.new a replace-restore's staged entry (same format as e/<id>.bin); never
//              read as an entry. Without restore.commit it is discarded at init/unlock,
//              as are f/<id>.new and fido.new.
//   restore.commit  a replace-restore has staged all of its entries (and passkeys):
//              v1  u8 1 | n × u32 id (LE)
//              v2  u8 2 | u32 n | n × u32 entry id | u32 m | m × u32 passkey id | u8 keys
//              (LE; written when the backup has a passkeys section). Finishing it
//              (init/unlock, idempotent): remove every e/<id>.bin whose id is not
//              listed, rename each e/<id>.new to e/<id>.bin; v2 does the same in f/,
//              then renames fido.new to fido.bin (keys > 0) or removes fido.bin
//              (keys = 0); then the marker goes. Either all old or all new.
//   f/<id>.bin passkey record, same format as e/<id>.bin with AAD "keyra/f/v1/" + <id>
//   f/<id>.new a replace-restore's staged passkey record (see e/<id>.new)
//   fido.bin   FIDO credential wrapping keys (vault_passkeys.cpp):
//              v1  u8 1 | salt[16]: one key, HMAC-SHA256(DEK, "keyra/fido/v1/wrap" || salt)
//              v2  u8 2 | iv[12] | AES-256-GCM(DEK, AAD "keyra/fido/v2/keys",
//                  u8 n | n × key[32]) | tag[16], 1 ≤ n ≤ 4, key[0] wraps new credentials.
//              v1 is kept until a restore adds a key, which writes v2.
//   fido.new   a replace-restore's staged fido.bin (v2)
//   fidopin.bin  the FIDO ClientPIN record, same format as e/<id>.bin with AAD
//              "keyra/fidopin/v1"; the plaintext is keyra_fido's (core/pin.hpp).
//              Removed with the passkeys (authenticatorReset, setup); restores keep it.
//   activity.bin  activity log (SPEC §15), same format as e/<id>.bin with AAD
//              "keyra/activity/v1"; the plaintext is keyra_api's encoding (vault_activity.cpp)
//   activity.bad  an activity.bin that could not be read, renamed as it was so that
//              a new log could start (never written over; removed by setup)
//   tokens.bin access tokens (SPEC §17), same format with AAD "keyra/tokens/v1";
//              the plaintext is keyra_api's encoding (tokens.cpp)
//   tags.bin   NFC tap tags (SPEC §18), same format with AAD "keyra/tags/v1";
//              the plaintext is keyra_api's encoding (tags.cpp)
//   fidoctr.bin  the FIDO signature counter's reservation (SPEC §11, keyra/vault.hpp),
//              same format with AAD "keyra/fidoctr/v1"; plaintext u32 (LE). Absent = 0.
//              Raised by keyra_fido before its NVS counter may pass it and by a
//              restore with passkeys before any of them is written; never lowered.
//              Kept by restores, passphrase changes and authenticatorReset; removed by setup.
//   *.tmp      in-flight atomic writes (write tmp → close → rename); any found at
//              init are leftovers of an interrupted write and are deleted.
//
// Layout 2 (buckets, the 16 MB tail; docs/SPEC.md §6.1): the same files, except
// that entries live in b/<kk>.bin (bucket.hpp) instead of e/<id>.bin, and:
//   vault.home "KYRH" | u8 version=1 | u8 n | firmware version[n] (ASCII): this
//              filesystem is the vault, laid out in buckets; the version is the
//              firmware that moved it there (the updater's floor). Written last
//              by a move (the commit) and kept by setup and factory reset.
//   old.erased the "vault" partition was erased and tombstoned after the move.
// After a move the "vault" partition holds only a tombstone meta.bin
// ("KYR1" | u8 0x7f | "moved"), which every firmware reads as Corrupt. A
// partition that takes no more writes keeps its stale copy; the NVS mark "moved"
// (platform.hpp) then says that it is not the vault.
//
// Unlock throttling: the failure counter is persisted before the KDF runs, so
// pulling power mid-attempt still counts it. Delay after n consecutive failures
// is 0 for n ≤ 4, then 2^(n-4) s, capped at 900 s. The device has no RTC, so the
// window is measured on the monotonic clock; after a reboot the full delay for
// the stored count applies again from boot (a reboot can never shorten it).
// Attempts from a browser the owner trusted (`trusted`) have a count and a delay
// of their own on the same schedule: a stranger's guesses never delay them, and
// theirs are limited all the same. A right passphrase from either ends both
// counts; from a trusted one it leaves the strangers' running delay alone.
#pragma once

#include <array>
#include <atomic>
#include <functional>
#include <mutex>
#include <set>
#include <vector>

#include "backup_format.hpp"
#include "backup_stream.hpp"
#include "keyra/vault.hpp"
#include "platform.hpp"
#include "secure_buf.hpp"

namespace keyra::vault {

uint32_t unlockDelayMs(uint32_t failures);

inline constexpr char kActivityPath[] = "activity.bin";
inline constexpr char kActivityAsidePath[] = "activity.bad";
inline constexpr size_t kMaxActivity = kMaxActivityBytes;
inline constexpr char kTokensPath[] = "tokens.bin";
inline constexpr char kTagsPath[] = "tags.bin";
inline constexpr char kFidoCounterPath[] = "fidoctr.bin";
inline constexpr char kHomePath[] = "vault.home";
inline constexpr char kOldErasedPath[] = "old.erased";

class Vault {
 public:
  struct Options {
    uint32_t kdfIterations = 0;  // 0: calibrate at setup to ≈1.2 s; tests pass a small count
    std::string firmware = {};   // running firmware version, recorded in vault.home by a move
  };
  static constexpr uint32_t kMinIterations = 60000, kMaxIterations = 2000000;

  Vault(Platform platform, Options options);
  ~Vault();
  Vault(const Vault&) = delete;
  Vault& operator=(const Vault&) = delete;

  Status init();
  // Copies the vault to the tail, verifies it, commits (vault.home) and erases
  // the partition; see docs/SPEC.md §6.1. Only when migrationPending(). The
  // caller makes sure the running image can no longer be rolled back. `tick`
  // runs between file operations (the device yields to its idle tasks).
  Status migrate(const std::function<void()>& tick = nullptr);
  bool migrationPending() const { return ready_ && p_.tail != nullptr && !onTail_; }
  // The firmware version that moved the vault to the tail ("" when it is not there).
  std::string movedBy();
  size_t maxEntries() const { return buckets_ ? kMaxEntriesBuckets : kMaxEntriesFiles; }
  bool storageReady() const { return ready_; }
  bool initialized() const { return initialized_; }
  bool unlocked() const { return unlocked_; }
  // Bumped on every unlock: a session from an earlier unlock never comes back.
  uint32_t generation() const { return generation_; }
  Status setup(const std::string& passphrase);
  Status unlock(const std::string& passphrase, uint32_t* retryAfterMs, bool trusted = false);
  void lock();
  Status list(std::vector<Entry>& out);
  Status forEach(const std::function<bool(const Entry&)>& fn);
  Status get(uint32_t id, Entry& out);
  Status put(Entry& e);
  Status remove(uint32_t id);
  Status touch(uint32_t id, int64_t now, bool password, bool* burned);
  Damage damage();
  Status checkChange(uint32_t id, bool remove);
  Status findKnown(const std::vector<Entry>& rows, std::vector<bool>& known);
  Status changePassphrase(const std::string& cur, const std::string& next, uint32_t* retryAfterMs = nullptr,
                          bool trusted = false);
  Status createRecovery(int64_t now, RecoveryKey& out);
  Status removeRecovery();
  RecoveryInfo recoveryInfo();
  Status recover(const RecoveryKey& key, const std::string& next, uint32_t* retryAfterMs, bool trusted = false);
  Status checkRecovery(const RecoveryKey& key, uint32_t* retryAfterMs);
  Status exportBackup(const std::string& backupPass, std::string& outJson, bool passkeys = false,
                      uint32_t counter = 0, bool partial = false);
  Status exportBackupStream(const std::string& backupPass,
                            const std::function<bool(const char*, size_t)>& sink,
                            bool passkeys = false, uint32_t counter = 0, bool partial = false);
  Status checkExport(bool passkeys, bool partial);
  Status importBackup(const std::string& backupPass, const std::string& json, bool replace,
                      size_t* added, size_t* updated, PasskeyRestore* passkeys = nullptr);
  Status prepareBackupStream(const std::string& backupPass, const BackupSource& source, BackupImport& out);
  Status checkPreparedBackup(const BackupImport& backup, bool replace);
  Status commitPreparedBackup(BackupImport& backup, bool replace, size_t* added, size_t* updated,
                              PasskeyRestore* passkeys);
  Status checkBackup(const std::string& backupPass, const std::string& json, bool replace);
  Status factoryReset();

  // Passkey records (vault_passkeys.cpp); see keyra/vault.hpp.
  Status passkeyList(std::vector<PasskeyRecord>& out);
  Status passkeyPut(uint32_t& id, const std::vector<uint8_t>& data);
  Status passkeyRemove(uint32_t id);
  Status passkeyWrapKeys(uint8_t out[kMaxPasskeyWrapKeys][32], size_t& count);
  Status passkeyReset();
  bool fidoPinSet();
  Status fidoPinRead(std::vector<uint8_t>& out);
  Status fidoPinWrite(const std::vector<uint8_t>& data);

  // Activity log (vault_activity.cpp): one opaque record, encrypted like an entry.
  Status activityRead(std::vector<uint8_t>& out);
  Status activityWrite(const std::vector<uint8_t>& data);
  Status activitySetAside();  // see keyra/vault.hpp
  bool activityAside();
  // Access tokens (vault_activity.cpp): one opaque record, encrypted like an entry.
  Status tokensRead(std::vector<uint8_t>& out);
  Status tokensWrite(const std::vector<uint8_t>& data);
  // NFC tap tags (vault_activity.cpp): one opaque record, encrypted like an entry.
  Status tagsRead(std::vector<uint8_t>& out);
  Status tagsWrite(const std::vector<uint8_t>& data);
  // FIDO signature counter reservation (vault_activity.cpp).
  Status fidoCounterRead(uint32_t& out);
  Status fidoCounterRaise(uint32_t atLeast);
  // Wrong passphrases / recovery keys tried before the last successful unlock.
  uint32_t failedBeforeUnlock() const { return failedBefore_; }
  Status nvsErased();

  Crypto& crypto() { return p_.crypto; }

 private:
  struct PassWrap {
    uint32_t iterations = 0;
    uint8_t salt[16] = {};
    uint8_t iv[12] = {};
    uint8_t wrapped[48] = {};  // DEK ciphertext || tag
  };
  struct RecoveryWrap {
    int64_t created = 0;
    uint8_t salt[16] = {};
    uint8_t iv[12] = {};
    uint8_t wrapped[48] = {};
  };
  struct Meta {
    uint8_t version = 2;  // as read from flash; 1 is migrated on unlock
    PassWrap pass;
    bool hasRecovery = false;
    RecoveryWrap recovery;
  };
  struct Slot {
    uint32_t id;
    SecureBuf plain;  // entry_codec encoding
    uint32_t revision = 0;  // entries: Entry::revision (RAM only)
  };
  using Key = std::array<uint8_t, 32>;
  using KeyList = std::vector<Key, ZeroingAllocator<Key>>;  // reserved to kMaxPasskeyWrapKeys: no regrowth
  // What a restore will change in the passkeys, settled before anything is written.
  struct PasskeyPlan {
    KeyList keys;      // merge: the wrap key list to write when writeKeys
    bool writeKeys = false;
    std::vector<const std::vector<uint8_t>*> records;  // merge: backup records to add
  };

  struct Change {  // one entry write: plain == nullptr removes it
    uint32_t id;
    const SecureBuf* plain;
  };

  Status ready() const;  // init succeeded and storage is usable
  Status selectHome();   // init: which filesystem holds the vault, and its layout
  Status finishMoveOut();  // after a move: retire the partition (redo-able)
  Status retirePartition(bool& erased);  // so that it never passes for the vault again
  // One small record sealed with the DEK (activity log, tokens); an empty write removes it.
  Status sealedRead(const char* path, const char* aad, std::vector<uint8_t>& out);
  Status sealedWrite(const char* path, const char* aad, size_t max, const std::vector<uint8_t>& data);
  Status sealedReadLocked(const char* path, const char* aad, std::vector<uint8_t>& out);  // caller holds m_
  Status sealedWriteLocked(const char* path, const char* aad, size_t max, const std::vector<uint8_t>& data);
  Status fidoCounterReadLocked(uint32_t& out);
  Status fidoCounterRaiseLocked(uint32_t atLeast);
  Status requireUnlocked() const;
  Status storageFailure() const { return storageFailure(*fs_); }
  static Status storageFailure(const Storage& st);
  Status forEachLocked(const std::function<bool(const Entry&)>& fn);
  Status loadMeta();
  Status writeMeta(const Meta& m);
  Status writeAtomic(const std::string& path, const uint8_t* data, size_t n) {
    return writeAtomic(*fs_, path, data, n);
  }
  static Status writeAtomic(Storage& st, const std::string& path, const uint8_t* data, size_t n);
  Status removeAllEntryFiles();
  Status removeStaged();     // e/*.new left by a restore that never committed
  Status settleRestore();    // finish (marker present) or discard a replace-restore
  // Decrypt, parse and validate a backup into `out`; touches nothing.
  Status readBackup(const std::string& backupPass, const std::string& json, backup::Entries& out,
                    backup::Passkeys& passkeys);
  // match[i]: the slot that theirs[i] is; left at SIZE_MAX when it is not here, and alone when already set.
  Status matchLocked(const Entry* theirs, size_t n, std::vector<size_t>& match);
  // Gathers the passkeys section and refuses what must not become a backup.
  Status prepareExport(bool passkeys, uint32_t counter, bool partial, backup::Passkeys& pk);
  Status importPreparedLocked(backup::Entries& incoming, backup::Passkeys& pk, bool replace,
                              size_t* added, size_t* updated, PasskeyRestore* passkeys);
  uint32_t calibrateIterations();
  Status deriveKey(const std::string& pass, const uint8_t salt[16], uint32_t iters, Key& out);
  Status wrapDek(const std::string& pass, uint32_t iters, const Key& dek, PassWrap& out);
  Status recoveryKek(const RecoveryKey& key, const uint8_t salt[16], Key& out);
  // Rate limit + counter + unwrap. `open` derives a KEK and opens one wrap into
  // dek (Ok, WrongPassphrase or an error). Ok → dek holds the key.
  Status attempt(const std::function<Status(Key& dek)>& open, Key& dek, uint32_t* retryAfterMs, bool trusted);
  Status attempt(const std::string& pass, Key& dek, uint32_t* retryAfterMs, bool trusted);
  Status attempt(const RecoveryKey& key, Key& dek, uint32_t* retryAfterMs, bool trusted);
  bool storeNoFailures();  // both counters
  Status openWrap(const Key& kek, const uint8_t iv[12], const char* aad, const uint8_t wrapped[48], Key& dek);
  Status finishUnlock(Key& dek);  // dek → dek_, entries loaded, v1 meta migrated
  Status loadEntries();  // readEntries() and what its damage means
  Status readEntries();  // every account into slots_, every file that does not open into damaged_
  uint32_t fileOf(uint32_t id) const;  // what damaged_ calls the file of an account
  bool inDamagedFile(uint32_t id) const;
  size_t damagedPlaces() const;  // what the damaged accounts take of maxEntries()
  void forgetDamage();
  Status mayWrite(uint32_t id, bool remove) const;  // Corrupt when damage forbids it
  Status openEntry(uint32_t id, const std::vector<uint8_t>& sealed);  // → a new slot
  Status seal(uint32_t id, const SecureBuf& plain, std::vector<uint8_t>& out);
  Status persist(const std::string& path, uint32_t id, const SecureBuf& plain);
  // Writes and removes entries in either layout: one file each, or one rewrite
  // per bucket touched. Stops at the first failure (earlier changes stay).
  Status writeEntries(const std::vector<Change>& changes);
  Status stageEntries(const backup::Entries& incoming);  // a replace-restore's *.new
  // encode + persist + update RAM slot; `edited`: a new revision (false for touch)
  Status store(Entry& rec, bool edited);
  Slot* find(uint32_t id);
  bool newId(uint32_t& id);
  void wipeKeys();
  Status loadPasskeysLocked();  // lazily, on first passkey call after unlock
  Status removePasskeyFilesLocked();
  // fido.bin as a key list; empty when there is none and !create (else a v1 salt is made).
  Status readWrapKeysLocked(KeyList& out, bool create);
  Status writeWrapKeys(const char* path, const KeyList& keys);  // as fido.bin v2
  Status persistPasskey(const std::string& path, uint32_t id, const uint8_t* data, size_t n);
  // Restores (vault_passkeys.cpp). Plan: limits and dedup, writes nothing.
  Status planPasskeys(const backup::Passkeys& in, bool replace, PasskeyPlan& out);
  Status mergePasskeys(const PasskeyPlan& plan);
  // Replace: writes f/<id>.new and fido.new; ids gets the staged record ids.
  Status stagePasskeys(const backup::Passkeys& in, std::vector<uint32_t>& ids);
  Status removeStagedPasskeys();
  Status settlePasskeys(const std::vector<uint32_t>& keep, bool keys);  // part of settleRestore

  Platform p_;
  Options opt_;
  Storage* fs_;           // the filesystem that holds the vault: p_.storage or *p_.tail
  bool tailUp_ = false;   // the tail mounted at init
  bool onTail_ = false;   // the vault belongs in the tail (moved, or meant to be)
  std::string floor_;     // vault.home's firmware version
  std::mutex m_;  // backed by FreeRTOS on device; std::atomic flags keep state polls lock-free
  std::atomic<bool> ready_{false}, initialized_{false}, unlocked_{false};
  std::atomic<bool> buckets_{false};  // entry layout 2 (vault.home present)
  std::atomic<uint32_t> generation_{0};
  std::atomic<uint32_t> lockWaiting_{0};  // lock() calls waiting for m_
  Meta meta_;
  Key dek_{};
  std::vector<Slot, ZeroingAllocator<Slot>> slots_;
  std::vector<Slot, ZeroingAllocator<Slot>> passkeys_;  // an empty `plain`: a record that does not open
  bool passkeysLoaded_ = false;
  // Entry files read whole that do not open, by id (layout 1) or bucket (layout 2).
  // Nothing but a replace-restore or a reset writes, renames or removes them.
  std::set<uint32_t> damaged_;
  size_t damagedAccounts_ = 0;  // accounts in them known not to open
  size_t uncounted_ = 0;        // buckets among them that do not say what they hold
  uint32_t revisions_ = 0;  // last Entry::revision handed out; never reset, so never reused
  uint32_t failures_ = 0, trustedFailures_ = 0;
  std::atomic<uint32_t> failedBefore_{0};
  uint64_t lockedUntilMs_ = 0, trustedLockedUntilMs_ = 0;
};

}  // namespace keyra::vault
