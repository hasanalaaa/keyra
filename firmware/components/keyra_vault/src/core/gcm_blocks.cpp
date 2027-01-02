#include "gcm_blocks.hpp"

#include <algorithm>
#include <cstring>

#include "secure_buf.hpp"

namespace keyra::vault {

WholeBlocks::~WholeBlocks() { mem::zeroize(held_, sizeof held_); }

bool WholeBlocks::update(const uint8_t* in, size_t n, uint8_t* out, size_t& produced) {
  produced = 0;
  if (have_) {
    const size_t take = std::min(n, sizeof held_ - have_);
    if (take) std::memcpy(held_ + have_, in, take);
    have_ += take;
    in += take;
    n -= take;
    if (have_ < sizeof held_) return true;
    if (!inner_->update(held_, sizeof held_, out, produced)) return false;
    have_ = 0;
  }
  const size_t whole = n - n % sizeof held_;
  size_t more = 0;
  if (whole && !inner_->update(in, whole, out + produced, more)) return false;
  produced += more;
  have_ = n - whole;
  if (have_) std::memcpy(held_, in + whole, have_);
  return true;
}

bool WholeBlocks::finish(uint8_t out[16], size_t& produced, uint8_t tag[16]) {
  uint8_t last[16] = {};
  size_t n = 0;
  produced = 0;
  if (have_ && !inner_->update(held_, have_, out, produced)) return false;
  if (!inner_->finish(last, n, tag) || produced + n > sizeof last) return false;
  std::memcpy(out + produced, last, n);
  produced += n;
  return true;
}

Crypto::Open WholeBlocks::verify(const uint8_t tag[16], uint8_t out[16], size_t& produced) {
  uint8_t last[16] = {};
  size_t n = 0;
  produced = 0;
  if (have_ && !inner_->update(held_, have_, out, produced)) return Crypto::Open::Error;
  const Crypto::Open opened = inner_->verify(tag, last, n);
  if (opened == Crypto::Open::Ok && produced + n <= sizeof last) {
    std::memcpy(out + produced, last, n);
    produced += n;
  }
  mem::zeroize(last, sizeof last);
  return opened;
}

namespace {

constexpr char kOpening[] = "{\"entries\":[";  // the first piece of every old file
constexpr size_t kOpeningLen = sizeof kOpening - 1;

uint64_t load(const uint8_t* p) {
  uint64_t v = 0;
  for (int i = 0; i < 8; ++i) v = v << 8 | p[i];
  return v;
}

// x = x * h in GCM's field (NIST SP 800-38D, algorithm 1).
void multiply(uint64_t x[2], const uint64_t h[2]) {
  uint64_t z0 = 0, z1 = 0, v0 = h[0], v1 = h[1];
  for (int i = 0; i < 128; ++i) {
    const uint64_t bit = x[i / 64] >> (63 - i % 64) & 1;
    z0 ^= v0 & (0 - bit);
    z1 ^= v1 & (0 - bit);
    const uint64_t carry = v1 & 1;
    v1 = v1 >> 1 | v0 << 63;
    v0 = v0 >> 1 ^ (0xE100000000000000ull & (0 - carry));
  }
  x[0] = z0;
  x[1] = z1;
}

}  // namespace

OldPieces::OldPieces(Crypto& crypto, const uint8_t key[32], const uint8_t iv[12])
    : stream_(crypto.gcmStream(key, iv, true)) {
  uint8_t in[16] = {}, h[16] = {};
  ok_ = stream_ && crypto.aesBlock(key, in, h);
  std::memcpy(in, iv, 12);
  in[15] = 1;
  ok_ = ok_ && crypto.aesBlock(key, in, j0_) && refill();
  h_[0] = load(h);
  h_[1] = load(h + 8);
  mem::zeroize(h, sizeof h);
}

OldPieces::~OldPieces() {
  mem::zeroize(keyStream_, sizeof keyStream_);
  mem::zeroize(h_, sizeof h_);
  mem::zeroize(j0_, sizeof j0_);
}

bool OldPieces::refill() {
  static constexpr uint8_t kZeros[256] = {};
  size_t produced = 0;
  pos_ = 0;
  return stream_->update(kZeros, sizeof kZeros, keyStream_, produced) && produced == sizeof kZeros;
}

bool OldPieces::recognises(const uint8_t* c, size_t n) const {
  if (!ok_ || n < kOpeningLen + 2) return false;
  const auto reads = [&](size_t at, size_t stream, const char* text) {
    for (size_t i = 0; text[i] != '\0'; ++i)
      if (at + i >= n || (c[at + i] ^ keyStream_[stream + i]) != uint8_t(text[i])) return false;
    return true;
  };
  if (!reads(0, 0, kOpening)) return false;
  // In standard GCM an account or the end of the list goes on in the same key stream block.
  constexpr size_t at = kOpeningLen;
  if (reads(at, at, "{\"id") || reads(at, at, "]}") || reads(at, at, "],")) return false;
  return reads(at, 16, "{\"id\":") || (reads(at, 16, "]") && (reads(at + 1, 32, "}") || reads(at + 1, 32, ",")));
}

uint8_t OldPieces::open(uint8_t c) {
  if (pos_ == sizeof keyStream_ - 16) ok_ = refill() && ok_;
  const uint8_t p = c ^ keyStream_[pos_];
  block_[pos_ % 16] = c;
  ++length_;
  if (++pos_ % 16 == 0) hash();
  return p;
}

void OldPieces::endPiece() {
  if (pos_ % 16 == 0) return;
  std::memset(block_ + pos_ % 16, 0, 16 - pos_ % 16);
  hash();
  pos_ += 16 - pos_ % 16;
}

void OldPieces::hash() {
  hash_[0] ^= load(block_);
  hash_[1] ^= load(block_ + 8);
  multiply(hash_, h_);
}

bool OldPieces::sealed(const uint8_t tag[16]) {
  endPiece();
  hash_[1] ^= length_ * 8;
  multiply(hash_, h_);
  return ok_ && ((hash_[0] ^ load(j0_) ^ load(tag)) | (hash_[1] ^ load(j0_ + 8) ^ load(tag + 8))) == 0;
}

}  // namespace keyra::vault
