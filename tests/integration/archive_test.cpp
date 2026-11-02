#include "vanta/archive/archive.hpp"

#include <gtest/gtest.h>

#ifndef _WIN32
#include <unistd.h>  // geteuid
#endif

#include <algorithm>
#include <chrono>
#include <fstream>
#include <ios>
#include <map>
#include <random>
#include <sstream>
#include <system_error>

#include "vanta/format/footer.hpp"
#include "vanta/format/header.hpp"

using namespace vanta;
namespace fs = std::filesystem;

namespace {

// O ctest roda cada teste em um processo próprio, às vezes ao mesmo tempo. O número sorteado impede
// que dois processos usem a mesma pasta.
fs::path temporary_root() {
  static const unsigned process_tag = std::random_device{}();
  return fs::temp_directory_path() / ("vanta_tests_" + std::to_string(process_tag));
}

// Apaga as pastas temporárias criadas pelos testes quando o processo termina.
class TemporaryRootCleanup : public testing::Environment {
 public:
  void TearDown() override { fs::remove_all(temporary_root()); }
};
const auto* const cleanup = testing::AddGlobalTestEnvironment(new TemporaryRootCleanup);

fs::path fresh_dir(const std::string& name) {
  static int counter = 0;
  fs::path path = temporary_root() / (name + "_" + std::to_string(counter++));
  fs::create_directories(path);
  return path;
}

void write_file(const fs::path& p, const std::string& data) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << data;
}

std::string read_file(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

std::string rand_bytes(std::size_t n, unsigned seed = 1) {
  std::mt19937 g(seed);
  std::string s(n, '\0');
  for (auto& c : s)
    c = static_cast<char>(g());
  return s;
}

// Relative path -> content ("<dir>" for directories).
std::map<std::string, std::string> snapshot(const fs::path& root) {
  std::map<std::string, std::string> m;
  for (const auto& e : fs::recursive_directory_iterator(root)) {
    auto rel = e.path().lexically_relative(root).generic_string();
    m[rel] = e.is_directory() ? "<dir>" : read_file(e.path());
  }
  return m;
}

ArchiveOptions fast_enc(std::string_view pw = "correct horse") {
  ArchiveOptions o;
  o.encryption = EncryptionAlgorithm::XChaCha20Poly1305;
  o.password = pw;
  o.kdf_params = {1, 8u << 20};
  o.chunk_size = 4096;
  return o;
}

fs::path make_tree() {
  const fs::path src = fresh_dir("src");
  write_file(src / "small.txt", "hello vanta\n");
  write_file(src / "empty.bin", "");
  write_file(src / "nested/deeper/deepest/file.dat", rand_bytes(10000, 2));
  write_file(src / "nested/text.txt", std::string(50000, 'a'));
  write_file(src / "big.bin", rand_bytes(3 * 4096 + 17, 3));  // multi-chunk with partial tail
  write_file(src / "exact.bin", rand_bytes(2 * 4096, 4));     // exact multiple of chunk size
  write_file(src / "unicode/ação_日本語_ü.txt", "olá");
  write_file(src / "special chars/a b (1) [x] #y &z.txt", "s");
  fs::create_directories(src / "empty_dir/sub");
  return src;
}

std::vector<std::byte> slurp(const fs::path& p) {
  auto s = read_file(p);
  return {reinterpret_cast<const std::byte*>(s.data()),
          reinterpret_cast<const std::byte*>(s.data()) + s.size()};
}
void spit(const fs::path& p, const std::vector<std::byte>& b) {
  std::ofstream(p, std::ios::binary)
      .write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}

}  // namespace

struct Param {
  CompressionAlgorithm comp;
  bool encrypt;
};
class RoundTrip : public testing::TestWithParam<Param> {};

TEST_P(RoundTrip, PackExtractEqualsInput) {
  const fs::path src = make_tree();
  ArchiveOptions o = GetParam().encrypt ? fast_enc() : ArchiveOptions{};
  o.chunk_size = 4096;
  o.compression = GetParam().comp;
  o.compression_level = 1;
  o.password = GetParam().encrypt ? "pw" : "";
  const fs::path arc = fresh_dir("arc") / "a.vanta";
  auto st = Archive(o).pack(src, arc);
  ASSERT_TRUE(st.has_value()) << st.error().message;
  EXPECT_EQ(st->files, 8u);
  EXPECT_EQ(st->directories, 7u);

  ReadOptions ro{GetParam().encrypt ? "pw" : ""};
  ASSERT_TRUE(Archive::verify(arc, ro).has_value());
  const fs::path out = fresh_dir("out") / "restored";
  auto ex = Archive::extract(arc, out, ExtractOptions{ro});
  ASSERT_TRUE(ex.has_value()) << ex.error().message;
  EXPECT_EQ(snapshot(out), snapshot(src));
  EXPECT_EQ(ex->bytes, st->original_bytes);
  // no staging leftovers
  for (const auto& e : fs::directory_iterator(out.parent_path()))
    EXPECT_EQ(e.path().filename(), "restored");
}
INSTANTIATE_TEST_SUITE_P(All, RoundTrip,
                         testing::Values(Param{CompressionAlgorithm::Zstandard, true},
                                         Param{CompressionAlgorithm::Zstandard, false},
                                         Param{CompressionAlgorithm::LZ4, true},
                                         Param{CompressionAlgorithm::None, false}));

TEST(Archive, SingleFileAndEmptyDirectory) {
  const fs::path d = fresh_dir("single");
  write_file(d / "one.txt", "x");
  const fs::path arc = d / "one.vanta";
  ASSERT_TRUE(Archive().pack(d / "one.txt", arc));
  auto out = fresh_dir("o") / "r";
  ASSERT_TRUE(Archive::extract(arc, out, {}));
  EXPECT_EQ(read_file(out / "one.txt"), "x");

  const fs::path empty = fresh_dir("emptysrc");
  ASSERT_TRUE(Archive().pack(empty, d / "empty.vanta"));
  auto out2 = fresh_dir("o2") / "r";
  ASSERT_TRUE(Archive::extract(d / "empty.vanta", out2, {}));
  EXPECT_TRUE(fs::is_directory(out2));
}

TEST(Archive, LargerThanOneDefaultChunk) {
  const fs::path src = fresh_dir("large");
  write_file(src / "f.bin", rand_bytes(5 * 1024 * 1024 + 123, 9));
  const fs::path arc = fresh_dir("la") / "a.vanta";
  ASSERT_TRUE(Archive().pack(src, arc));
  auto out = fresh_dir("lo") / "r";
  ASSERT_TRUE(Archive::extract(arc, out, {}));
  EXPECT_EQ(snapshot(out), snapshot(src));
}

TEST(Archive, SamePasswordProducesDifferentArchives) {
  const fs::path src = make_tree();
  const fs::path dir = fresh_dir("det");
  ASSERT_TRUE(Archive(fast_enc()).pack(src, dir / "a.vanta"));
  ASSERT_TRUE(Archive(fast_enc()).pack(src, dir / "b.vanta"));
  EXPECT_NE(read_file(dir / "a.vanta"), read_file(dir / "b.vanta"));  // fresh salt + nonce prefix
}

TEST(Archive, PlaintextNotVisibleInEncryptedArchive) {
  const fs::path src = fresh_dir("leak");
  write_file(src / "top_secret_filename.txt", std::string(2000, 'Q') + "SECRET-MARKER");
  ArchiveOptions o = fast_enc();
  o.compression = CompressionAlgorithm::None;  // worst case for leakage
  const fs::path arc = fresh_dir("leaka") / "a.vanta";
  ASSERT_TRUE(Archive(o).pack(src, arc));
  const std::string raw = read_file(arc);
  EXPECT_EQ(raw.find("SECRET-MARKER"), std::string::npos);
  EXPECT_EQ(raw.find("top_secret_filename"), std::string::npos);
  EXPECT_EQ(raw.find("QQQQQQQQ"), std::string::npos);
}

TEST(Archive, OutputExistsRequiresForce) {
  const fs::path src = fresh_dir("force");
  write_file(src / "a", "1");
  const fs::path arc = fresh_dir("forcea") / "a.vanta";
  ASSERT_TRUE(Archive().pack(src, arc));
  EXPECT_FALSE(Archive().pack(src, arc));
  ArchiveOptions o;
  o.force = true;
  EXPECT_TRUE(Archive(o).pack(src, arc));
}

TEST(Archive, PackDoesNotIncludeItsOwnOutputAndLeavesNoTempOnFailure) {
  const fs::path src = fresh_dir("self");
  write_file(src / "a", "1");
  ASSERT_TRUE(Archive().pack(src, src / "self.vanta"));
  auto info = Archive::list(src / "self.vanta", {});
  ASSERT_TRUE(info);
  EXPECT_EQ(info->details->entries.size(), 1u);

  ArchiveOptions bad;
  bad.chunk_size = 10;  // invalid
  const fs::path dir = fresh_dir("fail");
  EXPECT_FALSE(Archive(bad).pack(src, dir / "x.vanta"));
  EXPECT_TRUE(fs::is_empty(dir));
}

TEST(Archive, SymlinksAreSkippedNotFollowed) {
  const fs::path src = fresh_dir("sym");
  const fs::path outside = fresh_dir("outside");
  write_file(outside / "secret.txt", "outside data");
  write_file(src / "real.txt", "real");
  std::error_code ec;
  fs::create_symlink(outside / "secret.txt", src / "link_to_file", ec);
  fs::create_directory_symlink(outside, src / "link_to_dir", ec);
  if (ec)
    GTEST_SKIP() << "symlinks unsupported";
  const fs::path arc = fresh_dir("syma") / "a.vanta";
  auto st = Archive().pack(src, arc);
  ASSERT_TRUE(st);
  EXPECT_EQ(st->skipped, 2u);
  EXPECT_EQ(st->files, 1u);
  EXPECT_EQ(read_file(arc).find("outside data"), std::string::npos);
}

// No Windows, um arquivo chamado "has:colon.txt" não pode existir: o sistema entende o nome como um
// fluxo alternativo do arquivo "has".
#ifndef _WIN32
TEST(Archive, UnsafeSourceNamesRejectedAtPack) {
  const fs::path src = fresh_dir("bad");
  write_file(src / "has:colon.txt", "x");
  EXPECT_FALSE(Archive().pack(src, fresh_dir("bada") / "a.vanta"));
}
#endif

// ---------------- security ----------------

TEST(Security, WrongOrMissingPassword) {
  const fs::path src = make_tree();
  const fs::path arc = fresh_dir("pw") / "a.vanta";
  ASSERT_TRUE(Archive(fast_enc("right")).pack(src, arc));
  auto wrong = Archive::verify(arc, ReadOptions{"wrong"});
  ASSERT_FALSE(wrong);
  EXPECT_EQ(wrong.error().code, ErrorCode::AuthenticationFailed);
  auto none = Archive::verify(arc, ReadOptions{""});
  ASSERT_FALSE(none);
  EXPECT_EQ(none.error().code, ErrorCode::InvalidArgument);
  auto out = fresh_dir("pwo") / "r";
  EXPECT_FALSE(Archive::extract(arc, out, ExtractOptions{ReadOptions{"wrong"}, false}));
  EXPECT_FALSE(fs::exists(out));
}

TEST(Security, EveryByteFlipIsDetected) {
  const fs::path src = fresh_dir("flip");
  write_file(src / "a.txt", std::string(6000, 'z'));
  write_file(src / "b.bin", rand_bytes(5000, 5));
  const fs::path arc = fresh_dir("flipa") / "a.vanta";
  ASSERT_TRUE(Archive(fast_enc()).pack(src, arc));
  const auto good = slurp(arc);
  const fs::path bad = arc.parent_path() / "bad.vanta";
  // Encrypted + authenticated: flipping ANY byte must make verification fail.
  for (std::size_t i = 0; i < good.size(); ++i) {
    auto b = good;
    b[i] ^= std::byte{0x01};
    spit(bad, b);
    ASSERT_FALSE(Archive::verify(bad, ReadOptions{"correct horse"}))
        << "flip at byte " << i << " went undetected";
  }
}

TEST(Security, UnencryptedCorruptionDetected) {
  const fs::path src = fresh_dir("uflip");
  write_file(src / "a.txt", std::string(6000, 'z') + rand_bytes(3000, 6));
  const fs::path arc = fresh_dir("uflipa") / "a.vanta";
  ArchiveOptions o;
  o.chunk_size = 4096;
  ASSERT_TRUE(Archive(o).pack(src, arc));
  const auto good = slurp(arc);
  const fs::path bad = arc.parent_path() / "bad.vanta";
  for (std::size_t i = 0; i < good.size(); ++i) {
    auto b = good;
    b[i] ^= std::byte{0x01};
    spit(bad, b);
    // Todo byte é coberto por um checksum BLAKE3 ou por uma validação estrutural.
    ASSERT_FALSE(Archive::verify(bad, {})) << "flip at byte " << i << " went undetected";
  }
}

TEST(Security, TruncationAtEveryLengthFails) {
  const fs::path src = fresh_dir("trunc");
  write_file(src / "a.txt", rand_bytes(9000, 7));
  const fs::path arc = fresh_dir("trunca") / "a.vanta";
  ASSERT_TRUE(Archive(fast_enc()).pack(src, arc));
  const auto good = slurp(arc);
  const fs::path bad = arc.parent_path() / "bad.vanta";
  for (std::size_t n = 0; n < good.size(); n += 1) {
    spit(bad, std::vector<std::byte>(good.begin(), good.begin() + static_cast<long>(n)));
    ASSERT_FALSE(Archive::verify(bad, ReadOptions{"correct horse"})) << "truncation to " << n;
  }
  auto extra = good;
  extra.push_back(std::byte{0});
  spit(bad, extra);
  EXPECT_FALSE(Archive::verify(bad, ReadOptions{"correct horse"}));  // trailing garbage
}

TEST(Security, ChunkSwapDuplicateAndRemovalDetected) {
  const fs::path src = fresh_dir("swap");
  write_file(src / "a.bin", rand_bytes(4096 * 3, 8));
  ArchiveOptions o = fast_enc();
  o.compression = CompressionAlgorithm::None;
  const fs::path arc = fresh_dir("swapa") / "a.vanta";
  ASSERT_TRUE(Archive(o).pack(src, arc));
  auto good = slurp(arc);
  // With compression None, each chunk record = 16 + 4096 + 16 bytes, starting at offset 64.
  const std::size_t rec = 16 + 4096 + 16;
  const fs::path bad = arc.parent_path() / "bad.vanta";
  auto swapped = good;
  std::swap_ranges(swapped.begin() + 64, swapped.begin() + 64 + static_cast<long>(rec),
                   swapped.begin() + 64 + static_cast<long>(rec));
  spit(bad, swapped);
  EXPECT_FALSE(Archive::verify(bad, ReadOptions{"correct horse"}));
  auto dup = good;  // overwrite chunk 1 with chunk 0
  std::copy(good.begin() + 64, good.begin() + 64 + static_cast<long>(rec),
            dup.begin() + 64 + static_cast<long>(rec));
  spit(bad, dup);
  EXPECT_FALSE(Archive::verify(bad, ReadOptions{"correct horse"}));
  auto removed = good;  // drop chunk 1 entirely
  removed.erase(removed.begin() + 64 + static_cast<long>(rec),
                removed.begin() + 64 + 2 * static_cast<long>(rec));
  spit(bad, removed);
  EXPECT_FALSE(Archive::verify(bad, ReadOptions{"correct horse"}));
}

TEST(Security, FailedExtractPublishesNothing) {
  const fs::path src = fresh_dir("atomic");
  write_file(src / "a.txt", "aaaa");
  write_file(src / "z.bin", rand_bytes(9000, 10));
  const fs::path arc = fresh_dir("atomica") / "a.vanta";
  ArchiveOptions o = fast_enc();
  o.compression = CompressionAlgorithm::None;
  ASSERT_TRUE(Archive(o).pack(src, arc));
  auto b = slurp(arc);
  b[b.size() - 80 - 8 - 200] ^= std::byte{1};  // corrupt late data (inside z.bin chunks/manifest)
  const fs::path bad = arc.parent_path() / "bad.vanta";
  spit(bad, b);
  const fs::path parent = fresh_dir("atomico");
  EXPECT_FALSE(
      Archive::extract(bad, parent / "out", ExtractOptions{ReadOptions{"correct horse"}, false}));
  EXPECT_FALSE(fs::exists(parent / "out"));
  EXPECT_TRUE(fs::is_empty(parent)) << "staging directory leaked";
}

TEST(Security, ExtractDestinationPolicy) {
  const fs::path src = fresh_dir("dest");
  write_file(src / "a.txt", "new");
  const fs::path arc = fresh_dir("desta") / "a.vanta";
  ASSERT_TRUE(Archive().pack(src, arc));

  const fs::path d = fresh_dir("destd");
  write_file(d / "keep.txt", "keep");
  write_file(d / "a.txt", "old");
  EXPECT_FALSE(Archive::extract(arc, d, {}));  // non-empty without force
  EXPECT_EQ(read_file(d / "a.txt"), "old");
  ExtractOptions f;
  f.force = true;
  ASSERT_TRUE(Archive::extract(arc, d, f));
  EXPECT_EQ(read_file(d / "a.txt"), "new");
  EXPECT_EQ(read_file(d / "keep.txt"), "keep");  // force never deletes unrelated files

  const fs::path target = fresh_dir("linktarget");
  std::error_code ec;
  const fs::path link = fresh_dir("linkparent") / "link";
  fs::create_directory_symlink(target, link, ec);
  if (!ec) {
    EXPECT_FALSE(Archive::extract(arc, link, {}));
    EXPECT_TRUE(fs::is_empty(target));
  }
  // symlink inside destination must not be written through, even with force
  const fs::path d2 = fresh_dir("destd2");
  const fs::path outside = fresh_dir("outside2");
  fs::create_symlink(outside / "victim.txt", d2 / "a.txt", ec);
  if (!ec) {
    EXPECT_FALSE(Archive::extract(arc, d2, f));
    EXPECT_FALSE(fs::exists(outside / "victim.txt"));
  }
}

TEST(Security, OutputLimitEnforcedBeforeExtraction) {
  const fs::path src = fresh_dir("limit");
  write_file(src / "a", std::string(100000, 'a'));
  const fs::path arc = fresh_dir("limita") / "a.vanta";
  ASSERT_TRUE(Archive().pack(src, arc));
  ReadOptions ro;
  ro.max_output_bytes = 1000;
  auto r = Archive::verify(arc, ro);
  ASSERT_FALSE(r);
  EXPECT_EQ(r.error().code, ErrorCode::LimitExceeded);
}

TEST(Security, InspectWithoutPasswordRevealsNoFileNames) {
  const fs::path src = fresh_dir("insp");
  write_file(src / "name.txt", "x");
  const fs::path arc = fresh_dir("inspa") / "a.vanta";
  ASSERT_TRUE(Archive(fast_enc()).pack(src, arc));
  auto info = Archive::inspect(arc, {});
  ASSERT_TRUE(info);
  EXPECT_TRUE(info->encrypted);
  EXPECT_FALSE(info->details.has_value());
  auto full = Archive::inspect(arc, ReadOptions{"correct horse"});
  ASSERT_TRUE(full);
  ASSERT_TRUE(full->details.has_value());
  EXPECT_EQ(full->details->entries[0].path, "name.txt");
}

TEST(Security, NotAnArchive) {
  const fs::path d = fresh_dir("na");
  write_file(d / "x", "hello this is not an archive at all, just text");
  EXPECT_FALSE(Archive::verify(d / "x", {}));
  write_file(d / "e", "");
  EXPECT_FALSE(Archive::verify(d / "e", {}));
  EXPECT_FALSE(Archive::verify(d / "missing", {}));
}

TEST(Archive, DestinationWithTrailingSlash) {
  const fs::path src = fresh_dir("slash");
  write_file(src / "a.txt", "x");
  const fs::path arc = fresh_dir("slasha") / "a.vanta";
  ASSERT_TRUE(Archive().pack(src, arc));
  const fs::path parent = fresh_dir("slasho");
  auto extracted = Archive::extract(arc, (parent / "restored").string() + "/", {});
  ASSERT_TRUE(extracted) << extracted.error().message;
  EXPECT_EQ(read_file(parent / "restored" / "a.txt"), "x");
}

TEST(Archive, FarFutureTimestampDoesNotOverflow) {
  const fs::path src = fresh_dir("future");
  write_file(src / "a.txt", "x");
  using namespace std::chrono;
  // Ano ~2396: válido para o sistema de arquivos, mas fora do alcance de system_clock
  // (nanossegundos). A soma é feita em duas etapas porque 370 anos em nanossegundos não cabem em um
  // int64.
  const auto years_200 = hours(24 * 365 * 200);
  const auto years_170 = hours(24 * 365 * 170);
  fs::last_write_time(src / "a.txt", fs::file_time_type::clock::now() + years_200 + years_170);
  const fs::path arc = fresh_dir("futurea") / "a.vanta";
  auto packed = Archive().pack(src, arc);
  ASSERT_TRUE(packed) << packed.error().message;
  auto out = fresh_dir("futureo") / "r";
  auto extracted = Archive::extract(arc, out, {});
  ASSERT_TRUE(extracted) << extracted.error().message;
}

TEST(Archive, MergeConflictChangesNothing) {
  const fs::path src = fresh_dir("merge");
  write_file(src / "a.txt", "new a");
  write_file(src / "z.txt", "new z");
  const fs::path arc = fresh_dir("mergea") / "a.vanta";
  ASSERT_TRUE(Archive().pack(src, arc));

  const fs::path destination = fresh_dir("merged");
  const fs::path outside = fresh_dir("mergeout");
  write_file(destination / "a.txt", "old a");
  std::error_code link_error;
  fs::create_symlink(outside / "victim.txt", destination / "z.txt", link_error);
  if (link_error)
    GTEST_SKIP() << "symlinks unsupported";

  ExtractOptions options;
  options.force = true;
  EXPECT_FALSE(Archive::extract(arc, destination, options));
  EXPECT_EQ(read_file(destination / "a.txt"), "old a");  // o conflito em z.txt barrou tudo
  EXPECT_FALSE(fs::exists(outside / "victim.txt"));
}

TEST(Archive, RestoresMtime) {
  const fs::path src = fresh_dir("mtime");
  write_file(src / "a.txt", "x");
  const auto when = fs::last_write_time(src / "a.txt");
  const fs::path arc = fresh_dir("mtimea") / "a.vanta";
  ASSERT_TRUE(Archive().pack(src, arc));
  auto out = fresh_dir("mtimeo") / "r";
  ASSERT_TRUE(Archive::extract(arc, out, {}));
  const auto restored = fs::last_write_time(out / "a.txt");
  // A comparação é feita em segundos porque, na libc++, a diferença entre duas datas de arquivo usa
  // um inteiro de 128 bits, que o GoogleTest não sabe imprimir.
  const auto difference = std::chrono::abs(restored - when);
  EXPECT_LE(std::chrono::duration_cast<std::chrono::seconds>(difference).count(), 1);
}

// O Windows não tem permissões no estilo Unix: `fs::permissions` só liga e desliga o atributo de
// somente leitura.
#ifndef _WIN32
TEST(Archive, RestoresMode) {
  const fs::path src = fresh_dir("meta");
  write_file(src / "a.txt", "x");
  fs::permissions(src / "a.txt", fs::perms::owner_read | fs::perms::owner_write);
  fs::create_directory(src / "restricted");
  fs::permissions(src / "restricted", fs::perms::owner_read | fs::perms::owner_exec);
  const fs::path arc = fresh_dir("metaa") / "a.vanta";
  ASSERT_TRUE(Archive().pack(src, arc));
  auto out = fresh_dir("metao") / "r";
  ASSERT_TRUE(Archive::extract(arc, out, {}));
  EXPECT_EQ(fs::status(out / "a.txt").permissions() & fs::perms::mask,
            fs::perms::owner_read | fs::perms::owner_write);
  EXPECT_EQ(fs::status(out / "restricted").permissions() & fs::perms::mask,
            fs::perms::owner_read | fs::perms::owner_exec);
}
#endif

TEST(Archive, DestinationRootHasDefaultPermissions) {
  const fs::path src = fresh_dir("rootperm");
  write_file(src / "a.txt", "x");
  const fs::path arc = fresh_dir("rootperma") / "a.vanta";
  ASSERT_TRUE(Archive().pack(src, arc));
  const fs::path parent = fresh_dir("rootpermo");
  fs::create_directory(parent / "probe");
  ASSERT_TRUE(Archive::extract(arc, parent / "restored", {}));
  EXPECT_EQ(fs::status(parent / "restored").permissions(),
            fs::status(parent / "probe").permissions());
}

#ifndef _WIN32
TEST(Archive, UnreadableSubdirectoryFailsInsteadOfDroppingFiles) {
  if (::geteuid() == 0)
    GTEST_SKIP() << "root ignora permissões";
  const fs::path src = fresh_dir("locked");
  write_file(src / "a.txt", "a");
  write_file(src / "locked/b.txt", "b");
  write_file(src / "z.txt", "z");
  fs::permissions(src / "locked", fs::perms::none);
  auto packed = Archive().pack(src, fresh_dir("lockeda") / "a.vanta");
  fs::permissions(src / "locked", fs::perms::owner_all);
  EXPECT_FALSE(packed) << "o pack terminou com sucesso e perdeu arquivos silenciosamente";
}
#endif

// Simula um atacante que conhece o formato: altera o manifesto de um arquivo sem criptografia e
// recalcula os checksums. Quem barra o ataque tem de ser a política de caminhos.
TEST(Security, PathTraversalInCraftedArchiveIsRejected) {
  const fs::path src = fresh_dir("traversal");
  write_file(src / "xx/evil.txt", "payload");
  const fs::path dir = fresh_dir("traversala");
  const fs::path good = dir / "good.vanta";
  ASSERT_TRUE(Archive().pack(src, good));

  std::vector<std::byte> bytes = slurp(good);
  const std::size_t footer_offset = bytes.size() - format::kTailSize - format::kFooterBlobPlain;
  const auto footer_blob = std::span(bytes).subspan(footer_offset, format::kFooterBlobPlain);
  format::Footer footer = *format::decode_footer(footer_blob, nullptr);

  // Troca "xx" por ".." em todos os caminhos do manifesto. O tamanho dos caminhos não muda.
  const auto manifest = std::span(bytes).subspan(footer.manifest_offset, footer.manifest_size);
  for (std::size_t i = 0; i + 1 < manifest.size(); ++i) {
    if (manifest[i] == std::byte{'x'} && manifest[i + 1] == std::byte{'x'}) {
      manifest[i] = manifest[i + 1] = std::byte{'.'};
    }
  }
  footer.manifest_hash = crypto::blake3(manifest);
  const auto new_footer = *format::encode_footer(footer, nullptr);
  std::ranges::copy(new_footer, footer_blob.begin());

  const fs::path crafted = dir / "crafted.vanta";
  spit(crafted, bytes);

  const fs::path parent = fresh_dir("traversalo");
  const auto result = Archive::extract(crafted, parent / "sandbox/out", {});
  ASSERT_FALSE(result);
  EXPECT_NE(result.error().message.find("unsafe path"), std::string::npos)
      << result.error().message;
  EXPECT_FALSE(fs::exists(parent / "sandbox/evil.txt"));
  EXPECT_FALSE(fs::exists(parent / "evil.txt"));
}

TEST(Progress, ReportsEveryChunkInOrder) {
  const fs::path src = fresh_dir("progress");
  write_file(src / "a.bin", rand_bytes(4096 * 2 + 10, 11));
  write_file(src / "b.bin", rand_bytes(4096, 12));
  constexpr std::uint64_t kTotal = 4096 * 3 + 10;

  std::vector<Progress> events;
  std::vector<std::string> paths;
  const auto record = [&](const Progress& progress) {
    events.push_back(progress);
    paths.emplace_back(progress.current_path);
    return true;
  };

  ArchiveOptions options = fast_enc();
  options.on_progress = record;
  const fs::path arc = fresh_dir("progressa") / "a.vanta";
  ASSERT_TRUE(Archive(options).pack(src, arc));

  // Com criptografia, a primeira notícia é a derivação de chaves. Depois vem um aviso por chunk.
  ASSERT_EQ(events.size(), 5u);
  EXPECT_EQ(events[0].stage, ProgressStage::DerivingKeys);
  EXPECT_EQ(events[1].stage, ProgressStage::Processing);
  EXPECT_EQ(paths[1], "a.bin");
  EXPECT_EQ(paths[4], "b.bin");
  EXPECT_EQ(events[4].done_bytes, kTotal);
  EXPECT_EQ(events[4].total_bytes, kTotal);

  events.clear();
  paths.clear();
  ReadOptions read;
  read.password = "correct horse";
  read.on_progress = record;
  ASSERT_TRUE(Archive::verify(arc, read));
  ASSERT_EQ(events.size(), 5u);
  EXPECT_EQ(events[0].stage, ProgressStage::DerivingKeys);
  for (std::size_t i = 2; i < events.size(); ++i) {
    EXPECT_GT(events[i].done_bytes, events[i - 1].done_bytes);
  }
  EXPECT_EQ(events[4].done_bytes, kTotal);
  EXPECT_EQ(events[4].total_bytes, kTotal);
}

TEST(Progress, CancellingPackLeavesNothingBehind) {
  const fs::path src = fresh_dir("cancelpack");
  write_file(src / "a.bin", rand_bytes(4096 * 3, 13));
  const fs::path dir = fresh_dir("cancelpacka");

  ArchiveOptions options;
  options.chunk_size = 4096;
  int calls = 0;
  options.on_progress = [&](const Progress&) { return ++calls < 2; };

  const auto packed = Archive(options).pack(src, dir / "a.vanta");
  ASSERT_FALSE(packed);
  EXPECT_EQ(packed.error().code, ErrorCode::Cancelled);
  EXPECT_EQ(calls, 2);
  EXPECT_TRUE(fs::is_empty(dir));
}

TEST(Progress, CancellingExtractLeavesNothingBehind) {
  const fs::path src = fresh_dir("cancelext");
  write_file(src / "a.bin", rand_bytes(4096 * 3, 14));
  const fs::path arc = fresh_dir("cancelexta") / "a.vanta";
  ASSERT_TRUE(Archive(fast_enc()).pack(src, arc));

  ExtractOptions options;
  options.password = "correct horse";
  int calls = 0;
  options.on_progress = [&](const Progress&) { return ++calls < 3; };

  const fs::path parent = fresh_dir("cancelexto");
  const auto extracted = Archive::extract(arc, parent / "out", options);
  ASSERT_FALSE(extracted);
  EXPECT_EQ(extracted.error().code, ErrorCode::Cancelled);
  EXPECT_TRUE(fs::is_empty(parent)) << "a área temporária com dados decifrados ficou para trás";
}

TEST(Progress, CancellingBeforeKeyDerivationSkipsArgon2) {
  const fs::path src = fresh_dir("cancelkdf");
  write_file(src / "a.bin", "x");
  const fs::path arc = fresh_dir("cancelkdfa") / "a.vanta";
  ASSERT_TRUE(Archive(fast_enc()).pack(src, arc));

  ReadOptions options;
  options.password = "correct horse";
  options.on_progress = [](const Progress& progress) {
    return progress.stage != ProgressStage::DerivingKeys;
  };
  const auto verified = Archive::verify(arc, options);
  ASSERT_FALSE(verified);
  EXPECT_EQ(verified.error().code, ErrorCode::Cancelled);
}
