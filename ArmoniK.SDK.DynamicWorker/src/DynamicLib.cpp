#include "DynamicLib.h"
#include "Platform.h"
#include <armonik/sdk/common/ArmoniKSdkException.h>
#include <cstdio>
#include <string>

namespace ArmoniK {
namespace Sdk {
namespace DynamicWorker {

DynamicLib::DynamicLib(const char *filename) : handle(Platform::OpenLibrary(filename)) {}

/**
 * @brief Destructor
 * @note A destructor must not throw: a failed dlclose is reported on stderr instead
 */
DynamicLib::~DynamicLib() {
  if (handle) {
    const std::string error = Platform::CloseLibrary(handle);
    if (!error.empty()) {
      std::fprintf(stderr, "DynamicLib: could not dlclose: %s\n", error.c_str());
    }
  }
}

/**
 * @brief Unload the library
 */
void DynamicLib::unload() {
  if (!handle) {
    return;
  }
  if (Platform::CloseLibrary(handle).empty()) {
    handle = nullptr;
  } else {
    throw ArmoniK::Sdk::Common::ArmoniKSdkException("Could not dlclose");
  }
}

/**
 * @brief Retrieve symbol from lib
 */
void *DynamicLib::get(const char *symbol_name) const {
  if (!handle) {
    throw ArmoniK::Sdk::Common::ArmoniKSdkException("Was not dlopen'ed");
  }
  void *sym = Platform::FindSymbol(handle, symbol_name);

  if (!sym) {
    throw ArmoniK::Sdk::Common::ArmoniKSdkException(std::string("Could not find symbol in lib : ") + symbol_name);
  }

  return sym;
}

} // namespace DynamicWorker
} // namespace Sdk
} // namespace ArmoniK
