#include "DynamicWorker.h"
#include "ApplicationManager.h"
#include "ZipArchive.h"
#include <armonik/sdk/common/ArmoniKSdkException.h>
#include <armonik/sdk/common/ConventionTask.h>
#include <armonik/sdk/common/Diagnostics.h>
#include <armonik/sdk/common/DynamicLibrary.h>
#include <armonik/sdk/common/TaskOptions.h>
#include <armonik/sdk/common/TaskPayload.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <exception>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace ArmoniK {
namespace Sdk {
namespace DynamicWorker {

DynamicWorker::DynamicWorker(std::unique_ptr<armonik::api::grpc::v1::agent::Agent::Stub> agent,
                             const ArmoniK::Sdk::Common::Configuration &config,
                             const armonik::api::common::logger::Logger &logger)
    : ArmoniKWorker(std::move(agent)), logger(logger.local({{"WorkerName", "DynamicWorker"}})), manager(config, logger),
      library_base_dir_(config.get("Worker__LibraryDirectory")) {
  PreloadLibrary(config);
}

void DynamicWorker::PreloadLibrary(const ArmoniK::Sdk::Common::Configuration &config) {
  ArmoniK::Sdk::Common::DynamicLibrary lib;
  lib.library_path = config.get("Worker__PreloadLibraryPath");
  if (lib.library_path.empty()) {
    return;
  }
  const std::string service_namespace = config.get("Worker__PreloadServiceNamespace");
  const std::string service_name = config.get("Worker__PreloadServiceName");

  logger.info("Preloading library " + lib.library_path + " (service namespace '" + service_namespace +
              "', service name '" + service_name + "')");
  try {
    manager.UseLibrary(lib, service_namespace, service_name);
  } catch (const std::exception &e) {
    logger.warning("Failed to preload library " + lib.library_path +
                   ", it will be loaded by the first task: " + e.what());
  } catch (...) {
    logger.warning("Failed to preload library " + lib.library_path +
                   ", it will be loaded by the first task: unknown error");
  }
}

namespace {
/**
 * @brief Removes a file or a directory tree, best effort. Symbolic links are removed, not followed
 */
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
} // namespace

DynamicWorker::~DynamicWorker() {
  if (library_dir_.empty()) {
    return;
  }
  // Best effort: a library still loaded stays mapped after its file is removed
  RemoveTree(library_dir_);
}

std::string DynamicWorker::InstallLibrary(const std::string &blob_id, const std::string &library_path, const char *data,
                                          std::size_t size) {
  if (blob_id.empty() || blob_id == "." || blob_id == ".." || blob_id.find('/') != std::string::npos) {
    throw ArmoniK::Sdk::Common::ArmoniKSdkException("Invalid library blob id '" + blob_id + "'");
  }

  CreateLibraryDirectory();
  if (IsZipArchive(data, size)) {
    return InstallLibraryArchive(blob_id, library_path, data, size);
  }
  return InstallRawLibrary(blob_id, data, size);
}

void DynamicWorker::CreateLibraryDirectory() {
  // Private directory of this worker process. mkdtemp replaces the trailing XXXXXX with random characters and creates
  // the directory with mode 0700, so no other user can guess its name, create it first, or write in it.
  if (library_dir_.empty()) {
    std::string base = library_base_dir_;
    if (base.empty()) {
      const char *tmpdir = std::getenv("TMPDIR");
      base = tmpdir && *tmpdir ? tmpdir : "/tmp";
    }
    const std::string tmpl = base + "/armonik-libs-XXXXXX";
    std::vector<char> name(tmpl.begin(), tmpl.end());
    name.push_back('\0');
    if (::mkdtemp(name.data()) == nullptr) {
      throw ArmoniK::Sdk::Common::ArmoniKSdkException("Failed to create library directory " + tmpl + ": " +
                                                      std::strerror(errno) +
                                                      ". Set Worker__LibraryDirectory to a writable directory");
    }
    library_dir_ = name.data();
  }
}

std::string DynamicWorker::InstallLibraryArchive(const std::string &blob_id, const std::string &library_path,
                                                 const char *data, std::size_t size) {
  if (library_path.empty()) {
    throw ArmoniK::Sdk::Common::ArmoniKSdkException("Library blob '" + blob_id + "' is a zip archive: set the '" +
                                                    ArmoniK::Sdk::Common::DynamicLibrary::KeyLibraryPath +
                                                    "' task option to the path of the library inside it");
  }
  std::string relative;
  try {
    relative = NormalizeArchivePath(library_path);
  } catch (const ArmoniK::Sdk::Common::ArmoniKSdkException &e) {
    throw ArmoniK::Sdk::Common::ArmoniKSdkException("Invalid '" +
                                                    std::string(ArmoniK::Sdk::Common::DynamicLibrary::KeyLibraryPath) +
                                                    "' task option for library archive '" + blob_id + "': " + e.what());
  }
  if (relative.empty()) {
    throw ArmoniK::Sdk::Common::ArmoniKSdkException(
        "Invalid '" + std::string(ArmoniK::Sdk::Common::DynamicLibrary::KeyLibraryPath) +
        "' task option for library archive '" + blob_id + "': '" + library_path + "' names no file");
  }

  // The data of a result never changes, so an archive already extracted is reused. Extracting it again would also
  // change the files under a library that may still be loaded.
  const std::string directory = library_dir_ + "/lib-" + blob_id;
  if (::access(directory.c_str(), F_OK) != 0) {
    // Extract to a temporary directory, then rename it, so the archive directory is either absent or complete
    const std::string tmpl = directory + ".tmp-XXXXXX";
    std::vector<char> name(tmpl.begin(), tmpl.end());
    name.push_back('\0');
    if (::mkdtemp(name.data()) == nullptr) {
      throw ArmoniK::Sdk::Common::ArmoniKSdkException("Failed to create directory " + tmpl + ": " +
                                                      std::strerror(errno));
    }
    const std::string tmp_directory = name.data();
    try {
      ExtractZipArchive(data, size, tmp_directory);
    } catch (...) {
      RemoveTree(tmp_directory);
      throw;
    }
    if (::rename(tmp_directory.c_str(), directory.c_str()) != 0) {
      const std::string error = std::strerror(errno);
      RemoveTree(tmp_directory);
      throw ArmoniK::Sdk::Common::ArmoniKSdkException("Failed to install library archive to " + directory + ": " +
                                                      error);
    }
    logger.info("Extracted library archive " + blob_id + " to " + directory);
  }

  const std::string path = directory + "/" + relative;
  struct stat st{};
  if (::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
    throw ArmoniK::Sdk::Common::ArmoniKSdkException("Library '" + library_path + "' not found in library archive '" +
                                                    blob_id + "'");
  }
  return path;
}

std::string DynamicWorker::InstallRawLibrary(const std::string &blob_id, const char *data, std::size_t size) {
  // The data of a result never changes, so a library already written is reused. Rewriting it would also change the
  // file under a library that may still be loaded.
  const std::string path = library_dir_ + "/lib-" + blob_id + ".so";
  if (::access(path.c_str(), F_OK) == 0) {
    return path;
  }

  // Write to a temporary file, then rename it, so the library file is either absent or complete
  const std::string tmp_path = path + ".tmp";
  {
    std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
    out.write(data, static_cast<std::streamsize>(size));
    out.close();
    if (!out) {
      ::unlink(tmp_path.c_str());
      throw ArmoniK::Sdk::Common::ArmoniKSdkException("Failed to write library to " + tmp_path);
    }
  }
  if (::rename(tmp_path.c_str(), path.c_str()) != 0) {
    const std::string error = std::strerror(errno);
    ::unlink(tmp_path.c_str());
    throw ArmoniK::Sdk::Common::ArmoniKSdkException("Failed to install library to " + path + ": " + error);
  }
  return path;
}

armonik::api::worker::ProcessStatus DynamicWorker::Execute(armonik::api::worker::TaskHandler &taskHandler) {
  try {
    const auto &rawOptions = taskHandler.getTaskOptions();

    // Convention path: ConventionVersion key present in task options
    const ArmoniK::Sdk::Common::TaskOptions opts(rawOptions);
    if (ArmoniK::Sdk::Common::ConventionTask::IsConventionTask(opts)) {
      const auto &deps = taskHandler.getDataDependencies();
      const auto task = ArmoniK::Sdk::Common::ConventionTask::Decode(opts, taskHandler.getPayload(), deps);
      auto lib = opts.GetDynamicLibrary();

      // Blob-based loading: the client uploads the library as a blob, which ArmoniK downloads before the worker runs.
      // A zip archive is extracted and the library at LibraryPath inside it is loaded, as in the Java and C# SDKs. A
      // raw shared library is loaded as is.
      if (!lib.library_blob_id.empty()) {
        const auto blob_it = deps.find(lib.library_blob_id);
        if (blob_it == deps.end()) {
          throw ArmoniK::Sdk::Common::ArmoniKSdkException("Library blob '" + lib.library_blob_id +
                                                          "' not found in data dependencies");
        }
        lib.library_path =
            InstallLibrary(lib.library_blob_id, lib.library_path, blob_it->second.data(), blob_it->second.size());
      }

      return manager.UseLibrary(lib, rawOptions.application_namespace(), rawOptions.application_service())
          .UseSession(taskHandler.getSessionId())
          .Execute(taskHandler, task.method_name, task.inputs, task.outputs);
    }

    // Legacy path: use application_name / application_version based loading
    ARMONIK_SDK_SUPPRESS_DEPRECATED_BEGIN
    auto legacyPayload = ArmoniK::Sdk::Common::TaskPayload::Deserialize(taskHandler.getPayload());
    ARMONIK_SDK_SUPPRESS_DEPRECATED_END
    AppId appId{rawOptions.application_name(), rawOptions.application_version()};
    ServiceId serviceId(appId, rawOptions.application_namespace(), rawOptions.application_service());
    return manager.UseApplication(appId)
        .UseService(serviceId)
        .UseSession(taskHandler.getSessionId())
        .Execute(taskHandler, legacyPayload.method_name, legacyPayload.arguments);
  } catch (const ArmoniK::Sdk::Common::ArmoniKSdkException &e) {
    return armonik::api::worker::ProcessStatus(e.what());
  }
}

} // namespace DynamicWorker
} // namespace Sdk
} // namespace ArmoniK
