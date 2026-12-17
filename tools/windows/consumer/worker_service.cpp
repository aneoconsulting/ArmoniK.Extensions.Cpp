// Trivial service built against ArmoniK.SDK.Worker, loaded by worker_loader.cpp
// Includes only ServiceBase.h, as the documentation does: it must be enough to export armonik_create_service
#include <armonik/sdk/worker/ServiceBase.h>

#include <cstring>
#include <string>

namespace {
class EchoService : public ArmoniK::Sdk::Worker::ServiceBase {
public:
  std::string call(void *, const std::string &name, const std::string &input) override { return name + ":" + input; }
};
} // namespace

extern "C" void *armonik_create_service(const char *, const char *) { return new EchoService(); }

#ifdef OVERRIDE_ARMONIK_CALL
extern "C" armonik_status_t armonik_call_default(void *armonik_context, void *service_context, void *session_context,
                                                 const char *function_name, const char *input, size_t input_size,
                                                 armonik_callback_t callback);

// Overrides the default entry point, and still calls it, with another function name
extern "C" armonik_status_t armonik_call(void *armonik_context, void *service_context, void *session_context,
                                         const char *, const char *input, size_t input_size,
                                         armonik_callback_t callback) {
  return armonik_call_default(armonik_context, service_context, session_context, "override", input, input_size,
                              callback);
}
#endif
