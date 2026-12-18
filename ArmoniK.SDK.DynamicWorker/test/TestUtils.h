#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace TestUtils {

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

/**
 * @brief Builds a zip archive as a Unix zip tool would: local headers, central directory, end record
 */
std::string BuildZip(const std::vector<TestEntry> &entries, std::uint16_t entry_count_override = 0);

std::string ReadFile(const std::string &path);

/**
 * @brief Writes a whole file, replacing it if it exists
 * @return true on success
 */
bool WriteFile(const std::string &path, const std::string &content);

void RemoveTree(const std::string &path);

/**
 * @brief Creates a fresh private directory under std::filesystem::temp_directory_path()
 */
std::string MakeTempDir(const std::string &prefix);

/**
 * @brief Lists the names in a directory, without "." and ".."
 */
std::vector<std::string> ListDir(const std::string &path);

/**
 * @brief Whether a file of any kind exists at a path. A link is not followed
 */
bool Exists(const std::string &path);

} // namespace TestUtils
