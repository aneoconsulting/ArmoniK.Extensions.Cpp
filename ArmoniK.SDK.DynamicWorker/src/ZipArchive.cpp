#include "ZipArchive.h"
#include "Platform.h"
#include <armonik/sdk/common/ArmoniKSdkException.h>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>
#include <zlib.h>

namespace ArmoniK {
namespace Sdk {
namespace DynamicWorker {

namespace {

using ArmoniK::Sdk::Common::ArmoniKSdkException;

// Signatures and fixed sizes of the zip records (APPNOTE.TXT, sections 4.3.7, 4.3.12 and 4.3.16)
constexpr std::uint32_t kLocalHeaderSignature = 0x04034b50;
constexpr std::uint32_t kCentralHeaderSignature = 0x02014b50;
constexpr std::uint32_t kEndOfCentralDirectorySignature = 0x06054b50;
constexpr std::size_t kLocalHeaderSize = 30;
constexpr std::size_t kCentralHeaderSize = 46;
constexpr std::size_t kEndOfCentralDirectorySize = 22;
constexpr std::size_t kMaxCommentSize = 0xFFFF;

constexpr std::uint16_t kFlagEncrypted = 0x0001;
constexpr std::uint16_t kMethodStored = 0;
constexpr std::uint16_t kMethodDeflate = 8;
constexpr std::uint8_t kHostUnix = 3;

// File types of a Unix mode, as stored in the external attributes. Spelled out rather than taken from <sys/stat.h>,
// which Windows does not have in full (no S_IFLNK): the archive holds Unix values whatever system reads it
constexpr std::uint32_t kUnixTypeMask = 0170000;
constexpr std::uint32_t kUnixSymbolicLink = 0120000;
constexpr std::uint32_t kUnixRegular = 0100000;
constexpr std::uint32_t kUnixDirectory = 0040000;

[[noreturn]] void Fail(const std::string &message) { throw ArmoniKSdkException("Invalid library archive: " + message); }

std::uint16_t Read16(const unsigned char *p) { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }

std::uint32_t Read32(const unsigned char *p) {
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

/**
 * @brief Whether [offset, offset + length) lies within [0, end), without overflow
 */
bool InRange(std::uint64_t offset, std::uint64_t length, std::uint64_t end) {
  return offset <= end && length <= end - offset;
}

/**
 * @brief Entry of the central directory
 */
struct Entry {
  std::string name;
  bool is_directory;
  std::uint16_t method;
  std::uint32_t crc;
  std::uint32_t compressed_size;
  std::uint32_t uncompressed_size;
  std::uint32_t local_header_offset;
};

/**
 * @brief Ends an inflate stream on scope exit
 */
class Inflater {
public:
  Inflater() {
    std::memset(&stream_, 0, sizeof(stream_));
    // Negative window bits: raw deflate data, as zip stores it, with no zlib header
    if (inflateInit2(&stream_, -MAX_WBITS) != Z_OK) {
      throw ArmoniKSdkException("Failed to initialize zlib");
    }
  }
  Inflater(const Inflater &) = delete;
  Inflater &operator=(const Inflater &) = delete;
  ~Inflater() { inflateEnd(&stream_); }
  z_stream &stream() { return stream_; }

private:
  z_stream stream_;
};

/**
 * @brief Creates a directory, or checks that a directory, not a link to one, already stands there
 */
void MakeDirectory(const std::string &path) {
  const std::filesystem::path native = Platform::FsPath(path);
  std::error_code error;
  if (std::filesystem::create_directory(native, error)) {
    // Mode 0700 on Linux, as the private directory. On Windows, only clears the read-only attribute
    std::filesystem::permissions(native, std::filesystem::perms::owner_all, error);
    if (!error) {
      return;
    }
  } else if (!error && std::filesystem::is_directory(std::filesystem::symlink_status(native, error))) {
    return;
  } else if (!error) {
    error = std::make_error_code(std::errc::file_exists);
  }
  throw ArmoniKSdkException("Failed to create directory " + path + ": " + error.message());
}

/**
 * @brief Creates the directories of a relative path under a root, the last component excluded
 */
void MakeParentDirectories(const std::string &root, const std::string &relative) {
  std::size_t slash = relative.find('/');
  while (slash != std::string::npos) {
    MakeDirectory(root + "/" + relative.substr(0, slash));
    slash = relative.find('/', slash + 1);
  }
}

/**
 * @brief Reads the central directory, checking every bound against the archive size
 */
std::vector<Entry> ReadCentralDirectory(const unsigned char *data, std::size_t size) {
  if (size < kEndOfCentralDirectorySize) {
    Fail("too small to be a zip archive");
  }

  // The end of central directory record is followed by a comment of up to 64 KiB: search backwards for its signature
  const std::size_t lowest =
      size - kEndOfCentralDirectorySize > kMaxCommentSize ? size - kEndOfCentralDirectorySize - kMaxCommentSize : 0;
  std::size_t end_record = size;
  for (std::size_t pos = size - kEndOfCentralDirectorySize + 1; pos-- > lowest;) {
    if (Read32(data + pos) == kEndOfCentralDirectorySignature &&
        InRange(pos + kEndOfCentralDirectorySize, Read16(data + pos + 20), size)) {
      end_record = pos;
      break;
    }
  }
  if (end_record == size) {
    Fail("end of central directory not found");
  }

  const unsigned char *eocd = data + end_record;
  const std::uint16_t disk = Read16(eocd + 4);
  const std::uint16_t directory_disk = Read16(eocd + 6);
  const std::uint16_t entries_on_disk = Read16(eocd + 8);
  const std::uint16_t entry_count = Read16(eocd + 10);
  const std::uint32_t directory_size = Read32(eocd + 12);
  const std::uint32_t directory_offset = Read32(eocd + 16);

  if (entry_count == 0xFFFF || directory_size == 0xFFFFFFFF || directory_offset == 0xFFFFFFFF) {
    Fail("ZIP64 archives are not supported");
  }
  if (disk != 0 || directory_disk != 0 || entries_on_disk != entry_count) {
    Fail("archives split over several disks are not supported");
  }
  if (!InRange(directory_offset, directory_size, end_record)) {
    Fail("central directory out of bounds");
  }

  std::vector<Entry> entries;
  entries.reserve(entry_count);
  const std::uint64_t directory_end = std::uint64_t(directory_offset) + directory_size;
  std::uint64_t offset = directory_offset;
  for (std::uint16_t i = 0; i < entry_count; ++i) {
    if (!InRange(offset, kCentralHeaderSize, directory_end) || Read32(data + offset) != kCentralHeaderSignature) {
      Fail("corrupt central directory");
    }
    const unsigned char *header = data + offset;
    const std::uint16_t version_made_by = Read16(header + 4);
    const std::uint16_t flags = Read16(header + 8);
    const std::uint16_t name_length = Read16(header + 28);
    const std::uint16_t extra_length = Read16(header + 30);
    const std::uint16_t comment_length = Read16(header + 32);
    const std::uint32_t external_attributes = Read32(header + 38);
    const std::uint64_t record_size = kCentralHeaderSize + std::uint64_t(name_length) + extra_length + comment_length;
    if (!InRange(offset, record_size, directory_end)) {
      Fail("corrupt central directory");
    }

    Entry entry;
    // The name is written as is on Linux. On Windows, it must be UTF-8, whatever the language encoding flag says:
    // NormalizeArchivePath refuses any other name before anything is written
    entry.name.assign(reinterpret_cast<const char *>(header + kCentralHeaderSize), name_length);
    entry.method = Read16(header + 10);
    entry.crc = Read32(header + 16);
    entry.compressed_size = Read32(header + 20);
    entry.uncompressed_size = Read32(header + 24);
    entry.local_header_offset = Read32(header + 42);

    if (flags & kFlagEncrypted) {
      Fail("entry '" + entry.name + "' is encrypted");
    }
    if (entry.method != kMethodStored && entry.method != kMethodDeflate) {
      Fail("entry '" + entry.name + "' uses compression method " + std::to_string(entry.method) +
           ", only stored (0) and deflate (8) are supported");
    }
    // Unix archives keep the file type in the upper half of the external attributes
    if ((version_made_by >> 8) == kHostUnix) {
      const std::uint32_t mode = external_attributes >> 16;
      if ((mode & kUnixTypeMask) == kUnixSymbolicLink) {
        Fail("entry '" + entry.name + "' is a symbolic link");
      }
      if ((mode & kUnixTypeMask) != 0 && (mode & kUnixTypeMask) != kUnixRegular &&
          (mode & kUnixTypeMask) != kUnixDirectory) {
        Fail("entry '" + entry.name + "' is not a regular file or a directory");
      }
    }
    entry.is_directory = !entry.name.empty() && (entry.name.back() == '/' || entry.name.back() == '\\');
    entries.push_back(std::move(entry));
    offset += record_size;
  }
  return entries;
}

/**
 * @brief Writes the content of a file entry, checking its size and CRC
 */
void ExtractFile(const unsigned char *data, std::size_t size, const Entry &entry, const std::string &path) {
  if (!InRange(entry.local_header_offset, kLocalHeaderSize, size) ||
      Read32(data + entry.local_header_offset) != kLocalHeaderSignature) {
    Fail("corrupt local header for entry '" + entry.name + "'");
  }
  const unsigned char *local = data + entry.local_header_offset;
  const std::uint64_t data_offset =
      std::uint64_t(entry.local_header_offset) + kLocalHeaderSize + Read16(local + 26) + Read16(local + 28);
  if (!InRange(data_offset, entry.compressed_size, size)) {
    Fail("data of entry '" + entry.name + "' out of bounds");
  }
  const unsigned char *compressed = data + data_offset;

  // Exclusive creation refuses an entry that appears twice, and never follows a link planted by an earlier entry
  // (O_EXCL | O_NOFOLLOW on Linux, CREATE_NEW on Windows)
  Platform::NewFile file(path);
  if (!file.is_open()) {
    if (file.already_exists()) {
      Fail("entry '" + entry.name + "' appears twice");
    }
    throw ArmoniKSdkException("Failed to create " + path + ": " + file.error());
  }

  uLong crc = crc32(0L, Z_NULL, 0);
  if (entry.method == kMethodStored) {
    if (entry.compressed_size != entry.uncompressed_size) {
      Fail("stored entry '" + entry.name + "' has different compressed and uncompressed sizes");
    }
    crc = crc32(crc, compressed, entry.compressed_size);
    file.Write(compressed, entry.compressed_size);
  } else {
    Inflater inflater;
    z_stream &stream = inflater.stream();
    // zip sizes are 32-bit, as uInt is on every supported platform
    stream.next_in = const_cast<Bytef *>(compressed);
    stream.avail_in = entry.compressed_size;
    std::vector<unsigned char> buffer(1 << 16);
    std::uint64_t total = 0;
    int status = Z_OK;
    while (status != Z_STREAM_END) {
      stream.next_out = buffer.data();
      stream.avail_out = static_cast<uInt>(buffer.size());
      status = inflate(&stream, Z_NO_FLUSH);
      if (status != Z_OK && status != Z_STREAM_END) {
        Fail("entry '" + entry.name + "' cannot be decompressed" + (stream.msg ? std::string(": ") + stream.msg : ""));
      }
      const std::size_t produced = buffer.size() - stream.avail_out;
      if (status == Z_OK && produced == 0 && stream.avail_in == 0) {
        Fail("entry '" + entry.name + "' is truncated");
      }
      total += produced;
      // Never write more than declared: the declared sizes are what the limits were checked against
      if (total > entry.uncompressed_size) {
        Fail("entry '" + entry.name + "' is larger than declared");
      }
      crc = crc32(crc, buffer.data(), static_cast<uInt>(produced));
      file.Write(buffer.data(), produced);
    }
    if (total != entry.uncompressed_size) {
      Fail("entry '" + entry.name + "' is smaller than declared");
    }
  }
  if (crc != entry.crc) {
    Fail("entry '" + entry.name + "' fails its CRC check");
  }
  file.Close();
}

} // namespace

bool IsZipArchive(const char *data, std::size_t size) {
  if (size < 4) {
    return false;
  }
  const std::uint32_t signature = Read32(reinterpret_cast<const unsigned char *>(data));
  return signature == kLocalHeaderSignature || signature == kEndOfCentralDirectorySignature;
}

std::string NormalizeArchivePath(const std::string &path) {
  if (path.empty()) {
    throw ArmoniKSdkException("Empty path");
  }
  // A drive letter, as in "C:lib" or "C:/lib", makes the path absolute on Windows. UNC and \\?\ paths start with '\\'
  // and are refused as such
  if (path[0] == '/' || path[0] == '\\' || Platform::HasDrivePrefix(path)) {
    throw ArmoniKSdkException("Path '" + path + "' is absolute, a path relative to the archive root is expected");
  }
  std::string normalized;
  std::size_t start = 0;
  while (start <= path.size()) {
    std::size_t end = path.find_first_of("/\\", start);
    if (end == std::string::npos) {
      end = path.size();
    }
    const std::string component = path.substr(start, end - start);
    if (component == "..") {
      throw ArmoniKSdkException("Path '" + path + "' contains '..'");
    }
    if (component.find('\0') != std::string::npos) {
      throw ArmoniKSdkException("Path '" + path + "' contains a null character");
    }
    // Names that Windows would resolve to another file or to a device. Always valid on Linux
    const std::string reason = Platform::InvalidComponentReason(component);
    if (!reason.empty()) {
      throw ArmoniKSdkException("Path '" + path + "' has a component that " + reason);
    }
    if (!component.empty() && component != ".") {
      if (!normalized.empty()) {
        normalized += '/';
      }
      normalized += component;
    }
    start = end + 1;
  }
  return normalized;
}

void ExtractZipArchive(const char *data, std::size_t size, const std::string &directory, const ZipLimits &limits) {
  const auto *bytes = reinterpret_cast<const unsigned char *>(data);
  const std::vector<Entry> entries = ReadCentralDirectory(bytes, size);

  // Check every name and the total size before writing anything
  std::vector<std::string> paths;
  paths.reserve(entries.size());
  std::uint64_t total = 0;
  for (const auto &entry : entries) {
    std::string relative;
    try {
      relative = NormalizeArchivePath(entry.name);
    } catch (const ArmoniKSdkException &e) {
      Fail(std::string("entry name rejected: ") + e.what());
    }
    if (relative.empty() && !entry.is_directory) {
      Fail("entry '" + entry.name + "' has no file name");
    }
    paths.push_back(std::move(relative));
    total += entry.uncompressed_size;
    if (total > limits.max_extracted_size) {
      Fail("extracted size exceeds the limit of " + std::to_string(limits.max_extracted_size) + " bytes");
    }
  }

  for (std::size_t i = 0; i < entries.size(); ++i) {
    if (paths[i].empty()) {
      continue;
    }
    MakeParentDirectories(directory, paths[i]);
    const std::string path = directory + "/" + paths[i];
    if (entries[i].is_directory) {
      MakeDirectory(path);
    } else {
      ExtractFile(bytes, size, entries[i], path);
    }
  }
}

} // namespace DynamicWorker
} // namespace Sdk
} // namespace ArmoniK
