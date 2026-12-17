# Minimal downstream project: checks that an installed SDK can be found and linked.
cmake_minimum_required(VERSION 3.22)
project(armonik_sdk_consumer CXX)

find_package(ArmoniK.SDK.Client CONFIG REQUIRED)

add_executable(armonik_sdk_consumer main.cpp)
target_link_libraries(armonik_sdk_consumer PRIVATE ArmoniK.SDK.Client)

# Worker: a service DLL built as a user would, once with the default entry points and once overriding armonik_call,
# and an executable that loads them and calls their entry points by name, as the DynamicWorker does
find_package(ArmoniK.SDK.Worker CONFIG REQUIRED)

add_library(armonik_sdk_worker_service SHARED worker_service.cpp)
target_link_libraries(armonik_sdk_worker_service PRIVATE ArmoniK.SDK.Worker)

add_library(armonik_sdk_worker_service_override SHARED worker_service.cpp)
target_compile_definitions(armonik_sdk_worker_service_override PRIVATE OVERRIDE_ARMONIK_CALL)
target_link_libraries(armonik_sdk_worker_service_override PRIVATE ArmoniK.SDK.Worker)

# Only needs the interface header: linking ArmoniK.SDK.Worker would also link the default entry points
add_executable(armonik_sdk_worker_loader worker_loader.cpp)
target_include_directories(armonik_sdk_worker_loader
        PRIVATE "$<TARGET_PROPERTY:ArmoniK.SDK.Worker,INTERFACE_INCLUDE_DIRECTORIES>")
