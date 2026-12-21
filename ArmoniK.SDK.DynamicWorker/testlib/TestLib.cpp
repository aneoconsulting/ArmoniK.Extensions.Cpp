// Library loaded by the DynamicLib tests, built twice with a different ARMONIK_TEST_LIBRARY_ID to tell the copies apart

#ifdef _WIN32
#define ARMONIK_TEST_LIBRARY_EXPORT __declspec(dllexport)
#else
#define ARMONIK_TEST_LIBRARY_EXPORT __attribute__((visibility("default")))
#endif

extern "C" ARMONIK_TEST_LIBRARY_EXPORT int armonik_test_library_id() { return ARMONIK_TEST_LIBRARY_ID; }
