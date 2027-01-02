// Host stand-ins for the platform seams: in-memory files with power-cut
// injection, a RAM counter, a manual clock and OpenSSL 3 crypto.
#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "core/platform.hpp"

namespace keyra::vault::test {

// The power of one flash chip: two filesystems on it (the partition and the
// 16 MB tail) lose it together.
struct PowerRail {
  int crashAfter = -1;
  bool dead = false;
};

class MemStorage : public Storage {
 public:
  std::map<std::string, std::vector<uint8_t>> files;
  bool mountOk = true;
  // Mutating operations (write/rename/remove/format) that succeed before a
  // simulated power cut; -1 = never. After the cut every call fails until reboot().
  int crashAfter = -1;
  bool dead = false;
  // When set, crashAfter/dead are the rail's, shared with other storages.
  PowerRail* rail = nullptr;
  // Like crashAfter, but only that one operation fails (a transient I/O error).
  int failAfter = -1;
  // Like failAfter, but models LittleFS LFS_ERR_NOSPC / VFS ENOSPC.
  int noSpaceAfter = -1;
  // The flash still reads but takes no write, rename, remove or format any more.
  bool readOnly = false;
  // Reading this path fails (an I/O error, not a missing file).
  std::string failRead;

  void reboot() {
    dead = false;
    crashAfter = -1;
    noSpaceAfter = -1;
    if (rail) *rail = PowerRail{};
  }
  bool off() const { return rail ? rail->dead : dead; }

  bool mount() override { return !off() && mountOk; }
  Read read(const std::string& path, std::vector<uint8_t>& out) override;
  bool write(const std::string& path, const uint8_t* data, size_t n) override;
  bool rename(const std::string& from, const std::string& to) override;
  bool remove(const std::string& path) override;
  bool list(const std::string& dir, std::vector<std::string>& names) override;
  bool format() override;
  Failure lastFailure() const override { return lastFailure_; }

 private:
  bool step();
  Failure lastFailure_ = Failure::Other;
};

class MemCounter : public Counter {
 public:
  uint32_t value = 0;
  bool moved = false;
  bool damaged = false;
  bool failStore = false;
  const PowerRail* rail = nullptr;  // NVS is on the same flash chip
  bool load(uint32_t& v) override {
    v = value;
    return true;
  }
  bool store(uint32_t v) override {
    if (failStore || (rail && rail->dead)) return false;
    value = v;
    return true;
  }
  bool loadMoved(bool& m) override {
    m = moved;
    return true;
  }
  bool storeMoved() override {
    if (failStore || (rail && rail->dead)) return false;
    return moved = true;
  }
  bool loadDamaged(bool& d) override {
    d = damaged;
    return true;
  }
  bool storeDamaged(bool d) override {
    if (failStore || (rail && rail->dead)) return false;
    damaged = d;
    return true;
  }
};

class FakeClock : public Clock {
 public:
  uint64_t now = 1000;
  uint64_t monotonicMs() override { return now; }
};

class OpenSslCrypto : public Crypto {
 public:
  int pbkdf2Calls = 0;
  bool rawPieces = false;  // gcmStream without WholeBlocks, as 0.3.3 to 0.4.7 wrote backups
  std::function<void()> onPbkdf2;  // observe state at the moment the KDF starts

  bool random(uint8_t* out, size_t n) override;
  bool pbkdf2Sha256(const std::string& pass, const uint8_t* salt, size_t saltLen,
                    uint32_t iterations, uint8_t* out, size_t outLen) override;
  bool gcmSeal(const uint8_t key[32], const uint8_t iv[12], const uint8_t* aad, size_t aadLen,
               const uint8_t* in, size_t n, uint8_t* out) override;
  Open gcmOpen(const uint8_t key[32], const uint8_t iv[12], const uint8_t* aad, size_t aadLen,
               const uint8_t* in, size_t n, uint8_t* out) override;
  // Behaves like the chip's driver, not like OpenSSL (host_fakes.cpp).
  std::unique_ptr<Aead> gcmStream(const uint8_t key[32], const uint8_t iv[12], bool encrypt) override;
  bool aesBlock(const uint8_t key[32], const uint8_t in[16], uint8_t out[16]) override;
  bool hmac(Hash h, const uint8_t* key, size_t keyLen, const uint8_t* msg, size_t msgLen,
            uint8_t* out, size_t* outLen) override;
};

// Host secure-heap accounting (host_platform.cpp): every block must be all
// zeros when freed, which proves SecureBuf/ZeroingAllocator wipe before free.
struct HeapStats {
  size_t liveBlocks;
  size_t dirtyFrees;  // blocks freed with non-zero bytes (must stay 0)
};
HeapStats heapStats();
// The storage behind the free functions (host_platform.cpp), for injecting failures.
MemStorage& hostStorage();
extern size_t largestAlloc;  // biggest single mem::alloc so far; tests reset it
extern size_t failAllocOf;  // mem::alloc of exactly this size fails; 0 = none
void failNextWrite();  // the next write, rename or remove fails once
std::vector<uint8_t>* hostFile(const std::string& path);  // its bytes, to damage; null when there is none

}  // namespace keyra::vault::test
