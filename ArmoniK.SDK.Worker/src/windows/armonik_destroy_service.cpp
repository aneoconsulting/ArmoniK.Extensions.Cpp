// Windows default of armonik_destroy_service, alone in its object file. See the comment in ArmoniKSDKInterface.cpp
#include "../ArmoniKSDKDefaults.h"

extern "C" void armonik_destroy_service(void *service_context) { armonik_destroy_service_default(service_context); }
