#pragma once

#include "ArmoniKSdkException.h"
#include "Duration.h"
#include "DynamicLibrary.h"
#include <map>
#include <memory>
#include <string>
#include <utility>

namespace armonik {
namespace api {
namespace grpc {
namespace v1 {
class TaskOptions;
}
} // namespace grpc
} // namespace api
} // namespace armonik

namespace ArmoniK {
namespace Sdk {
namespace Common {
/**
 * @brief Simplified TaskOptions
 * @note Every member except the conversions from and to armonik::api::grpc::v1::TaskOptions is defined inline,
 * so that worker libraries can build and read task options without linking ArmoniK.SDK.Common.
 */
struct TaskOptions {
  /**
   * @brief Application name, used when loading the worker library
   */
  std::string application_name;
  /**
   * @brief Application version, used when loading the worker library
   */
  std::string application_version;
  /**
   * @brief Application namespace, used when creating the service of the worker library
   */
  std::string application_namespace;

  /**
   * @brief Application service, used when creating the service of the worker library
   */
  std::string application_service;

  /**
   * @brief Infrastructure partition to send the task to
   */
  std::string partition_id;

  /**
   * @brief SDK engine type (unused in the C++ SDK)
   */
  std::string engine_type;

  /**
   * @brief Task priority
   */
  int priority;

  /**
   * @brief Max number of retries for the task
   */
  int max_retries;

  /**
   * @brief Max task duration
   */
  Duration max_duration;

  /**
   * @brief User defined options map
   */
  std::map<std::string, std::string> options;

  /**
   * @brief Creates a task option
   * @param applicationName Application name, used when loading the worker library
   * @param applicationVersion Application version, used when loading the worker library
   * @param applicationNamespace Application namespace, used when creating the service of the worker library
   * @param applicationService Application service, used when creating the service of the worker library
   * @param partitionId Infrastructure partition to send the task to, defaults to ""
   * @param engineType SDK engine type (unused in the C++ SDK), defaults to ""
   * @param priority Task priority, defaults to 2
   * @param maxRetries Max number of retries for the task, defaults to 3
   * @param maxDuration Max task duration, defaults to 5 minutes
   * @param options User defined options map, defaults to an empty map
   */
  TaskOptions(std::string applicationName, std::string applicationVersion, std::string applicationNamespace,
              std::string applicationService, std::string partitionId = "", std::string engineType = "",
              int priority = 2, int maxRetries = 3, const Duration &maxDuration = {300, 0},
              const std::map<std::string, std::string> &options = std::map<std::string, std::string>())
      : application_name(std::move(applicationName)), application_version(std::move(applicationVersion)),
        application_namespace(std::move(applicationNamespace)), application_service(std::move(applicationService)),
        partition_id(std::move(partitionId)), engine_type(std::move(engineType)), priority(priority),
        max_retries(maxRetries), max_duration(maxDuration), options(options) {}

  /**
   * @brief Converts an ArmoniK compatible TaskOptions object to this TaskOptions object
   * @param raw ArmoniK compatible task options
   */
  explicit TaskOptions(const armonik::api::grpc::v1::TaskOptions &raw);

  /**
   * @brief Converts this TaskOptions object to an ArmoniK compatible object
   * @return ArmoniK compatible TaskOptions object
   */
  explicit operator armonik::api::grpc::v1::TaskOptions() const;

  /**
   * @brief Marks the tasks as convention tasks calling the given method.
   * Sets the ConventionVersion and Symbol keys only. Use it for workers that have the service
   * compiled in; for the DynamicWorker, use SetDynamicLibrary, which also sets the library location.
   * @param symbol Name of the method to call
   */
  void SetConvention(const std::string &symbol) {
    options[DynamicLibrary::KeyConventionVersion] = DynamicLibrary::ConventionVersion;
    options[DynamicLibrary::KeySymbol] = symbol;
  }

  /**
   * @brief Encodes a DynamicLibrary into this->options using the convention keys.
   * Also sets the ConventionVersion key.
   * @param lib DynamicLibrary to encode
   */
  void SetDynamicLibrary(const DynamicLibrary &lib) {
    SetConvention(lib.symbol);
    options[DynamicLibrary::KeyLibraryPath] = lib.library_path;
    if (!lib.library_blob_id.empty()) {
      options[DynamicLibrary::KeyLibraryBlobId] = lib.library_blob_id;
    }
  }

  /**
   * @brief Decodes a DynamicLibrary from this->options.
   * @return Decoded DynamicLibrary
   * @throws ArmoniKSdkException if the LibraryPath key is missing
   */
  [[nodiscard]] DynamicLibrary GetDynamicLibrary() const {
    DynamicLibrary lib;

    // LibraryBlobId: optional — when set, library_path is resolved at runtime from blob storage
    auto it = options.find(DynamicLibrary::KeyLibraryBlobId);
    if (it != options.end()) {
      lib.library_blob_id = it->second;
    }

    // LibraryPath: required only when LibraryBlobId is not set
    it = options.find(DynamicLibrary::KeyLibraryPath);
    if (it == options.end() || it->second.empty()) {
      if (lib.library_blob_id.empty()) {
        throw ArmoniKSdkException(std::string("Missing key '") + DynamicLibrary::KeyLibraryPath +
                                  "' in task options (required when '" + DynamicLibrary::KeyLibraryBlobId +
                                  "' is not set)");
      }
      // Required by the worker for a zip archive blob, which reports it; unused for a raw .so blob
    } else {
      lib.library_path = it->second;
    }

    it = options.find(DynamicLibrary::KeySymbol);
    if (it != options.end()) {
      lib.symbol = it->second;
    }
    return lib;
  }

  /**
   * @brief Returns the Symbol value (name of the method to call) from this->options.
   * Unlike GetDynamicLibrary, this does not require a library location, so workers that
   * have the service compiled in can use it.
   * @return Method name
   * @throws ArmoniKSdkException if the Symbol key is absent or empty
   */
  [[nodiscard]] std::string GetSymbol() const {
    auto it = options.find(DynamicLibrary::KeySymbol);
    if (it == options.end() || it->second.empty()) {
      throw ArmoniKSdkException(std::string("Convention task has no method name: set the '") +
                                DynamicLibrary::KeySymbol + "' task option");
    }
    return it->second;
  }

  /**
   * @brief Returns the ConventionVersion value from this->options.
   * @return Convention version string
   * @throws ArmoniKSdkException if the ConventionVersion key is absent
   */
  [[nodiscard]] std::string GetConventionVersion() const {
    auto it = options.find(DynamicLibrary::KeyConventionVersion);
    if (it == options.end()) {
      throw ArmoniKSdkException(std::string("Missing key '") + DynamicLibrary::KeyConventionVersion +
                                "' in task options");
    }
    return it->second;
  }
};
} // namespace Common
} // namespace Sdk
} // namespace ArmoniK
