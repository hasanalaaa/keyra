// AES-GCM in pieces on the ESP32's own AES driver.
//
// esp_aes_gcm_update() starts every call at a new 16-byte block: after a piece that is not a whole number of
// blocks it skips the rest of the key stream block and pads the seal's hash. WholeBlocks keeps such pieces
// away from it, so the result is standard GCM. Backups written by 0.3.3 to 0.4.7 went in without it: their
// pieces are of any length, and OldPieces reads them.
#pragma once

#include <memory>

#include "platform.hpp"

namespace keyra::vault {

// Passes only whole blocks on, and the remainder at the end.
class WholeBlocks final : public Crypto::Aead {
 public:
  explicit WholeBlocks(std::unique_ptr<Crypto::Aead> inner) : inner_(std::move(inner)) {}
  ~WholeBlocks() override;
  bool update(const uint8_t* in, size_t n, uint8_t* out, size_t& produced) override;
  bool finish(uint8_t out[16], size_t& produced, uint8_t tag[16]) override;
  Crypto::Open verify(const uint8_t tag[16], uint8_t out[16], size_t& produced) override;

 private:
  std::unique_ptr<Crypto::Aead> inner_;
  uint8_t held_[16] = {};
  size_t have_ = 0;
};

// Decrypts a backup of 0.3.3 to 0.4.7. The caller says where the writer's pieces ended.
class OldPieces {
 public:
  OldPieces(Crypto& crypto, const uint8_t key[32], const uint8_t iv[12]);
  ~OldPieces();
  OldPieces(const OldPieces&) = delete;
  OldPieces& operator=(const OldPieces&) = delete;
  bool ok() const { return ok_; }
  // Before the first open(): whether the file's first bytes are in the old form and not in the standard one.
  bool recognises(const uint8_t* cipher, size_t n) const;
  uint8_t open(uint8_t c);  // the next byte
  void endPiece();
  bool sealed(const uint8_t tag[16]);  // after the last piece

 private:
  bool refill();
  void hash();

  std::unique_ptr<Crypto::Aead> stream_;  // of zeros, so its output is the key stream
  uint8_t keyStream_[256 + 16] = {};
  size_t pos_ = 0;
  uint64_t h_[2] = {}, hash_[2] = {};  // big-endian halves
  uint8_t j0_[16] = {}, block_[16] = {};
  uint64_t length_ = 0;
  bool ok_ = false;
};

}  // namespace keyra::vault
