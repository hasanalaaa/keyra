// Host definitions of the platform hooks: secure heap with wipe-before-free
// accounting, and the instance behind the public free functions.
#include <openssl/crypto.h>

#include <cstdlib>
#include <cstring>

#include "core/secure_buf.hpp"
#include "core/vault_core.hpp"
#include "host_fakes.hpp"

namespace keyra::vault {

namespace {
// Size header in front of each block so free() can verify the wipe.
constexpr size_t kHeader = 16;
size_t gLive = 0, gDirty = 0;
}  // namespace

size_t test::largestAlloc = 0;
size_t test::failAllocOf = 0;

void* mem::alloc(size_t n) {
  test::largestAlloc = std::max(test::largestAlloc, n);
  if (n != 0 && n == test::failAllocOf) return nullptr;
  auto* p = static_cast<uint8_t*>(std::malloc(n + kHeader));
  if (!p) return nullptr;
  std::memcpy(p, &n, sizeof n);
  ++gLive;
  return p + kHeader;
}

void mem::free(void* q) {
  if (!q) return;
  auto* p = static_cast<uint8_t*>(q) - kHeader;
  size_t n;
  std::memcpy(&n, p, sizeof n);
  for (size_t i = 0; i < n; ++i)
    if (p[kHeader + i]) {
      ++gDirty;
      break;
    }
  --gLive;
  std::free(p);
}

void mem::zeroize(void* p, size_t n) { OPENSSL_cleanse(p, n); }

namespace test {
HeapStats heapStats() { return {gLive, gDirty}; }
MemStorage& hostStorage() {
  static MemStorage storage = [] {
    MemStorage s;
    // Same switch as rig.hpp: KEYRA_VAULT_LAYOUT=buckets gives layout 2.
    const char* v = std::getenv("KEYRA_VAULT_LAYOUT");
    if (v && std::strcmp(v, "buckets") == 0) s.files[kHomePath] = {'K', 'Y', 'R', 'H', 1, 0};
    return s;
  }();
  return storage;
}
void failNextWrite() { hostStorage().failAfter = 0; }
std::vector<uint8_t>* hostFile(const std::string& path) {
  const auto it = hostStorage().files.find(path);
  return it == hostStorage().files.end() ? nullptr : &it->second;
}
}  // namespace test

namespace detail {
Vault& instance() {
  static test::MemStorage& storage = test::hostStorage();
  static test::MemCounter counter;
  static test::OpenSslCrypto crypto;
  static test::FakeClock clock;
  static Vault vault(Platform{storage, counter, crypto, clock}, Vault::Options{1000});
  return vault;
}
}  // namespace detail

}  // namespace keyra::vault
