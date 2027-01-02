#include "host_fakes.hpp"

#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

#include <algorithm>
#include <memory>

#include "core/gcm_blocks.hpp"

namespace keyra::vault::test {

bool MemStorage::step() {
  lastFailure_ = Failure::Other;
  int& crash = rail ? rail->crashAfter : crashAfter;
  bool& isDead = rail ? rail->dead : dead;
  if (isDead) return false;
  if (crash == 0) {
    isDead = true;
    return false;
  }
  if (crash > 0) --crash;
  if (readOnly) return false;
  if (failAfter == 0) {
    failAfter = -1;
    return false;
  }
  if (failAfter > 0) --failAfter;
  if (noSpaceAfter == 0) {
    noSpaceAfter = -1;
    lastFailure_ = Failure::NoSpace;
    return false;
  }
  if (noSpaceAfter > 0) --noSpaceAfter;
  return true;
}

Storage::Read MemStorage::read(const std::string& path, std::vector<uint8_t>& out) {
  if (off() || (!failRead.empty() && path == failRead)) return Read::Error;
  auto it = files.find(path);
  if (it == files.end()) return Read::NotFound;
  out = it->second;
  return Read::Ok;
}

bool MemStorage::write(const std::string& path, const uint8_t* data, size_t n) {
  if (!step()) {
    // Power cut mid-write: a torn prefix is what may reach flash.
    if (off()) files[path].assign(data, data + n / 2);
    return false;
  }
  files[path].assign(data, data + n);
  return true;
}

bool MemStorage::rename(const std::string& from, const std::string& to) {
  if (!step()) return false;
  auto it = files.find(from);
  if (it == files.end()) return false;
  files[to] = std::move(it->second);
  files.erase(from);
  return true;
}

bool MemStorage::remove(const std::string& path) {
  if (!step()) return false;
  files.erase(path);
  return true;
}

bool MemStorage::list(const std::string& dir, std::vector<std::string>& names) {
  if (off()) return false;
  names.clear();
  const std::string prefix = dir.empty() ? "" : dir + "/";
  for (const auto& f : files) {
    if (f.first.compare(0, prefix.size(), prefix) != 0) continue;
    std::string rest = f.first.substr(prefix.size());
    if (rest.find('/') == std::string::npos) names.push_back(rest);
  }
  return true;
}

bool MemStorage::format() {
  if (!step()) return false;
  files.clear();
  mountOk = true;  // as on the device: a fresh filesystem, whatever was there
  return true;
}

bool OpenSslCrypto::random(uint8_t* out, size_t n) { return RAND_bytes(out, int(n)) == 1; }

bool OpenSslCrypto::pbkdf2Sha256(const std::string& pass, const uint8_t* salt, size_t saltLen,
                                 uint32_t iterations, uint8_t* out, size_t outLen) {
  ++pbkdf2Calls;
  if (onPbkdf2) onPbkdf2();
  return PKCS5_PBKDF2_HMAC(pass.data(), int(pass.size()), salt, int(saltLen), int(iterations),
                           EVP_sha256(), int(outLen), out) == 1;
}

namespace {
using Ctx = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;

// Like the chip's driver (esp_aes_gcm_update): every call starts a new key stream block and pads its last
// block in the seal's hash. Standard GCM only when every piece but the last is whole blocks.
class ChipAead final : public Crypto::Aead {
 public:
  ChipAead(const uint8_t key[32], const uint8_t iv[12], bool encrypt)
      : aes_(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free), encrypt_(encrypt) {
    ok_ = aes_ && EVP_EncryptInit_ex(aes_.get(), EVP_aes_256_ecb(), nullptr, key, nullptr) == 1;
    const uint8_t zero[16] = {};
    uint8_t h[16];
    block(zero, h);
    for (int i = 0; i < 16; ++i) (i < 8 ? h_.hi : h_.lo) = (i < 8 ? h_.hi : h_.lo) << 8 | h[i];
    std::copy_n(iv, 12, counter_);
    counter_[15] = 1;
    block(counter_, j0_);
  }
  bool ok() const { return ok_; }
  bool update(const uint8_t* in, size_t n, uint8_t* out, size_t& produced) override {
    for (size_t i = 0; i < n; i += 16) {
      uint8_t stream[16], cipher[16] = {};
      for (int b = 15; b > 11 && ++counter_[b] == 0; --b) {}
      block(counter_, stream);
      for (size_t k = i; k < std::min(n, i + 16); ++k) {
        const uint8_t c = encrypt_ ? uint8_t(in[k] ^ stream[k - i]) : in[k];
        out[k] = in[k] ^ stream[k - i];
        cipher[k - i] = c;
      }
      hash(cipher);
    }
    length_ += n;
    produced = n;
    return ok_;
  }
  bool finish(uint8_t[16], size_t& produced, uint8_t tag[16]) override {
    produced = 0;
    seal(tag);
    return ok_ && encrypt_;
  }
  Crypto::Open verify(const uint8_t tag[16], uint8_t[16], size_t& produced) override {
    uint8_t mine[16];
    produced = 0;
    seal(mine);
    return std::equal(mine, mine + 16, tag) ? Crypto::Open::Ok : Crypto::Open::AuthFailed;
  }

 private:
  struct U128 {
    uint64_t hi = 0, lo = 0;
  };
  void block(const uint8_t in[16], uint8_t out[16]) {
    int len = 0;
    ok_ = ok_ && EVP_EncryptUpdate(aes_.get(), out, &len, in, 16) == 1 && len == 16;
  }
  void seal(uint8_t tag[16]) {
    uint8_t lengths[16] = {};
    for (int i = 0; i < 8; ++i) lengths[15 - i] = uint8_t(length_ * 8 >> (8 * i));
    hash(lengths);
    for (int i = 0; i < 16; ++i) tag[i] = uint8_t((i < 8 ? hash_.hi : hash_.lo) >> (56 - 8 * (i % 8))) ^ j0_[i];
  }
  void hash(const uint8_t in[16]) {
    for (int i = 0; i < 16; ++i) (i < 8 ? hash_.hi : hash_.lo) ^= uint64_t(in[i]) << (56 - 8 * (i % 8));
    U128 z, v = h_;
    for (int i = 0; i < 128; ++i) {
      if ((i < 64 ? hash_.hi : hash_.lo) >> (63 - i % 64) & 1) z.hi ^= v.hi, z.lo ^= v.lo;
      const bool carry = v.lo & 1;
      v.lo = v.lo >> 1 | v.hi << 63;
      v.hi = v.hi >> 1 ^ (carry ? 0xE1ull << 56 : 0);
    }
    hash_ = z;
  }
  Ctx aes_;
  bool encrypt_, ok_ = false;
  U128 h_, hash_;
  uint8_t j0_[16] = {}, counter_[16] = {};
  uint64_t length_ = 0;
};
}

std::unique_ptr<Crypto::Aead> OpenSslCrypto::gcmStream(const uint8_t key[32], const uint8_t iv[12],
                                                       bool encrypt) {
  auto op = std::make_unique<ChipAead>(key, iv, encrypt);
  if (!op->ok()) return nullptr;
  if (rawPieces) return op;
  return std::make_unique<WholeBlocks>(std::move(op));
}

bool OpenSslCrypto::aesBlock(const uint8_t key[32], const uint8_t in[16], uint8_t out[16]) {
  Ctx ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  int len = 0;
  return ctx && EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_ecb(), nullptr, key, nullptr) == 1 &&
         EVP_CIPHER_CTX_set_padding(ctx.get(), 0) == 1 && EVP_EncryptUpdate(ctx.get(), out, &len, in, 16) == 1 && len == 16;
}

bool OpenSslCrypto::gcmSeal(const uint8_t key[32], const uint8_t iv[12], const uint8_t* aad,
                            size_t aadLen, const uint8_t* in, size_t n, uint8_t* out) {
  Ctx ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  int len = 0;
  if (!ctx || EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, key, iv) != 1) return false;
  if (aadLen && EVP_EncryptUpdate(ctx.get(), nullptr, &len, aad, int(aadLen)) != 1) return false;
  if (n && EVP_EncryptUpdate(ctx.get(), out, &len, in, int(n)) != 1) return false;
  if (EVP_EncryptFinal_ex(ctx.get(), out + n, &len) != 1) return false;
  return EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, 16, out + n) == 1;
}

Crypto::Open OpenSslCrypto::gcmOpen(const uint8_t key[32], const uint8_t iv[12], const uint8_t* aad,
                                    size_t aadLen, const uint8_t* in, size_t n, uint8_t* out) {
  if (n < 16) return Open::AuthFailed;
  Ctx ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
  int len = 0;
  size_t ctLen = n - 16;
  if (!ctx || EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, key, iv) != 1)
    return Open::Error;
  if (aadLen && EVP_DecryptUpdate(ctx.get(), nullptr, &len, aad, int(aadLen)) != 1)
    return Open::Error;
  if (ctLen && EVP_DecryptUpdate(ctx.get(), out, &len, in, int(ctLen)) != 1) return Open::Error;
  if (EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, 16, const_cast<uint8_t*>(in + ctLen)) != 1)
    return Open::Error;
  return EVP_DecryptFinal_ex(ctx.get(), out + ctLen, &len) == 1 ? Open::Ok : Open::AuthFailed;
}

bool OpenSslCrypto::hmac(Hash h, const uint8_t* key, size_t keyLen, const uint8_t* msg,
                         size_t msgLen, uint8_t* out, size_t* outLen) {
  const EVP_MD* md = h == Hash::Sha1 ? EVP_sha1() : h == Hash::Sha256 ? EVP_sha256() : EVP_sha512();
  unsigned int len = 0;
  if (!HMAC(md, key, int(keyLen), msg, msgLen, out, &len)) return false;
  *outLen = len;
  return true;
}

}  // namespace keyra::vault::test
