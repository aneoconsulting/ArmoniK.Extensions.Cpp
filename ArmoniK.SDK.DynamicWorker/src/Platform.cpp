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

namespace {
std::filesystem::path FromUtf8(const std::string &path) {
  try {
    // On Linux, the bytes are kept as is. On Windows, converted to UTF-16, which fails on invalid UTF-8
    return std::filesystem::u8path(path);
  } catch (const std::exception &) {
    throw ArmoniKSdkException("Path '" + path + "' is not valid UTF-8");
  }
}
} // namespace

#ifndef _WIN32

const char *const kSharedLibrarySuffix = ".so";

bool IsSeparator(char c) { return c == '/'; }

std::string InvalidComponentReason(const std::string &) { return ""; }

bool HasDrivePrefix(const std::string &) { return false; }

std::filesystem::path FsPath(const std::string &path) { return FromUtf8(path); }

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

/**
 * @brief Extended-length form of a full path: \\?\C:\... or \\?\UNC\server\share\...
 */
std::wstring Extended(const std::wstring &full) {
  if (full.compare(0, 4, L"\\\\?\\") == 0 || full.compare(0, 4, L"\\\\.\\") == 0) {
    return full;
  }
  return full.compare(0, 2, L"\\\\") == 0 ? L"\\\\?\\UNC\\" + full.substr(2) : L"\\\\?\\" + full;
}

bool IsReservedDeviceName(const std::string &component) {
  // Windows maps these names to devices, with any extension and trailing spaces: "nul.txt" or "CON " name a device
  std::string base = component.substr(0, component.find('.'));
  while (!base.empty() && base.back() == ' ') {
    base.pop_back();
  }
  for (auto &c : base) {
    if (c >= 'a' && c <= 'z') {
      c = static_cast<char>(c - 'a' + 'A');
    }
  }
  for (const char *name : {"CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"}) {
    if (base == name) {
      return true;
    }
  }
  if (base.size() >= 4 && (base.compare(0, 3, "COM") == 0 || base.compare(0, 3, "LPT") == 0)) {
    const std::string number = base.substr(3);
    // A digit, or the superscript digits 1, 2 and 3 in UTF-8
    return (number.size() == 1 && number[0] >= '0' && number[0] <= '9') || number == "\xC2\xB9" ||
           number == "\xC2\xB2" || number == "\xC2\xB3";
  }
  return false;
}
} // namespace

const char *const kSharedLibrarySuffix = ".dll";

bool IsSeparator(char c) { return c == '/' || c == '\\'; }

std::string InvalidComponentReason(const std::string &component) {
  if (component.empty() || component == "." || component == "..") {
    return "";
  }
  if (::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, component.data(), static_cast<int>(component.size()),
                            nullptr, 0) <= 0) {
    return "is not valid UTF-8";
  }
  for (const char c : component) {
    if (c == ':') {
      return "contains ':', which names a drive or an alternate data stream on Windows";
    }
    if (static_cast<unsigned char>(c) < 0x20 || std::string("<>\"/\\|?*").find(c) != std::string::npos) {
      return "contains a character Windows refuses in file names";
    }
  }
  if (component.back() == '.' || component.back() == ' ') {
    return "ends with '.' or ' ', which Windows strips";
  }
  if (IsReservedDeviceName(component)) {
    return "is a reserved device name on Windows";
  }
  return "";
}

bool HasDrivePrefix(const std::string &path) {
  return path.size() >= 2 && ((path[0] >= 'a' && path[0] <= 'z') || (path[0] >= 'A' && path[0] <= 'Z')) &&
         path[1] == ':';
}

std::filesystem::path FsPath(const std::string &path) {
  const std::filesystem::path converted = FromUtf8(path);
  if (converted.empty()) {
    return converted;
  }
  // \\?\ turns off the normalization of the path, and with it the MAX_PATH limit: the path must be full, with '\'
  // separators and no "." or ".." component, which std::filesystem::absolute (GetFullPathNameW) gives
  std::error_code error;
  const std::filesystem::path full = std::filesystem::absolute(converted, error);
  if (error) {
    throw ArmoniKSdkException("Failed to resolve path '" + path + "': " + error.message());
  }
  return Extended(full.native());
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
    if (std::filesystem::create_directory(FsPath(path), error)) {
      return path;
    }
    if (error && error != std::errc::file_exists) {
      throw ArmoniKSdkException("Failed to create directory " + prefix + "XXXXXX: " + error.message() + hint);
    }
  }
  throw ArmoniKSdkException("Failed to create directory " + prefix + "XXXXXX: every name drawn is taken" + hint);
}

NewFile::NewFile(const std::string &path) : path_(path), handle_(INVALID_HANDLE_VALUE), fd_(-1) {
  std::wstring native;
  try {
    native = FsPath(path).native();
  } catch (const ArmoniKSdkException &e) {
    error_ = e.what();
    return;
  }
  // CREATE_NEW fails on any existing name, a symbolic link or a junction included, dangling or not: an entry that
  // appears twice, or a link planted by an earlier entry, is refused as with O_EXCL | O_NOFOLLOW.
  // FILE_FLAG_OPEN_REPARSE_POINT makes sure no reparse point at the final component is ever followed.
  handle_ = ::CreateFileW(native.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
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
  // its handle (RTLD_LOCAL)
  std::wstring path = FromUtf8(filename).native();
  const bool has_directory = path.find_first_of(L"/\\") != std::wstring::npos;

  // The dependencies of the DLL are searched in its own directory (as $ORIGIN would on Linux), then in the directory
  // of the executable and System32: never in the current directory or PATH, where a DLL could be planted. As with
  // dlopen, a name without directory is searched (here in the directory of the executable and System32), and a path
  // with a directory is loaded from there. LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR requires a full path.
  DWORD flags = LOAD_LIBRARY_SEARCH_DEFAULT_DIRS;
  if (has_directory) {
    std::error_code error;
    path = std::filesystem::absolute(path, error).native();
    if (error) {
      throw ArmoniKSdkException(std::string("Could not load ") + filename + " : " + error.message());
    }
    flags |= LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR;
  }

  // LoadLibrary appends ".dll" to a name without extension, dlopen does not: a trailing '.' tells LoadLibrary that the
  // name has no extension, so the path given is the file loaded. Added after std::filesystem::absolute, whose
  // GetFullPathNameW strips trailing periods. The loader itself handles the '.', so it stays in the \\?\ form
  const std::size_t name_start = path.find_last_of(L'\\');
  if (path.find(L'.', name_start == std::wstring::npos ? 0 : name_start + 1) == std::wstring::npos) {
    path += L'.';
  }
  // Beyond MAX_PATH, only the extended-length form can name the file
  if (has_directory && path.size() >= MAX_PATH) {
    path = Extended(path);
  }

  // No error dialog box for a missing or broken file: the error is reported to the caller
  DWORD previous_mode = 0;
  const BOOL mode_set = ::SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &previous_mode);
  HMODULE module = ::LoadLibraryExW(path.c_str(), nullptr, flags);
  const DWORD error = ::GetLastError();
  if (mode_set) {
    ::SetThreadErrorMode(previous_mode, nullptr);
  }
  if (!module) {
    // ERROR_MOD_NOT_FOUND is also the error of a missing dependency of the DLL
    throw ArmoniKSdkException(std::string("Could not load ") + filename + " : " + LastErrorMessage(error));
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
