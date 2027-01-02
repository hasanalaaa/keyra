#include "host_fakes.hpp"

#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

#include <memory>
#include <climits>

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

class OpenSslAead final : public Crypto::Aead {
 public:
  OpenSslAead(const uint8_t key[32], const uint8_t iv[12], bool encrypt)
      : ctx_(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free), encrypt_(encrypt) {
    ok_ = ctx_ && (encrypt ? EVP_EncryptInit_ex(ctx_.get(), EVP_aes_256_gcm(), nullptr, key, iv)
                           : EVP_DecryptInit_ex(ctx_.get(), EVP_aes_256_gcm(), nullptr, key, iv)) == 1;
  }
  bool ok() const { return ok_; }
  bool update(const uint8_t* in, size_t n, uint8_t* out, size_t& produced) override {
    int len = 0;
    produced = 0;
    if (!ok_ || n > INT_MAX || (n && (encrypt_ ? EVP_EncryptUpdate(ctx_.get(), out, &len, in, int(n))
                                                  : EVP_DecryptUpdate(ctx_.get(), out, &len, in, int(n))) != 1))
      return false;
    produced = size_t(len);
    return true;
  }
  bool finish(uint8_t out[16], size_t& produced, uint8_t tag[16]) override {
    int len = 0;
    produced = 0;
    if (!ok_ || !encrypt_ || EVP_EncryptFinal_ex(ctx_.get(), out, &len) != 1) return false;
    produced = size_t(len);
    return EVP_CIPHER_CTX_ctrl(ctx_.get(), EVP_CTRL_GCM_GET_TAG, 16, tag) == 1;
  }
  Crypto::Open verify(const uint8_t tag[16], uint8_t out[16], size_t& produced) override {
    int len = 0;
    produced = 0;
    if (!ok_ || encrypt_ || EVP_CIPHER_CTX_ctrl(ctx_.get(), EVP_CTRL_GCM_SET_TAG, 16,
                                                 const_cast<uint8_t*>(tag)) != 1) return Crypto::Open::Error;
    if (EVP_DecryptFinal_ex(ctx_.get(), out, &len) != 1) return Crypto::Open::AuthFailed;
    produced = size_t(len);
    return Crypto::Open::Ok;
  }
 private:
  Ctx ctx_;
  bool encrypt_ = false, ok_ = false;
};
}

std::unique_ptr<Crypto::Aead> OpenSslCrypto::gcmStream(const uint8_t key[32], const uint8_t iv[12],
                                                       bool encrypt) {
  auto op = std::make_unique<OpenSslAead>(key, iv, encrypt);
  return op->ok() ? std::move(op) : nullptr;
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
