#include "DynamicLib.h"
#include "Platform.h"
#include "TestUtils.h"
#include <armonik/sdk/common/ArmoniKSdkException.h>
#include <filesystem>
#include <gtest/gtest.h>
#include <string>

using ArmoniK::Sdk::Common::ArmoniKSdkException;
using ArmoniK::Sdk::DynamicWorker::DynamicLib;
namespace Platform = ArmoniK::Sdk::DynamicWorker::Platform;

namespace {

using LibraryId = int (*)();

int LoadedLibraryId(const std::string &path) {
  DynamicLib lib(path.c_str());
  return lib.get<LibraryId>("armonik_test_library_id")();
}

/**
 * @brief Copies a test library into a fresh directory, removed after each test
 */
class DynamicLibTest : public ::testing::Test {
protected:
  void SetUp() override { directory = TestUtils::MakeTempDir("dynamiclib-test"); }
  void TearDown() override { TestUtils::RemoveTree(directory); }

  std::string Copy(const std::string &library, const std::string &name) {
    const std::string content = TestUtils::ReadFile(library);
    EXPECT_FALSE(content.empty()) << library;
    const std::string path = directory + "/" + name;
    EXPECT_TRUE(TestUtils::WriteFile(path, content)) << path;
    return path;
  }

  std::string directory;
};

} // namespace

TEST(DynamicLib, LoadsALibraryAndFindsItsSymbols) {
  EXPECT_EQ(LoadedLibraryId(ARMONIK_TEST_LIBRARY_1), 1);
  EXPECT_EQ(LoadedLibraryId(ARMONIK_TEST_LIBRARY_2), 2);
  DynamicLib lib(ARMONIK_TEST_LIBRARY_1);
  EXPECT_THROW(lib.get("armonik_missing_symbol"), ArmoniKSdkException);
}

TEST(DynamicLib, ReportsAMissingFile) { EXPECT_THROW(DynamicLib("missing/libmissing.so"), ArmoniKSdkException); }

TEST_F(DynamicLibTest, LoadsTheFileNamedEvenWithoutExtension) {
  // LoadLibrary would append .dll to a name without extension and load the other library
  const std::string extensionless = Copy(ARMONIK_TEST_LIBRARY_1, "libfoo");
  const std::string dll = Copy(ARMONIK_TEST_LIBRARY_2, "libfoo.dll");
  EXPECT_EQ(LoadedLibraryId(extensionless), 1);
  EXPECT_EQ(LoadedLibraryId(dll), 2);
}

#ifdef _WIN32
TEST_F(DynamicLibTest, LoadsALibraryBeyondMaxPath) {
  // Each directory name is 60 characters long: the path of the library exceeds 300 characters, beyond MAX_PATH (260)
  std::string long_directory = directory;
  for (char c = 'a'; c <= 'e'; ++c) {
    long_directory += "/" + std::string(60, c);
  }
  ASSERT_TRUE(std::filesystem::create_directories(Platform::FsPath(long_directory)));
  ASSERT_GT(long_directory.size(), 300u);
  const std::string dll = long_directory + "/libfoo.dll";
  const std::string extensionless = long_directory + "/libbar";
  const std::string content = TestUtils::ReadFile(ARMONIK_TEST_LIBRARY_1);
  ASSERT_TRUE(TestUtils::WriteFile(dll, content));
  ASSERT_TRUE(TestUtils::WriteFile(extensionless, content));
  EXPECT_EQ(LoadedLibraryId(dll), 1);
  EXPECT_EQ(LoadedLibraryId(extensionless), 1);
}
#endif
