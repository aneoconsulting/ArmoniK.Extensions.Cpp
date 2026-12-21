#include "DynamicLib.h"
#include <armonik/sdk/common/ArmoniKSdkException.h>
#include <gtest/gtest.h>
#include <string>

using ArmoniK::Sdk::Common::ArmoniKSdkException;
using ArmoniK::Sdk::DynamicWorker::DynamicLib;

namespace {

using LibraryId = int (*)();

int LoadedLibraryId(const std::string &path) {
  DynamicLib lib(path.c_str());
  return lib.get<LibraryId>("armonik_test_library_id")();
}

} // namespace

TEST(DynamicLib, LoadsALibraryAndFindsItsSymbols) {
  EXPECT_EQ(LoadedLibraryId(ARMONIK_TEST_LIBRARY_1), 1);
  EXPECT_EQ(LoadedLibraryId(ARMONIK_TEST_LIBRARY_2), 2);
  DynamicLib lib(ARMONIK_TEST_LIBRARY_1);
  EXPECT_THROW(lib.get("armonik_missing_symbol"), ArmoniKSdkException);
}

TEST(DynamicLib, ReportsAMissingFile) { EXPECT_THROW(DynamicLib("missing/libmissing.so"), ArmoniKSdkException); }
