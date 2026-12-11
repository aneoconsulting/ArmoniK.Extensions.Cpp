#include "ZipArchive.h"
#include <armonik/sdk/common/ArmoniKSdkException.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <gtest/gtest.h>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>
#include <zlib.h>

using ArmoniK::Sdk::Common::ArmoniKSdkException;
using ArmoniK::Sdk::DynamicWorker::ExtractZipArchive;
using ArmoniK::Sdk::DynamicWorker::IsZipArchive;
using ArmoniK::Sdk::DynamicWorker::NormalizeArchivePath;
using ArmoniK::Sdk::DynamicWorker::ZipLimits;

namespace {

/**
 * @brief Entry of a test archive. The defaults describe a regular file; the overrides corrupt the archive
 */
struct TestEntry {
  TestEntry(std::string name, std::string content, bool deflate = true, std::uint32_t unix_mode = 0100644)
      : name(std::move(name)), content(std::move(content)), deflate(deflate), unix_mode(unix_mode) {}
  std::string name;
  std::string content;
  bool deflate;
  std::uint32_t unix_mode;
  std::uint16_t flags = 0;
  bool corrupt_crc = false;
  bool understate_size = false;
};

void Put16(std::string &out, std::uint16_t v) {
  out += static_cast<char>(v & 0xFF);
  out += static_cast<char>(v >> 8);
}

void Put32(std::string &out, std::uint32_t v) {
  Put16(out, static_cast<std::uint16_t>(v & 0xFFFF));
  Put16(out, static_cast<std::uint16_t>(v >> 16));
}

std::string RawDeflate(const std::string &content) {
  z_stream stream{};
  EXPECT_EQ(deflateInit2(&stream, Z_BEST_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY), Z_OK);
  std::string out(deflateBound(&stream, content.size()), '\0');
  stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(content.data()));
  stream.avail_in = static_cast<uInt>(content.size());
  stream.next_out = reinterpret_cast<Bytef *>(&out[0]);
  stream.avail_out = static_cast<uInt>(out.size());
  EXPECT_EQ(deflate(&stream, Z_FINISH), Z_STREAM_END);
  out.resize(stream.total_out);
  deflateEnd(&stream);
  return out;
}

/**
 * @brief Builds a zip archive as a Unix zip tool would: local headers, central directory, end record
 */
std::string BuildZip(const std::vector<TestEntry> &entries, std::uint16_t entry_count_override = 0) {
  std::string archive;
  std::string directory;
  for (const auto &e : entries) {
    const std::string data = e.deflate ? RawDeflate(e.content) : e.content;
    std::uint32_t crc =
        crc32(0L, reinterpret_cast<const Bytef *>(e.content.data()), static_cast<uInt>(e.content.size()));
    if (e.corrupt_crc) {
      crc ^= 1;
    }
    const auto usize = static_cast<std::uint32_t>(e.content.size() - (e.understate_size ? 1 : 0));
    const auto csize = static_cast<std::uint32_t>(data.size());
    const auto method = static_cast<std::uint16_t>(e.deflate ? 8 : 0);
    const auto offset = static_cast<std::uint32_t>(archive.size());

    Put32(archive, 0x04034b50);
    Put16(archive, 20);
    Put16(archive, e.flags);
    Put16(archive, method);
    Put32(archive, 0); // time and date
    Put32(archive, crc);
    Put32(archive, csize);
    Put32(archive, usize);
    Put16(archive, static_cast<std::uint16_t>(e.name.size()));
    Put16(archive, 0);
    archive += e.name;
    archive += data;

    Put32(directory, 0x02014b50);
    Put16(directory, (3 << 8) | 20); // made by Unix
    Put16(directory, 20);
    Put16(directory, e.flags);
    Put16(directory, method);
    Put32(directory, 0);
    Put32(directory, crc);
    Put32(directory, csize);
    Put32(directory, usize);
    Put16(directory, static_cast<std::uint16_t>(e.name.size()));
    Put16(directory, 0);
    Put16(directory, 0);
    Put16(directory, 0);
    Put16(directory, 0);
    Put32(directory, e.unix_mode << 16);
    Put32(directory, offset);
    directory += e.name;
  }
  const auto directory_offset = static_cast<std::uint32_t>(archive.size());
  archive += directory;
  const auto count = entry_count_override ? entry_count_override : static_cast<std::uint16_t>(entries.size());
  Put32(archive, 0x06054b50);
  Put16(archive, 0);
  Put16(archive, 0);
  Put16(archive, count);
  Put16(archive, count);
  Put32(archive, static_cast<std::uint32_t>(directory.size()));
  Put32(archive, directory_offset);
  Put16(archive, 0);
  return archive;
}

std::string ReadFile(const std::string &path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

void RemoveTree(const std::string &path) {
  struct stat st{};
  if (::lstat(path.c_str(), &st) != 0) {
    return;
  }
  if (S_ISDIR(st.st_mode)) {
    if (DIR *dir = ::opendir(path.c_str())) {
      while (const dirent *entry = ::readdir(dir)) {
        const std::string name = entry->d_name;
        if (name != "." && name != "..") {
          RemoveTree(path + "/" + name);
        }
      }
      ::closedir(dir);
    }
    ::rmdir(path.c_str());
  } else {
    ::unlink(path.c_str());
  }
}

/**
 * @brief Extracts into a fresh directory, removed after each test
 */
class ZipExtractTest : public ::testing::Test {
protected:
  void SetUp() override {
    const char *tmpdir = std::getenv("TMPDIR");
    std::string tmpl = std::string(tmpdir && *tmpdir ? tmpdir : "/tmp") + "/zip-test-XXXXXX";
    std::vector<char> name(tmpl.begin(), tmpl.end());
    name.push_back('\0');
    ASSERT_NE(::mkdtemp(name.data()), nullptr);
    root = name.data();
    out = root + "/out";
    ASSERT_EQ(::mkdir(out.c_str(), 0700), 0);
  }
  void TearDown() override { RemoveTree(root); }

  void Extract(const std::string &archive, const ZipLimits &limits = ZipLimits()) {
    ExtractZipArchive(archive.data(), archive.size(), out, limits);
  }

  void ExpectRejected(const std::string &archive, const std::string &message_part) {
    try {
      Extract(archive);
      FAIL() << "archive accepted, expected an error containing '" << message_part << "'";
    } catch (const ArmoniKSdkException &e) {
      EXPECT_NE(std::string(e.what()).find(message_part), std::string::npos) << e.what();
    }
  }

  bool Exists(const std::string &relative) const {
    struct stat st{};
    return ::lstat((out + "/" + relative).c_str(), &st) == 0;
  }

  std::string root;
  std::string out;
};

} // namespace

TEST(ZipArchive, DetectsZipSignature) {
  const std::string zip = BuildZip({{"a", "x"}});
  EXPECT_TRUE(IsZipArchive(zip.data(), zip.size()));
  const std::string elf = "\x7f"
                          "ELF\x02\x01\x01";
  EXPECT_FALSE(IsZipArchive(elf.data(), elf.size()));
  EXPECT_FALSE(IsZipArchive("PK", 2));
}

TEST(ZipArchive, NormalizesRelativePaths) {
  EXPECT_EQ(NormalizeArchivePath("lib/libfoo.so"), "lib/libfoo.so");
  EXPECT_EQ(NormalizeArchivePath("./lib//libfoo.so"), "lib/libfoo.so");
  EXPECT_EQ(NormalizeArchivePath("lib\\libfoo.so"), "lib/libfoo.so");
  EXPECT_EQ(NormalizeArchivePath("dir/"), "dir");
}

TEST(ZipArchive, RejectsPathsOutsideTheArchive) {
  EXPECT_THROW(NormalizeArchivePath(""), ArmoniKSdkException);
  EXPECT_THROW(NormalizeArchivePath("/etc/passwd"), ArmoniKSdkException);
  EXPECT_THROW(NormalizeArchivePath("\\lib.so"), ArmoniKSdkException);
  EXPECT_THROW(NormalizeArchivePath("../lib.so"), ArmoniKSdkException);
  EXPECT_THROW(NormalizeArchivePath("lib/../../lib.so"), ArmoniKSdkException);
  EXPECT_THROW(NormalizeArchivePath("lib\\..\\lib.so"), ArmoniKSdkException);
}

TEST_F(ZipExtractTest, ExtractsStoredAndDeflatedFilesInSubdirectories) {
  const std::string big(200000, 'z'); // more than one inflate buffer
  TestEntry stored{"lib/libdep.so", "stored content"};
  stored.deflate = false;
  Extract(BuildZip({{"lib/", "", false, 040755}, stored, {"lib/plugins/libmain.so", big}, {"README", ""}}));

  EXPECT_EQ(ReadFile(out + "/lib/libdep.so"), "stored content");
  EXPECT_EQ(ReadFile(out + "/lib/plugins/libmain.so"), big);
  EXPECT_TRUE(Exists("README"));
  EXPECT_EQ(ReadFile(out + "/README"), "");
}

TEST_F(ZipExtractTest, AcceptsBackslashSeparators) {
  Extract(BuildZip({{"bin\\libfoo.so", "foo"}}));
  EXPECT_EQ(ReadFile(out + "/bin/libfoo.so"), "foo");
}

TEST_F(ZipExtractTest, RejectsPathTraversal) {
  ExpectRejected(BuildZip({{"../evil.so", "x"}}), "..");
  ExpectRejected(BuildZip({{"/tmp/evil.so", "x"}}), "absolute");
  EXPECT_FALSE(Exists("evil.so"));
}

TEST_F(ZipExtractTest, RejectsSymbolicLinks) {
  TestEntry link{"lib", "/etc"};
  link.deflate = false;
  link.unix_mode = 0120777;
  ExpectRejected(BuildZip({link, {"lib/passwd", "x"}}), "symbolic link");
}

TEST_F(ZipExtractTest, RejectsDuplicateEntries) {
  ExpectRejected(BuildZip({{"lib.so", "first"}, {"lib.so", "second"}}), "appears twice");
}

TEST_F(ZipExtractTest, RejectsCorruptCrc) {
  TestEntry entry{"lib.so", "content"};
  entry.corrupt_crc = true;
  ExpectRejected(BuildZip({entry}), "CRC");
}

TEST_F(ZipExtractTest, RejectsEntryLargerThanDeclared) {
  TestEntry entry{"lib.so", "content larger than declared"};
  entry.understate_size = true;
  ExpectRejected(BuildZip({entry}), "larger than declared");
}

TEST_F(ZipExtractTest, RejectsEncryptedEntries) {
  TestEntry entry{"lib.so", "content"};
  entry.flags = 1;
  ExpectRejected(BuildZip({entry}), "encrypted");
}

TEST_F(ZipExtractTest, RejectsZip64) { ExpectRejected(BuildZip({{"lib.so", "x"}}, 0xFFFF), "ZIP64"); }

TEST_F(ZipExtractTest, RejectsArchivesOverTheSizeLimit) {
  ZipLimits limits;
  limits.max_extracted_size = 10;
  const std::string zip = BuildZip({{"a.so", "123456"}, {"b.so", "123456"}});
  try {
    Extract(zip, limits);
    FAIL() << "archive accepted";
  } catch (const ArmoniKSdkException &e) {
    EXPECT_NE(std::string(e.what()).find("limit"), std::string::npos) << e.what();
  }
  // The limit is checked before anything is written
  EXPECT_FALSE(Exists("a.so"));
}

TEST_F(ZipExtractTest, RejectsTruncatedArchives) {
  const std::string zip = BuildZip({{"lib.so", std::string(1000, 'a')}});
  ExpectRejected(zip.substr(0, zip.size() / 2), "end of central directory");
  ExpectRejected("PK\x03\x04", "too small");
}
