// Loads a service DLL and calls its entry points by name, as the DynamicWorker does.
// Usage: armonik_sdk_worker_loader <dll> <expected output>
#include <armonik/sdk/worker/ArmoniKSDKInterface.h>

#include <windows.h>

#include <iostream>
#include <stdexcept>
#include <string>

namespace {
template <typename T> T get(HMODULE lib, const char *name) {
  auto symbol = GetProcAddress(lib, name);
  if (symbol == nullptr) {
    throw std::runtime_error(std::string("Entry point not exported: ") + name);
  }
  return reinterpret_cast<T>(symbol);
}

void callback(void *armonik_context, armonik_status_t status, const char *output, size_t output_size) {
  if (status == ARMONIK_STATUS_OK) {
    static_cast<std::string *>(armonik_context)->assign(output, output_size);
  }
}
} // namespace

int main(int argc, char **argv) {
  if (argc != 3) {
    std::cerr << "Usage: " << argv[0] << " <dll> <expected output>" << std::endl;
    return 2;
  }
  try {
    HMODULE lib = LoadLibraryA(argv[1]);
    if (lib == nullptr) {
      throw std::runtime_error(std::string("LoadLibrary failed for ") + argv[1]);
    }
    auto create_service = get<armonik_create_service_t>(lib, "armonik_create_service");
    auto destroy_service = get<armonik_destroy_service_t>(lib, "armonik_destroy_service");
    auto enter_session = get<armonik_enter_session_t>(lib, "armonik_enter_session");
    auto leave_session = get<armonik_leave_session_t>(lib, "armonik_leave_session");
    auto call = get<armonik_call_t>(lib, "armonik_call");

    void *service = create_service("", "EchoService");
    void *session = enter_session(service, "session");
    std::string output;
    const std::string input = "input";
    auto status = call(&output, service, session, "echo", input.data(), input.size(), callback);
    leave_session(service, session);
    destroy_service(service);
    FreeLibrary(lib);

    if (status != ARMONIK_STATUS_OK || output != argv[2]) {
      std::cerr << "armonik_call returned status " << status << " and '" << output << "', expected '" << argv[2] << "'"
                << std::endl;
      return 1;
    }
    std::cout << argv[1] << ": " << output << std::endl;
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << std::endl;
    return 1;
  }
}
