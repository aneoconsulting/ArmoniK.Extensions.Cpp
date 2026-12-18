#include "LibraryInstaller.h"
#include "Platform.h"
#include <armonik/sdk/common/ArmoniKSdkException.h>
#include <armonik/sdk/common/DynamicLibrary.h>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <system_error>
#include <utility>

namespace ArmoniK {
namespace Sdk {
namespace DynamicWorker {

using ArmoniK::Sdk::Common::ArmoniKSdkException;
using ArmoniK::Sdk::Common::DynamicLibrary;

namespace fs = std::filesystem;
using Platform::FsPath;

namespace {
/**
 * @brief Removes a file or a directory tree, best effort. Links are removed, not followed
 */
void RemoveTree(const std::string &path) noexcept {
  try {
    std::error_code error;
    fs::remove_all(FsPath(path), error);
  } catch (...) {
  }
}

bool Exists(const std::string &path) {
  std::error_code error;
  return fs::exists(FsPath(path), error);
}

/**
 * @return Empty on success, else the error message
 */
std::string Rename(const std::string &from, const std::string &to) {
  std::error_code error;
  fs::rename(FsPath(from), FsPath(to), error);
  return error ? error.message() : "";
}
} // namespace

std::uint64_t ParseMaxExtractedSize(const std::string &value_mib) {
  if (value_mib.empty()) {
    return ZipLimits().max_extracted_size;
  }
  constexpr std::uint64_t kMiB = std::uint64_t(1) << 20;
  std::uint64_t mib = 0;
  for (const char c : value_mib) {
    if (c < '0' || c > '9' || mib > (std::numeric_limits<std::uint64_t>::max() / kMiB - (c - '0')) / 10) {
      mib = 0;
      break;
    }
    mib = mib * 10 + static_cast<std::uint64_t>(c - '0');
  }
  if (mib == 0) {
    throw ArmoniKSdkException("Invalid Worker__MaxLibraryExtractionSizeMB '" + value_mib +
                              "': a positive whole number of MiB is expected");
  }
  return mib * kMiB;
}

LibraryInstaller::LibraryInstaller(std::string base_directory, ZipLimits limits)
    : base_directory_(std::move(base_directory)), limits_(limits) {}

LibraryInstaller::~LibraryInstaller() {
  if (!directory_.empty()) {
    RemoveTree(directory_);
  }
}

LibraryInstaller::Installed LibraryInstaller::Install(const std::string &blob_id, const std::string &library_path,
                                                      const char *data, std::size_t size) {
  // The blob id names a file: on Windows, it must also be a valid file name there, without '\\' or ':' for instance
  if (blob_id.empty() || blob_id == "." || blob_id == ".." || blob_id.find('/') != std::string::npos ||
      !Platform::InvalidComponentReason(blob_id).empty()) {
    throw ArmoniKSdkException("Invalid library blob id '" + blob_id + "'");
  }

  EnsureDirectory();
  if (IsZipArchive(data, size)) {
    return InstallArchive(blob_id, library_path, data, size);
  }
  return InstallRaw(blob_id, data, size);
}

void LibraryInstaller::EnsureDirectory() {
  // Private directory of this worker process, with a random name. No other user can guess its name, create it first,
  // or write in it (on Linux; on Windows, the worker runs in its own container): see Platform::MakePrivateDirectory
  if (directory_.empty()) {
    const std::string hint = ". Set Worker__LibraryDirectory to a writable directory";
    std::string prefix = base_directory_ + "/armonik-libs-";
    if (base_directory_.empty()) {
#ifdef _WIN32
      std::error_code error;
      const fs::path temp = fs::temp_directory_path(error);
      if (error) {
        throw ArmoniKSdkException("Failed to find the temporary directory: " + error.message() + hint);
      }
      prefix = (temp / "armonik-libs-").u8string();
#else
      // Not fs::temp_directory_path: libstdc++ also reads TMP, TEMP and TEMPDIR, and fails on an empty TMPDIR
      const char *tmpdir = std::getenv("TMPDIR");
      prefix = std::string(tmpdir && *tmpdir ? tmpdir : "/tmp") + "/armonik-libs-";
#endif
    }
    directory_ = Platform::MakePrivateDirectory(prefix, hint);
  }
}

LibraryInstaller::Installed LibraryInstaller::InstallArchive(const std::string &blob_id,
                                                             const std::string &library_path, const char *data,
                                                             std::size_t size) {
  const std::string key = DynamicLibrary::KeyLibraryPath;
  if (library_path.empty()) {
    throw ArmoniKSdkException("Library blob '" + blob_id + "' is a zip archive: set the '" + key +
                              "' task option to the path of the library inside it");
  }
  std::string relative;
  try {
    relative = NormalizeArchivePath(library_path);
  } catch (const ArmoniKSdkException &e) {
    throw ArmoniKSdkException("Invalid '" + key + "' task option for library archive '" + blob_id + "': " + e.what());
  }
  if (relative.empty()) {
    throw ArmoniKSdkException("Invalid '" + key + "' task option for library archive '" + blob_id + "': '" +
                              library_path + "' names no file");
  }

  // The data of a result never changes, so an archive already extracted is reused. Extracting it again would also
  // change the files under a library that may still be loaded.
  const std::string archive_directory = directory_ + "/lib-" + blob_id;
  bool installed = false;
  if (!Exists(archive_directory)) {
    // Extract to a temporary directory, then rename it, so the archive directory is either absent or complete
    const std::string tmp_directory = Platform::MakePrivateDirectory(archive_directory + ".tmp-");
    try {
      ExtractZipArchive(data, size, tmp_directory, limits_);
    } catch (...) {
      RemoveTree(tmp_directory);
      throw;
    }
    const std::string error = Rename(tmp_directory, archive_directory);
    if (!error.empty()) {
      RemoveTree(tmp_directory);
      throw ArmoniKSdkException("Failed to install library archive to " + archive_directory + ": " + error);
    }
    installed = true;
  }

  const std::string path = archive_directory + "/" + relative;
  std::error_code error;
  if (!fs::is_regular_file(FsPath(path), error)) {
    throw ArmoniKSdkException("Library '" + library_path + "' not found in library archive '" + blob_id + "'");
  }
  return {path, installed};
}

LibraryInstaller::Installed LibraryInstaller::InstallRaw(const std::string &blob_id, const char *data,
                                                         std::size_t size) {
  // The data of a result never changes, so a library already written is reused. Rewriting it would also change the
  // file under a library that may still be loaded.
  const std::string path = directory_ + "/lib-" + blob_id + Platform::kSharedLibrarySuffix;
  if (Exists(path)) {
    return {path, false};
  }

  // Write to a temporary file, then rename it, so the library file is either absent or complete
  const std::string tmp_path = path + ".tmp";
  {
    std::ofstream out(FsPath(tmp_path), std::ios::binary | std::ios::trunc);
    out.write(data, static_cast<std::streamsize>(size));
    out.close();
    if (!out) {
      RemoveTree(tmp_path);
      throw ArmoniKSdkException("Failed to write library to " + tmp_path);
    }
  }
  const std::string error = Rename(tmp_path, path);
  if (!error.empty()) {
    RemoveTree(tmp_path);
    throw ArmoniKSdkException("Failed to install library to " + path + ": " + error);
  }
  return {path, true};
}

} // namespace DynamicWorker
} // namespace Sdk
} // namespace ArmoniK
