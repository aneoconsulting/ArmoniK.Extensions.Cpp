#include "Platform.h"
#include <armonik/sdk/common/ArmoniKSdkException.h>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <filesystem>
#include <random>
#include <windows.h>
#else
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace ArmoniK {
namespace Sdk {
namespace DynamicWorker {
namespace Platform {

using ArmoniK::Sdk::Common::ArmoniKSdkException;

#ifndef _WIN32

const char *const kSharedLibrarySuffix = ".so";

bool IsSeparator(char c) { return c == '/'; }

std::string InvalidComponentReason(const std::string &) { return ""; }

std::string MakePrivateDirectory(const std::string &prefix, const std::string &hint) {
  // mkdtemp replaces the trailing XXXXXX with random characters and creates the directory with mode 0700, so no other
  // user can guess its name, create it first, or write in it
  const std::string tmpl = prefix + "XXXXXX";
  std::vector<char> name(tmpl.begin(), tmpl.end());
  name.push_back('\0');
  if (::mkdtemp(name.data()) == nullptr) {
    throw ArmoniKSdkException("Failed to create directory " + tmpl + ": " + std::strerror(errno) + hint);
  }
  return name.data();
}

NewFile::NewFile(const std::string &path)
    : path_(path), handle_(nullptr),
      fd_(::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600)) {
  if (fd_ < 0) {
    already_exists_ = errno == EEXIST;
    error_ = std::strerror(errno);
  }
}

NewFile::~NewFile() {
  if (fd_ >= 0) {
    ::close(fd_);
  }
}

bool NewFile::is_open() const { return fd_ >= 0; }

void NewFile::Write(const unsigned char *data, std::size_t size) {
  while (size > 0) {
    const ssize_t written = ::write(fd_, data, size);
    if (written < 0) {
      if (errno == EINTR) {
        continue;
      }
      throw ArmoniKSdkException("Failed to write " + path_ + ": " + std::strerror(errno));
    }
    data += written;
    size -= static_cast<std::size_t>(written);
  }
}

void NewFile::Close() {
  const int fd = fd_;
  fd_ = -1;
  if (::close(fd) != 0) {
    throw ArmoniKSdkException("Failed to write " + path_ + ": " + std::strerror(errno));
  }
}

void *OpenLibrary(const char *filename) {
#ifdef LM_ID_NEWLM
  auto constexpr openmode = LM_ID_BASE;
  void *handle = dlmopen(openmode, filename, RTLD_NOW | RTLD_LOCAL);
#else
  void *handle = dlopen(filename, RTLD_NOW | RTLD_LOCAL);
#endif
  if (!handle) {
    throw ArmoniKSdkException(std::string("Could not dlopen ") + filename + " : " + dlerror());
  }
  return handle;
}

std::string CloseLibrary(void *handle) {
  if (dlclose(handle) == 0) {
    return "";
  }
  const char *error = dlerror();
  return error ? error : "unknown error";
}

void *FindSymbol(void *handle, const char *symbol_name) { return dlsym(handle, symbol_name); }

#else // _WIN32

namespace {
std::string LastErrorMessage(DWORD error = ::GetLastError()) {
  return std::system_category().message(static_cast<int>(error));
}
} // namespace

const char *const kSharedLibrarySuffix = ".dll";

bool IsSeparator(char c) { return c == '/' || c == '\\'; }

std::string InvalidComponentReason(const std::string &component) {
  if (component.find(':') != std::string::npos) {
    return "contains ':', which names a drive or an alternate data stream on Windows";
  }
  if (!component.empty() && component != "." && (component.back() == '.' || component.back() == ' ')) {
    return "ends with '.' or ' ', which Windows strips";
  }
  return "";
}

std::string MakePrivateDirectory(const std::string &prefix, const std::string &hint) {
  // Equivalent of mkdtemp: create_directory reports whether it created the directory, so a name taken by another
  // process is never reused, only drawn again. MSVC's random_device is a cryptographic generator
  std::random_device random;
  for (int attempt = 0; attempt < 100; ++attempt) {
    std::string path = prefix;
    for (int i = 0; i < 16; ++i) {
      path += "0123456789abcdef"[random() & 0xF]; // Lowercase: Windows file names are case-insensitive
    }
    std::error_code error;
    if (std::filesystem::create_directory(path, error)) {
      return path;
    }
    if (error && error != std::errc::file_exists) {
      throw ArmoniKSdkException("Failed to create directory " + prefix + "XXXXXX: " + error.message() + hint);
    }
  }
  throw ArmoniKSdkException("Failed to create directory " + prefix + "XXXXXX: every name drawn is taken" + hint);
}

NewFile::NewFile(const std::string &path) : path_(path), handle_(INVALID_HANDLE_VALUE), fd_(-1) {
  // CREATE_NEW fails on any existing name, a link included, as O_EXCL | O_NOFOLLOW: an entry that appears twice, or a
  // link planted by an earlier entry, is refused. FILE_FLAG_OPEN_REPARSE_POINT never follows a reparse point
  handle_ = ::CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                          FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (handle_ == INVALID_HANDLE_VALUE) {
    const DWORD error = ::GetLastError();
    already_exists_ = error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS;
    error_ = LastErrorMessage(error);
  }
}

NewFile::~NewFile() {
  if (handle_ != INVALID_HANDLE_VALUE) {
    ::CloseHandle(handle_);
  }
}

bool NewFile::is_open() const { return handle_ != INVALID_HANDLE_VALUE; }

void NewFile::Write(const unsigned char *data, std::size_t size) {
  while (size > 0) {
    const DWORD chunk = size > (std::size_t(1) << 30) ? DWORD(1) << 30 : static_cast<DWORD>(size);
    DWORD written = 0;
    if (!::WriteFile(handle_, data, chunk, &written, nullptr) || written == 0) {
      throw ArmoniKSdkException("Failed to write " + path_ + ": " + LastErrorMessage());
    }
    data += written;
    size -= written;
  }
}

void NewFile::Close() {
  HANDLE handle = handle_;
  handle_ = INVALID_HANDLE_VALUE;
  if (!::CloseHandle(handle)) {
    throw ArmoniKSdkException("Failed to write " + path_ + ": " + LastErrorMessage());
  }
}

void *OpenLibrary(const char *filename) {
  // Windows always resolves the imports of a DLL at load time (RTLD_NOW), and its symbols are only reachable through
  // its handle (RTLD_LOCAL). The dependencies of the DLL are searched in its own directory (as $ORIGIN would on Linux),
  // then in the directory of the executable and System32, never in the current directory or PATH, where a DLL could
  // be planted. LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR requires a full path
  std::string path = filename;
  DWORD flags = LOAD_LIBRARY_SEARCH_DEFAULT_DIRS;
  if (path.find_first_of("/\\") != std::string::npos) {
    std::error_code error;
    path = std::filesystem::absolute(path, error).string();
    if (error) {
      throw ArmoniKSdkException(std::string("Could not load ") + filename + " : " + error.message());
    }
    flags |= LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR;
  }
  HMODULE module = ::LoadLibraryExA(path.c_str(), nullptr, flags);
  if (!module) {
    // ERROR_MOD_NOT_FOUND is also the error of a missing dependency of the DLL
    throw ArmoniKSdkException(std::string("Could not load ") + filename + " : " + LastErrorMessage());
  }
  return module;
}

std::string CloseLibrary(void *handle) { return ::FreeLibrary(static_cast<HMODULE>(handle)) ? "" : LastErrorMessage(); }

void *FindSymbol(void *handle, const char *symbol_name) {
  return reinterpret_cast<void *>(::GetProcAddress(static_cast<HMODULE>(handle), symbol_name));
}

#endif // _WIN32

} // namespace Platform
} // namespace DynamicWorker
} // namespace Sdk
} // namespace ArmoniK
