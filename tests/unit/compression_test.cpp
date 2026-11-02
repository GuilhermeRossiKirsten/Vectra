#include <gtest/gtest.h>

#include <cstddef>
#include <random>
#include <vector>

#include "vanta/compression/compressor.hpp"
#include "vanta/core/limits.hpp"

using namespace vanta;
using Bytes = std::vector<std::byte>;

namespace {
Bytes text(std::size_t n) {
  Bytes b(n);
  for (std::size_t i = 0; i < n; ++i)
    b[i] = static_cast<std::byte>("vanta archive "[i % 14]);
  return b;
}
Bytes random_bytes(std::size_t n) {
  std::mt19937 g(42);
  Bytes b(n);
  for (auto& x : b)
    x = static_cast<std::byte>(g() & 0xff);
  return b;
}
}  // namespace

class CompressionRoundTrip : public testing::TestWithParam<CompressionAlgorithm> {};

TEST_P(CompressionRoundTrip, Inputs) {
  auto c = make_compressor(GetParam(), 3);
  ASSERT_TRUE(c.has_value());
  for (const Bytes& in : {Bytes{}, Bytes{std::byte{7}}, text(100000), random_bytes(100000)}) {
    auto packed = (*c)->compress(in);
    ASSERT_TRUE(packed.has_value());
    auto out = (*c)->decompress(*packed, in.size());
    ASSERT_TRUE(out.has_value()) << out.error().message;
    EXPECT_EQ(*out, in);
  }
}

TEST_P(CompressionRoundTrip, CompressibleShrinks) {
  if (GetParam() == CompressionAlgorithm::None)
    GTEST_SKIP() << "stored mode does not compress";
  auto c = make_compressor(GetParam(), 3);
  auto packed = (*c)->compress(text(100000));
  ASSERT_TRUE(packed.has_value());
  EXPECT_LT(packed->size(), 10000u);
}

TEST_P(CompressionRoundTrip, WrongExpectedSizeFails) {
  auto c = make_compressor(GetParam(), 3);
  const Bytes in = text(5000);
  auto packed = (*c)->compress(in);
  EXPECT_FALSE((*c)->decompress(*packed, in.size() - 1).has_value());
  EXPECT_FALSE((*c)->decompress(*packed, in.size() + 1).has_value());
}

TEST_P(CompressionRoundTrip, CorruptInputFailsWithoutCrash) {
  auto c = make_compressor(GetParam(), 3);
  const Bytes in = text(5000);
  auto packed = *(*c)->compress(in);
  std::mt19937 g(1);
  for (int i = 0; i < 200; ++i) {
    Bytes bad = packed;
    bad[g() % bad.size()] ^= static_cast<std::byte>(1 + g() % 255);
    auto r = (*c)->decompress(bad, in.size());  // may succeed (benign flip) but must not crash
    if (r) {
      EXPECT_EQ(r->size(), in.size());
    }
  }
  Bytes truncated(packed.begin(), packed.begin() + static_cast<long>(packed.size() / 2));
  EXPECT_FALSE((*c)->decompress(truncated, in.size()).has_value());
}

TEST_P(CompressionRoundTrip, RejectsOversizeExpected) {
  auto c = make_compressor(GetParam(), 3);
  auto r = (*c)->decompress(Bytes{std::byte{0}}, limits::kMaxChunkSize + 1ull);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, ErrorCode::LimitExceeded);
}

INSTANTIATE_TEST_SUITE_P(All, CompressionRoundTrip,
                         testing::Values(CompressionAlgorithm::None,
                                         CompressionAlgorithm::Zstandard,
                                         CompressionAlgorithm::LZ4));

TEST(Compression, LevelValidation) {
  EXPECT_FALSE(make_compressor(CompressionAlgorithm::Zstandard, 0).has_value());
  EXPECT_FALSE(make_compressor(CompressionAlgorithm::Zstandard, 23).has_value());
  EXPECT_TRUE(make_compressor(CompressionAlgorithm::Zstandard, 22).has_value());
  EXPECT_FALSE(make_compressor(CompressionAlgorithm::LZ4, 13).has_value());
  EXPECT_TRUE(make_compressor(CompressionAlgorithm::LZ4, 12).has_value());
}

TEST(Compression, AllLevelsRoundTrip) {
  const Bytes in = text(50000);
  for (int l = 1; l <= 12; ++l) {
    for (auto a : {CompressionAlgorithm::Zstandard, CompressionAlgorithm::LZ4}) {
      auto c = make_compressor(a, l);
      ASSERT_TRUE(c.has_value());
      EXPECT_EQ(*(*c)->decompress(*(*c)->compress(in), in.size()), in);
    }
  }
}

TEST(Compression, FromIdRejectsUnknown) {
  EXPECT_TRUE(compression_from_id(1).has_value());
  EXPECT_FALSE(compression_from_id(200).has_value());
}
