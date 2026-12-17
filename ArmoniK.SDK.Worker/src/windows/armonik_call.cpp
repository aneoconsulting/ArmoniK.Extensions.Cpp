// Windows default of armonik_call, alone in its object file. See the comment in ArmoniKSDKInterface.cpp
#include "../ArmoniKSDKDefaults.h"

extern "C" armonik_status_t armonik_call(void *armonik_context, void *service_context, void *session_context,
                                         const char *function_name, const char *input, size_t input_size,
                                         armonik_callback_t callback) {
  return armonik_call_default(armonik_context, service_context, session_context, function_name, input, input_size,
                              callback);
}
