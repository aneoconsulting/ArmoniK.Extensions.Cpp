// Windows default of armonik_enter_session, alone in its object file. See the comment in ArmoniKSDKInterface.cpp
#include "../ArmoniKSDKDefaults.h"

extern "C" void *armonik_enter_session(void *service_context, const char *session_id) {
  return armonik_enter_session_default(service_context, session_id);
}
