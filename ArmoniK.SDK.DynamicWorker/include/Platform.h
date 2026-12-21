#pragma once

#include <cstddef>
#include <string>

// Operations of the DynamicWorker that differ between Linux and Windows. Paths are UTF-8: on Windows, the manifest
// makes UTF-8 the active code page. Does not include <windows.h>, whose macros would rename members of other classes.

namespace ArmoniK {
namespace Sdk {
namespace DynamicWorker {
namespace Platform {

/** @brief ".so" on Linux, ".dll" on Windows */
extern const char *const kSharedLibrarySuffix;

/** @brief '/' on Linux, '/' or '\' on Windows */
bool IsSeparator(char c);

/**
 * @brief Why a path component is not a safe file name: empty if it is. Always empty on Linux. On Windows, refuses ':'
 * (drive or alternate data stream) and a trailing '.' or ' ', which Windows strips (".. " would name "..")
 */
std::string InvalidComponentReason(const std::string &component);

/**
 * @brief Creates a directory named prefix + random suffix, mode 0700 on Linux (mkdtemp)
 * @throws ArmoniKSdkException on error, with hint appended to the message
 */
std::string MakePrivateDirectory(const std::string &prefix, const std::string &hint = "");

/** @brief File that must not exist yet, links not followed: open(O_EXCL | O_NOFOLLOW), or CreateFileA(CREATE_NEW) */
class NewFile {
public:
  explicit NewFile(const std::string &path);
  NewFile(const NewFile &) = delete;
  NewFile &operator=(const NewFile &) = delete;
  ~NewFile();

  bool is_open() const;
  bool already_exists() const { return already_exists_; }
  const std::string &error() const { return error_; }

  /** @throws ArmoniKSdkException on error */
  void Write(const unsigned char *data, std::size_t size);
  /** @throws ArmoniKSdkException on error, which a failed write may only report here */
  void Close();

private:
  std::string path_;
  void *handle_; // HANDLE on Windows
  int fd_;       // File descriptor on Linux
  bool already_exists_ = false;
  std::string error_;
};

/** @brief dlopen(RTLD_NOW | RTLD_LOCAL), or LoadLibraryExA. @throws ArmoniKSdkException on error */
void *OpenLibrary(const char *filename);

/** @return Empty on success, else the error message */
std::string CloseLibrary(void *handle);

/** @return nullptr if the library has no such symbol */
void *FindSymbol(void *handle, const char *symbol_name);

} // namespace Platform
} // namespace DynamicWorker
} // namespace Sdk
} // namespace ArmoniK
