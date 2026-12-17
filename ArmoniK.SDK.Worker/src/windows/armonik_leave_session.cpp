// Windows default of armonik_leave_session, alone in its object file. See the comment in ArmoniKSDKInterface.cpp
#include "../ArmoniKSDKDefaults.h"

extern "C" void armonik_leave_session(void *service_context, void *session_context) {
  armonik_leave_session_default(service_context, session_context);
}
