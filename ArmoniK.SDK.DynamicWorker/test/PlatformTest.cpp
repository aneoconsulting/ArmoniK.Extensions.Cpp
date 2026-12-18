#include <armonik/sdk/common/Configuration.h>
#include <gtest/gtest.h>
#include <string>

#ifdef _WIN32
#include <cstdlib>

TEST(Platform, ReadsAConfigurationValueFromTheEnvironmentInUtf8) {
  // The executable's manifest sets the active code page to UTF-8, so std::getenv, which the configuration uses,
  // returns UTF-8. _wputenv_s sets the variable as a launcher would, in UTF-16
  ASSERT_EQ(::_wputenv_s(L"ARMONIK_DYNAMICWORKER_TEST_PATH", L"C:\\Users\\Jos\u00e9\\libs"), 0);
  ArmoniK::Sdk::Common::Configuration config;
  config.add_env_configuration();
  EXPECT_EQ(config.get("ARMONIK_DYNAMICWORKER_TEST_PATH"), "C:\\Users\\Jos\xC3\xA9\\libs");
  ::_wputenv_s(L"ARMONIK_DYNAMICWORKER_TEST_PATH", L"");
}
#endif
