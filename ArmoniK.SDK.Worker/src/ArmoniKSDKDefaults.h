#pragma once

#include "armonik/sdk/worker/ArmoniKSDKInterface.h"

/**
 * \file ArmoniKSDKDefaults.h
 * Default implementations of the ArmoniK SDK Interface entry points, defined in ArmoniKSDKInterface.cpp
 */

extern "C" {
void armonik_destroy_service_default(void *p);
void *armonik_enter_session_default(void *service_context, const char *session_id);
void armonik_leave_session_default(void *service_context, void *session_context);
armonik_status_t armonik_call_default(void *armonik_context, void *service_context, void *session_context,
                                      const char *function_name, const char *input, size_t input_size,
                                      armonik_callback_t callback);
}
