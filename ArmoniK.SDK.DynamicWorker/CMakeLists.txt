cmake_minimum_required(VERSION 3.22)
set(PROJECT_NAME ArmoniK.SDK.DynamicWorker)

project(${PROJECT_NAME})

SET(SOURCES_FILES_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")
SET(HEADER_FILES_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include")

FILE(GLOB_RECURSE SRC_DYNAMICWORKER_FILES ${SOURCES_FILES_DIR}/*.cpp)
FILE(GLOB_RECURSE HEADER_DYNAMICWORKER_FILES ${HEADER_FILES_DIR}/*.h)

find_package(ArmoniK.Api.Worker REQUIRED CONFIG)
if(NOT TARGET ArmoniK.SDK.Common)
    find_package(ArmoniK.SDK.Common REQUIRED CONFIG)
endif()

find_package(ZLIB REQUIRED)

find_file(ARMONIK_SDK_HEADER ArmoniKSDKInterface.h PATHS ${CMAKE_INSTALL_INCLUDEDIR} ${CMAKE_CURRENT_SOURCE_DIR}/../ArmoniK.SDK.Worker PATH_SUFFIXES armonik/sdk/worker include/armonik/sdk/worker REQUIRED NO_CACHE)
message(STATUS "Found ArmoniKSDKInterface.h at location ${ARMONIK_SDK_HEADER}")
get_filename_component(ARMONIK_SDK_HEADER_DIR ${ARMONIK_SDK_HEADER} DIRECTORY)

add_executable(${PROJECT_NAME} ${SRC_DYNAMICWORKER_FILES} ${HEADER_DYNAMICWORKER_FILES})

include(${CMAKE_CURRENT_SOURCE_DIR}/../Utils.cmake)
setup_options(${PROJECT_NAME})
set_property(TARGET ${PROJECT_NAME} PROPERTY CXX_STANDARD 17)
split_version(${VERSION})
setup_lib_version(${PROJECT_NAME})

# The DynamicWorker executables use C++17 (std::filesystem); the SDK libraries stay C++11. GCC 8 (ubi8) keeps
# std::filesystem in a separate library. dl: dlopen on Linux (a stub since glibc 2.34)
set(DYNAMICWORKER_SYSTEM_LIBS ${CMAKE_DL_LIBS}
    $<$<AND:$<CXX_COMPILER_ID:GNU>,$<VERSION_LESS:$<CXX_COMPILER_VERSION>,9.0>>:stdc++fs>)
# On Windows, a manifest makes UTF-8 the active code page: std::getenv returns the configuration in UTF-8
if(WIN32)
    set(DYNAMICWORKER_MANIFEST ${CMAKE_CURRENT_SOURCE_DIR}/windows/utf8.manifest)
    target_sources(${PROJECT_NAME} PRIVATE ${DYNAMICWORKER_MANIFEST})
endif()

target_link_libraries(${PROJECT_NAME} PRIVATE ArmoniK.Api.Worker ArmoniK.SDK.Common ArmoniK.Api.Common ZLIB::ZLIB
                      ${DYNAMICWORKER_SYSTEM_LIBS})

target_include_directories(${PROJECT_NAME}
        PUBLIC
        "$<BUILD_INTERFACE:${HEADER_FILES_DIR}>"
        "$<BUILD_INTERFACE:${ARMONIK_SDK_HEADER_DIR}>"
        )

add_custom_command(
        TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy
        ${CMAKE_CURRENT_SOURCE_DIR}/appsettings.json
        ${CMAKE_CURRENT_BINARY_DIR}/appsettings.json)

install(TARGETS ${PROJECT_NAME}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_BINDIR})

install(FILES appsettings.json DESTINATION ${CMAKE_INSTALL_BINDIR})

if(BUILD_DYNAMICWORKER_TEST)
    fetch_googletest()

    FILE(GLOB_RECURSE SRC_DYNAMICWORKER_TEST_FILES ${CMAKE_CURRENT_SOURCE_DIR}/test/*.cpp)
    add_executable(${PROJECT_NAME}.Test ${SRC_DYNAMICWORKER_TEST_FILES}
                   ${SOURCES_FILES_DIR}/ZipArchive.cpp ${SOURCES_FILES_DIR}/LibraryInstaller.cpp
                   ${SOURCES_FILES_DIR}/LibraryRoot.cpp ${SOURCES_FILES_DIR}/Platform.cpp
                   ${SOURCES_FILES_DIR}/DynamicLib.cpp)
    setup_options(${PROJECT_NAME}.Test)
    set_property(TARGET ${PROJECT_NAME}.Test PROPERTY CXX_STANDARD 17)
    if(WIN32)
        target_sources(${PROJECT_NAME}.Test PRIVATE ${DYNAMICWORKER_MANIFEST})
    endif()
    target_include_directories(${PROJECT_NAME}.Test PRIVATE "${HEADER_FILES_DIR}")
    target_link_libraries(${PROJECT_NAME}.Test PRIVATE ArmoniK.SDK.Common ZLIB::ZLIB GTest::gtest_main
                          ${DYNAMICWORKER_SYSTEM_LIBS})

    # Two builds of one library, told apart by the value armonik_test_library_id returns, for the DynamicLib tests
    foreach(id 1 2)
        add_library(${PROJECT_NAME}.TestLib${id} MODULE ${CMAKE_CURRENT_SOURCE_DIR}/testlib/TestLib.cpp)
        target_compile_definitions(${PROJECT_NAME}.TestLib${id} PRIVATE ARMONIK_TEST_LIBRARY_ID=${id})
        add_dependencies(${PROJECT_NAME}.Test ${PROJECT_NAME}.TestLib${id})
        target_compile_definitions(${PROJECT_NAME}.Test PRIVATE
                                   ARMONIK_TEST_LIBRARY_${id}="$<TARGET_FILE:${PROJECT_NAME}.TestLib${id}>")
    endforeach()

    enable_testing()
    include(GoogleTest)
    gtest_discover_tests(${PROJECT_NAME}.Test)
endif()
