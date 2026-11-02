#include <gtest/gtest.h>

#include <cstring>
#include <random>

#include "vanta/core/limits.hpp"
#include "vanta/format/chunk.hpp"
#include "vanta/format/footer.hpp"
#include "vanta/format/header.hpp"
#include "vanta/format/manifest.hpp"

using namespace vanta;
using namespace vanta::format;
using Bytes = std::vector<std::byte>;

namespace {
Header plain_header() {
  Header h;
  h.chunk_size = 4096;
  return h;
}
Header enc_header() {
  Header h;
  h.flags = kFlagEncrypted;
  h.encryption = EncryptionAlgorithm::XChaCha20Poly1305;
  h.kdf = KdfAlgorithm::Argon2id;
  h.kdf_params = {3, 64u << 20};
  h.salt.fill(std::byte{1});
  h.nonce_prefix.fill(std::byte{2});
  h.chunk_size = 1 << 20;
  return h;
}
crypto::AeadCipher cipher_for(const Header& h, unsigned char key = 7) {
  crypto::SecureBytes k(crypto::kKeySize);
  for (auto& b : k.span())
    b = static_cast<std::byte>(key);
  return crypto::AeadCipher(std::move(k), h.nonce_prefix, header_digest(*serialize(h)));
}
ManifestEntry file(std::string path, std::uint64_t size, std::uint64_t first, std::uint32_t cs) {
  ManifestEntry e;
  e.path = std::move(path);
  e.original_size = size;
  e.first_chunk = first;
  e.chunk_count = (size + cs - 1) / cs;
  e.stored_size = e.chunk_count * 40;
  e.mode = 0644;
  e.content_hash.fill(std::byte{5});
  return e;
}
}  // namespace

TEST(Header, RoundTripPlainAndEncrypted) {
  for (const Header& h : {plain_header(), enc_header()}) {
    auto s = serialize(h);
    ASSERT_TRUE(s.has_value()) << s.error().message;
    ASSERT_EQ(s->size(), kHeaderSize);
    auto p = parse_header(*s);
    ASSERT_TRUE(p.has_value()) << p.error().message;
    EXPECT_EQ(*serialize(*p), *s);
  }
}

TEST(Header, GoldenBytes) {
  auto s = *serialize(plain_header());
  const char expect_prefix[] = {'V', 'A', 'N', 'T', 'A', 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0};
  EXPECT_EQ(std::memcmp(s.data(), expect_prefix, sizeof expect_prefix), 0);
  EXPECT_EQ(s[60], std::byte{0});  // chunk_size 4096 = 0x1000 LE: 00 10 00 00
  EXPECT_EQ(s[61], std::byte{0x10});
}

TEST(Header, RejectsMalformed) {
  const auto good = *serialize(enc_header());
  auto mutate = [&](std::size_t i, unsigned char v) {
    auto b = good;
    b[i] = static_cast<std::byte>(v);
    return parse_header(b);
  };
  EXPECT_FALSE(mutate(0, 'X'));    // magic
  EXPECT_FALSE(mutate(6, 2));      // version
  EXPECT_FALSE(mutate(8, 0x02));   // unknown flag
  EXPECT_FALSE(mutate(12, 9));     // compression id
  EXPECT_FALSE(mutate(13, 0));     // encryption off but flag set
  EXPECT_FALSE(mutate(15, 1));     // reserved
  EXPECT_FALSE(mutate(16, 0));     // ops = 0
  EXPECT_FALSE(mutate(27, 0x7f));  // memlimit huge
  EXPECT_FALSE(parse_header(std::span(good).first(63)));
  Bytes longer(good.begin(), good.end());
  longer.push_back(std::byte{0});
  EXPECT_FALSE(parse_header(longer));
  Header h = enc_header();
  h.chunk_size = limits::kMaxChunkSize + 1;
  EXPECT_FALSE(serialize(h));
  h.chunk_size = 100;
  EXPECT_FALSE(serialize(h));
}

TEST(Header, PlainRejectsStrayCryptoFields) {
  Header h = plain_header();
  h.salt[0] = std::byte{1};
  EXPECT_FALSE(serialize(h));
}

TEST(Header, EveryBitFlipIsRejectedOrCanonical) {
  const auto good = *serialize(enc_header());
  for (std::size_t i = 0; i < good.size(); ++i)
    for (int bit = 0; bit < 8; ++bit) {
      auto b = good;
      b[i] ^= static_cast<std::byte>(1 << bit);
      auto p = parse_header(b);
      if (p) {
        EXPECT_EQ(*serialize(*p), b);
      }
    }
}

TEST(Chunk, RoundTripAndSequenceEnforced) {
  const Header h = plain_header();
  ChunkHeader c{3, 4096, 100};
  auto bytes = serialize(c);
  auto p = parse_chunk_header(bytes, h, 3);
  ASSERT_TRUE(p.has_value());
  EXPECT_EQ(p->stored_size, 100u);
  EXPECT_FALSE(parse_chunk_header(bytes, h, 2));  // duplicate / reorder
  EXPECT_FALSE(parse_chunk_header(bytes, h, 4));  // missing
}

TEST(Chunk, RejectsOutOfRangeSizes) {
  const Header h = plain_header();
  EXPECT_FALSE(parse_chunk_header(serialize(ChunkHeader{0, 0, 100}), h, 0));
  EXPECT_FALSE(parse_chunk_header(serialize(ChunkHeader{0, 4097, 100}), h, 0));
  EXPECT_FALSE(parse_chunk_header(serialize(ChunkHeader{0, 10, 31}), h, 0));
  EXPECT_FALSE(parse_chunk_header(serialize(ChunkHeader{0, 10, 0xFFFFFFFF}), h, 0));
  EXPECT_FALSE(parse_chunk_header(Bytes(15), h, 0));
  const Header e = enc_header();
  EXPECT_TRUE(parse_chunk_header(serialize(ChunkHeader{0, 10, 17}), e, 0));
  EXPECT_FALSE(parse_chunk_header(serialize(ChunkHeader{0, 10, 15}), e, 0));
}

TEST(Path, AcceptsAndRejects) {
  for (auto p : {"a", "dir/file.txt", "Ünï/çödé.txt", "a b/c d", "..hidden", "x/.y"})
    EXPECT_TRUE(validate_entry_path(p)) << p;
  for (auto p : {"", "/etc/passwd", "../x", "a/../b", "a/./b", "a//b", "a/", "./a", "C:/x", "a\\b",
                 "a:b", "con", "NUL.txt", "a/COM1", "trail.", "trail ",
                 "a\x01"
                 "b",
                 "q?"})
    EXPECT_FALSE(validate_entry_path(p)) << p;
  EXPECT_FALSE(validate_entry_path(std::string(256, 'a')));
  EXPECT_FALSE(validate_entry_path(std::string(5000, 'a')));
  EXPECT_FALSE(validate_entry_path(std::string("a\0b", 3)));
}

// O Windows lança uma exceção ao converter UTF-8 inválido para um caminho, e um arquivo .vanta é
// entrada não confiável. A codificação alternativa da barra ("\xc0\xaf") é um truque antigo de
// path traversal: um decodificador permissivo a transformaria em '/'.
TEST(Path, RejectsInvalidUtf8) {
  const char* const invalid[] = {
      "\xff",                  // byte que nunca aparece em UTF-8
      "a\x80",                 // continuação sem um byte inicial
      "\xc3",                  // sequência cortada no final do texto
      "\xe2\x82",              // sequência cortada no meio
      "\xc3(",                 // o segundo byte não é uma continuação
      "\xc0\xaf",              // codificação alternativa de '/'
      "\xe0\x80\xaf",          // a mesma barra, com três bytes
      "\xf0\x80\x80\xaf",      // a mesma barra, com quatro bytes
      "\xed\xa0\x80",          // metade de um par substituto do UTF-16
      "\xf4\x90\x80\x80",      // acima de U+10FFFF, o maior caractere do Unicode
      "\xf8\x88\x80\x80\x80",  // cinco bytes: nunca foi UTF-8 válido
  };
  for (const char* path : invalid) {
    EXPECT_FALSE(validate_entry_path(path)) << "aceitou bytes inválidos";
  }
}

TEST(Path, AcceptsEveryUtf8Size) {
  for (auto path : {"a", "\xc3\xa7", "\xe2\x82\xac", "\xf0\x9f\x98\x80", "\xed\x9f\xbf",
                    "\xee\x80\x80", "\xf4\x8f\xbf\xbf"}) {
    EXPECT_TRUE(validate_entry_path(path)) << path;
  }
}

TEST(Manifest, RoundTrip) {
  const std::uint32_t cs = 4096;
  Manifest m;
  ManifestEntry d;
  d.type = EntryType::Directory;
  d.path = "dir";
  d.mode = 0755;
  m.entries = {d, file("dir/a.txt", 10000, 0, cs), file("empty", 0, 3, cs),
               file("dir/b", 1, 3, cs)};
  auto s = serialize(m, cs);
  ASSERT_TRUE(s.has_value()) << s.error().message;
  auto p = parse_manifest(*s, cs);
  ASSERT_TRUE(p.has_value()) << p.error().message;
  ASSERT_EQ(p->entries.size(), 4u);
  EXPECT_EQ(p->entries[1].path, "dir/a.txt");
  EXPECT_EQ(p->entries[1].chunk_count, 3u);
  EXPECT_EQ(*serialize(*p, cs), *s);
}

TEST(Manifest, RejectsHostileContent) {
  const std::uint32_t cs = 4096;
  Manifest m;
  m.entries = {file("../evil", 1, 0, cs)};
  EXPECT_FALSE(serialize(m, cs));

  // Do lado do parser: parte de um manifesto válido e corrompe campos específicos.
  m.entries = {file("a", 1, 0, cs), file("b", 1, 1, cs)};
  Bytes good = *serialize(m, cs);
  ASSERT_TRUE(parse_manifest(good, cs));
  // duplicate path (case-insensitive): rename "b" -> "A"
  Bytes dup = good;
  for (std::size_t i = 0; i + 4 < dup.size(); ++i)
    if (dup[i] == std::byte{'b'} && dup[i - 1] == std::byte{0} && dup[i - 2] == std::byte{1})
      dup[i] = std::byte{'A'};
  EXPECT_FALSE(parse_manifest(dup, cs));
  // absurd entry count must fail without allocating
  Bytes huge = good;
  for (int i = 0; i < 8; ++i)
    huge[static_cast<std::size_t>(i)] = std::byte{0xff};
  auto r = parse_manifest(huge, cs);
  ASSERT_FALSE(r);
  // trailing byte
  Bytes trailing = good;
  trailing.push_back(std::byte{0});
  EXPECT_FALSE(parse_manifest(trailing, cs));
  // every truncation fails cleanly
  for (std::size_t n = 0; n < good.size(); ++n)
    EXPECT_FALSE(parse_manifest(std::span(good).first(n), cs));
}

TEST(Manifest, RejectsMtimeOutsideSupportedRange) {
  Manifest m;
  m.entries = {file("a", 1, 0, 4096)};
  Bytes bytes = *serialize(m, 4096);
  ASSERT_TRUE(parse_manifest(bytes, 4096));

  // Contagem (8) + tipo (1) + tamanho do caminho (2) + caminho (1) + quatro u64 + modo (4) = 48.
  // O byte mais significativo do mtime fica 7 posições depois.
  bytes[48 + 7] = std::byte{0x7f};
  EXPECT_FALSE(parse_manifest(bytes, 4096));

  m.entries[0].mtime_unix = INT64_MAX;
  EXPECT_FALSE(serialize(m, 4096));
}

TEST(Manifest, ChunkCountMismatchRejected) {
  Manifest m;
  m.entries = {file("a", 10000, 0, 4096)};
  m.entries[0].chunk_count = 2;  // should be 3
  EXPECT_FALSE(serialize(m, 4096));
}

TEST(Manifest, RandomBitFlipsNeverCrash) {
  Manifest m;
  m.entries = {file("a/b.txt", 5000, 0, 4096), file("c", 3, 2, 4096)};
  const Bytes good = *serialize(m, 4096);
  std::mt19937 g(3);
  for (int i = 0; i < 3000; ++i) {
    Bytes b = good;
    b[g() % b.size()] ^= static_cast<std::byte>(1 + g() % 255);
    auto p = parse_manifest(b, 4096);
    if (p) {
      EXPECT_TRUE(serialize(*p, 4096).has_value());
    }
  }
}

TEST(ManifestBlob, EncryptedTamperAndHeaderBinding) {
  const Header h = enc_header();
  auto c = cipher_for(h);
  const Bytes data(100, std::byte{9});
  auto blob = *seal_manifest(data, &c);
  EXPECT_EQ(*open_manifest(blob, &c), data);
  blob[10] ^= std::byte{1};
  auto r = open_manifest(blob, &c);
  ASSERT_FALSE(r);
  EXPECT_EQ(r.error().code, ErrorCode::AuthenticationFailed);
  Header other = h;
  other.chunk_size = h.chunk_size * 2;  // different header => different digest
  auto c2 = cipher_for(other);
  EXPECT_FALSE(open_manifest(*seal_manifest(data, &c), &c2));
}

TEST(Footer, RoundTripPlainAndEncrypted) {
  Footer f{5, 1000, 2000, 300, {}};
  f.manifest_hash.fill(std::byte{4});
  auto pb = *encode_footer(f, nullptr);
  EXPECT_EQ(pb.size(), kFooterBlobPlain);
  auto pf = decode_footer(pb, nullptr);
  ASSERT_TRUE(pf);
  EXPECT_EQ(pf->chunk_count, 5u);
  EXPECT_EQ(pf->manifest_hash, f.manifest_hash);
  pb[3] ^= std::byte{1};
  EXPECT_FALSE(decode_footer(pb, nullptr));

  const Header h = enc_header();
  auto c = cipher_for(h);
  auto eb = *encode_footer(f, &c);
  EXPECT_EQ(eb.size(), kFooterBlobEncrypted);
  EXPECT_EQ(decode_footer(eb, &c)->total_original_size, 1000u);
  for (std::size_t i = 0; i < eb.size(); ++i) {
    auto t = eb;
    t[i] ^= std::byte{1};
    auto r = decode_footer(t, &c);
    ASSERT_FALSE(r);
    EXPECT_EQ(r.error().code, ErrorCode::AuthenticationFailed);
  }
  EXPECT_FALSE(decode_footer(std::span(eb).first(eb.size() - 1), &c));
}

TEST(Footer, TailValidation) {
  const Header h = plain_header();
  auto t = encode_tail(static_cast<std::uint32_t>(footer_blob_size(h)));
  EXPECT_TRUE(decode_tail(t, h));
  auto bad = t;
  bad[7] = std::byte{'X'};
  EXPECT_FALSE(decode_tail(bad, h));
  EXPECT_FALSE(decode_tail(encode_tail(5), h));
  EXPECT_FALSE(
      decode_tail(encode_tail(static_cast<std::uint32_t>(footer_blob_size(enc_header()))), h));
}

TEST(Layout, ConsistentAndInconsistent) {
  const Header h = plain_header();
  Manifest m;
  m.entries = {file("a", 5000, 0, 4096)};  // 2 chunks, stored 80
  const std::uint64_t chunk_region = m.entries[0].stored_size + 2 * 16;
  Footer f;
  f.chunk_count = 2;
  f.total_original_size = 5000;
  f.manifest_offset = kHeaderSize + chunk_region;
  f.manifest_size = 77;
  const std::uint64_t size = f.manifest_offset + f.manifest_size + kFooterBlobPlain + kTailSize;
  EXPECT_TRUE(validate_layout(h, f, m, size)) << validate_layout(h, f, m, size).error().message;
  EXPECT_FALSE(validate_layout(h, f, m, size + 1));  // trailing garbage / wrong size
  EXPECT_FALSE(validate_layout(h, f, m, size - 1));  // truncated
  Footer g = f;
  g.chunk_count = 3;
  EXPECT_FALSE(validate_layout(h, g, m, size));
  g = f;
  g.total_original_size = 1;
  EXPECT_FALSE(validate_layout(h, g, m, size));
  g = f;
  g.manifest_offset = 10;
  EXPECT_FALSE(validate_layout(h, g, m, size));
  g = f;
  g.chunk_count = UINT64_MAX;
  EXPECT_FALSE(validate_layout(h, g, m, size));
}
