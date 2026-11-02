#include <gtest/gtest.h>

#include <array>
#include <cstring>
#include <string>
#include <vector>

#include "vanta/crypto/aead.hpp"
#include "vanta/crypto/hash.hpp"
#include "vanta/crypto/kdf.hpp"
#include "vanta/crypto/secure.hpp"

using namespace vanta::crypto;
using vanta::ErrorCode;
using Bytes = std::vector<std::byte>;

namespace {
Bytes bytes(std::string_view s) {
  Bytes b(s.size());
  std::memcpy(b.data(), s.data(), s.size());
  return b;
}
std::string hex(std::span<const std::byte> d) {
  static const char* h = "0123456789abcdef";
  std::string s;
  for (auto b : d) {
    s += h[static_cast<unsigned>(b) >> 4];
    s += h[static_cast<unsigned>(b) & 15];
  }
  return s;
}
KdfParams fast() {
  return KdfParams{1, 8u * 1024 * 1024};
}
std::array<std::byte, kSaltSize> salt(unsigned char v) {
  std::array<std::byte, kSaltSize> s;
  s.fill(static_cast<std::byte>(v));
  return s;
}
}  // namespace

TEST(Hash, Blake3KnownAnswers) {
  EXPECT_EQ(hex(blake3({})), "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262");
  const Bytes abc = bytes("abc");
  EXPECT_EQ(hex(blake3(abc)), "6437b3ac38465133ffb63b75273a8db548c558465d79db03fd359c6cd5bd9d85");
}

TEST(Hash, IncrementalMatchesOneShot) {
  Bytes data(100000);
  for (std::size_t i = 0; i < data.size(); ++i)
    data[i] = static_cast<std::byte>(i * 7);
  Blake3Hasher h;
  h.update(std::span(data).first(1));
  h.update(std::span(data).subspan(1, 5000));
  h.update(std::span(data).subspan(5001));
  EXPECT_EQ(h.finalize(), blake3(data));
}

TEST(Secure, RandomDiffersAndCtEqual) {
  std::array<std::byte, 32> a{}, b{};
  random_bytes(a);
  random_bytes(b);
  EXPECT_NE(a, b);
  EXPECT_TRUE(ct_equal(a, a));
  EXPECT_FALSE(ct_equal(a, b));
  EXPECT_FALSE(ct_equal(std::span(a).first(16), a));
}

TEST(Secure, SecureBytesMoveAndZeroInit) {
  SecureBytes k(32);
  for (auto b : k.span())
    EXPECT_EQ(b, std::byte{0});
  k.span()[0] = std::byte{9};
  SecureBytes m = std::move(k);
  EXPECT_EQ(m.size(), 32u);
  EXPECT_EQ(m.span()[0], std::byte{9});
  EXPECT_EQ(k.size(), 0u);
}

TEST(Kdf, DeterministicAndSensitive) {
  auto a = derive_master_key("pw", salt(1), fast());
  auto b = derive_master_key("pw", salt(1), fast());
  auto c = derive_master_key("pw2", salt(1), fast());
  auto d = derive_master_key("pw", salt(2), fast());
  ASSERT_TRUE(a && b && c && d);
  EXPECT_TRUE(ct_equal(a->span(), b->span()));
  EXPECT_FALSE(ct_equal(a->span(), c->span()));
  EXPECT_FALSE(ct_equal(a->span(), d->span()));
}

TEST(Kdf, ParamBoundsRejectedBeforeWork) {
  EXPECT_FALSE(validate(KdfParams{0, 64u << 20}).has_value());
  EXPECT_FALSE(validate(KdfParams{21, 64u << 20}).has_value());
  EXPECT_FALSE(validate(KdfParams{3, 1u << 20}).has_value());
  auto huge = validate(KdfParams{3, 3ull << 30});
  ASSERT_FALSE(huge.has_value());
  EXPECT_EQ(huge.error().code, ErrorCode::LimitExceeded);
  EXPECT_FALSE(derive_master_key("pw", salt(1), KdfParams{3, 3ull << 30}).has_value());
  EXPECT_TRUE(validate(KdfParams{3, 256u << 20}).has_value());
}

TEST(Kdf, EmptyPasswordRejected) {
  EXPECT_FALSE(derive_master_key("", salt(1), fast()).has_value());
}

TEST(Kdf, SubkeysAreIndependent) {
  auto m = *derive_master_key("pw", salt(1), fast());
  auto k1 = *derive_subkey(m, KeyPurpose::Manifest);
  auto k2 = *derive_subkey(m, KeyPurpose::Chunks);
  auto k3 = *derive_subkey(m, KeyPurpose::Footer);
  auto k1b = *derive_subkey(m, KeyPurpose::Manifest);
  EXPECT_FALSE(ct_equal(k1.span(), k2.span()));
  EXPECT_FALSE(ct_equal(k2.span(), k3.span()));
  EXPECT_FALSE(ct_equal(k1.span(), m.span()));
  EXPECT_TRUE(ct_equal(k1.span(), k1b.span()));
}

namespace {
AeadCipher make_cipher(unsigned char keyv = 1, unsigned char prefixv = 2, unsigned char hd = 3) {
  SecureBytes key(kKeySize);
  for (auto& b : key.span())
    b = static_cast<std::byte>(keyv);
  std::array<std::byte, kNoncePrefixSize> prefix;
  prefix.fill(static_cast<std::byte>(prefixv));
  Digest d;
  d.fill(static_cast<std::byte>(hd));
  return AeadCipher(std::move(key), prefix, d);
}
}  // namespace

TEST(Aead, RoundTrip) {
  auto c = make_cipher();
  const Bytes pt = bytes("hello vanta");
  const Bytes ad = bytes("meta");
  auto ct = c.seal(0, ad, pt);
  ASSERT_TRUE(ct.has_value());
  EXPECT_EQ(ct->size(), pt.size() + kTagSize);
  auto out = c.open(0, ad, *ct);
  ASSERT_TRUE(out.has_value());
  EXPECT_EQ(*out, pt);
}

TEST(Aead, EmptyPlaintext) {
  auto c = make_cipher();
  auto ct = *c.seal(5, {}, {});
  EXPECT_EQ(ct.size(), kTagSize);
  EXPECT_TRUE(c.open(5, {}, ct)->empty());
}

TEST(Aead, TamperingFailsAuthentication) {
  auto c = make_cipher();
  const Bytes pt = bytes("secret data");
  const Bytes ad = bytes("ad");
  const Bytes ct = *c.seal(1, ad, pt);
  for (std::size_t i = 0; i < ct.size(); ++i) {
    Bytes bad = ct;
    bad[i] ^= std::byte{1};
    auto r = c.open(1, ad, bad);
    ASSERT_FALSE(r.has_value());
    EXPECT_EQ(r.error().code, ErrorCode::AuthenticationFailed);
  }
  EXPECT_FALSE(c.open(2, ad, ct));                                  // wrong counter / nonce
  EXPECT_FALSE(c.open(1, bytes("AD"), ct));                         // wrong AD
  EXPECT_FALSE(c.open(1, ad, std::span(ct).first(5)));              // too short
  EXPECT_FALSE(c.open(1, ad, std::span(ct).first(ct.size() - 1)));  // truncated
  EXPECT_FALSE(make_cipher(9).open(1, ad, ct));                     // wrong key
  EXPECT_FALSE(make_cipher(1, 9).open(1, ad, ct));                  // wrong nonce prefix
  EXPECT_FALSE(make_cipher(1, 2, 9).open(1, ad, ct));               // wrong header digest
}

TEST(Aead, DistinctCountersGiveDistinctCiphertext) {
  auto c = make_cipher();
  const Bytes pt = bytes("same plaintext");
  EXPECT_NE(*c.seal(0, {}, pt), *c.seal(1, {}, pt));
}

TEST(Aead, CounterLimit) {
  auto c = make_cipher();
  auto r = c.seal(1ull << 63, {}, {});
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, ErrorCode::LimitExceeded);
}

TEST(Aead, ChunkAssociatedDataIsInjective) {
  EXPECT_NE(chunk_associated_data(1, 10), chunk_associated_data(2, 10));
  EXPECT_NE(chunk_associated_data(1, 10), chunk_associated_data(1, 11));
}
