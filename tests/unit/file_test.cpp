#include "vanta/io/file.hpp"

#include <gtest/gtest.h>

#include <array>
#include <filesystem>

using namespace vanta;
namespace fs = std::filesystem;

TEST(File, RoundTrip) {
  const fs::path p = fs::temp_directory_path() / "vanta_file_test.bin";
  const std::array<std::byte, 4> data{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}};
  {
    auto f = io::File::open(p, io::OpenMode::WriteTruncate);
    ASSERT_TRUE(f.has_value());
    ASSERT_TRUE(f->write(data).has_value());
  }
  auto f = io::File::open(p, io::OpenMode::Read);
  ASSERT_TRUE(f.has_value());
  EXPECT_EQ(*f->size(), 4u);
  std::array<std::byte, 8> buf{};
  auto n = f->read(buf);
  ASSERT_TRUE(n.has_value());
  EXPECT_EQ(*n, 4u);
  EXPECT_EQ(buf[3], std::byte{4});
  EXPECT_EQ(*f->read(buf), 0u);
  *f = io::File{};  // o Windows não apaga um arquivo aberto
  fs::remove(p);
}

TEST(File, OpenMissingFails) {
  auto f = io::File::open("/nonexistent/dir/x", io::OpenMode::Read);
  ASSERT_FALSE(f.has_value());
  EXPECT_EQ(f.error().code, ErrorCode::Io);
}

TEST(File, OperationsOnClosedFileFail) {
  io::File f;
  std::array<std::byte, 1> b{};
  EXPECT_FALSE(f.read(b).has_value());
}

// Offsets de 32 bits quebrariam acima de 4 GiB. Um arquivo esparso testa isso sem ocupar disco de
// verdade: o sistema de arquivos só guarda os trechos que foram escritos.
TEST(File, OffsetsAbove4GiB) {
  const fs::path p = fs::temp_directory_path() / "vanta_file_test_sparse.bin";
  constexpr std::uint64_t kOffset = 5ull * 1024 * 1024 * 1024;
  {
    auto f = io::File::open(p, io::OpenMode::WriteTruncate);
    ASSERT_TRUE(f.has_value());
  }
  fs::resize_file(p, kOffset + 2);

  auto f = io::File::open(p, io::OpenMode::Read);
  ASSERT_TRUE(f.has_value());
  EXPECT_EQ(*f->size(), kOffset + 2);

  ASSERT_TRUE(f->seek(kOffset).has_value());
  std::array<std::byte, 4> buffer{};
  EXPECT_EQ(*f->read(buffer), 2u);  // só restam 2 bytes depois do offset
  *f = io::File{};                  // o Windows não apaga um arquivo aberto
  fs::remove(p);
}
