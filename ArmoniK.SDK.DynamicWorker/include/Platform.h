#pragma once

#include <cstddef>
#include <filesystem>
#include <string>

// The few operations of the DynamicWorker that differ between Linux and Windows and that the C++17 standard library
// does not offer. Paths are UTF-8 strings. This header does not include <windows.h>, whose macros (CreateDirectory,
// DeleteFile...) would rename members of other classes.

namespace ArmoniK {
namespace Sdk {
namespace DynamicWorker {
namespace Platform {

/**
 * @brief Suffix of the file of a raw library blob: ".so" on Linux, ".dll" on Windows
 */
extern const char *const kSharedLibrarySuffix;

/**
 * @brief Whether a character separates path components: '/' on Linux, '/' or '\' on Windows
 */
bool IsSeparator(char c);

/**
 * @brief Tells why a path component cannot be used as a file name on this system
 * @param component Component, without separator
 * @return Empty if the component is valid. Always empty on Linux, where any bytes make a file name. On Windows, a
 *         reason for a component that is not valid UTF-8, holds ':' (drive or alternate data stream) or a character
 *         Windows refuses, ends with '.' or ' ' (Windows strips them, so "..." or ".. " would name ".."), or is a
 *         reserved device name (CON, NUL, COM1...)
 */
std::string InvalidComponentReason(const std::string &component);

/**
 * @brief Whether a path starts with a drive letter, as in "C:" or "C:\". Always false on Linux
 */
bool HasDrivePrefix(const std::string &path);

/**
 * @brief Converts a UTF-8 path for std::filesystem and the file functions of the system
 * @throws ArmoniKSdkException if the path cannot be converted (invalid UTF-8 on Windows)
 * @note On Linux, the bytes are kept as is. On Windows, an absolute path in the extended-length form \\?\, which the
 *       Win32 file functions need beyond MAX_PATH (260 characters)
 */
std::filesystem::path FsPath(const std::string &path);

/**
 * @brief Creates a directory with a random name, that no other process created first
 * @param prefix Path of the directory without its random suffix
 * @param hint Appended to the error message
 * @return Path of the directory
 * @throws ArmoniKSdkException if the directory cannot be created
 * @note On Linux, mkdtemp creates it with mode 0700. On Windows, it inherits the access rules of its parent: the
 *       worker runs in its own container
 */
std::string MakePrivateDirectory(const std::string &prefix, const std::string &hint = "");

/**
 * @brief File created for writing, closed on destruction
 */
class NewFile {
public:
  /**
   * @brief Creates a file that must not exist yet. A link at the path is not followed
   * @note On Linux, open(O_EXCL | O_NOFOLLOW) with mode 0600. On Windows, CreateFileW(CREATE_NEW), which fails on any
   *       existing name, a link included
   */
  explicit NewFile(const std::string &path);
  NewFile(const NewFile &) = delete;
  NewFile &operator=(const NewFile &) = delete;
  ~NewFile();

  bool is_open() const;

  /**
   * @brief Whether the creation failed because the name exists
   */
  bool already_exists() const { return already_exists_; }

  /**
   * @brief Error message of a failed creation
   */
  const std::string &error() const { return error_; }

  /**
   * @brief Writes data at the end of the file
   * @throws ArmoniKSdkException on error
   */
  void Write(const unsigned char *data, std::size_t size);

  /**
   * @brief Closes the file and reports a failure, which a write error may only show at that point
   * @throws ArmoniKSdkException on error
   */
  void Close();

private:
  std::string path_;
  void *handle_; // HANDLE on Windows
  int fd_;       // File descriptor on Linux
  bool already_exists_ = false;
  std::string error_;
};

/**
 * @brief Loads a shared library: dlopen(RTLD_NOW | RTLD_LOCAL) on Linux, LoadLibraryExW on Windows
 * @return Native handle
 * @throws ArmoniKSdkException on error
 */
void *OpenLibrary(const char *filename);

/**
 * @brief Unloads a shared library
 * @return Empty on success, else the error message
 */
std::string CloseLibrary(void *handle);

/**
 * @brief Address of a symbol of a loaded library, nullptr if it has none
 */
void *FindSymbol(void *handle, const char *symbol_name);

} // namespace Platform
} // namespace DynamicWorker
} // namespace Sdk
} // namespace ArmoniK
