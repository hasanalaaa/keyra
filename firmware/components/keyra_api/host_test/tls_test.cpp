#include <string_view>
#include "keyra_test.hpp"
#include "routes.hpp"
#include "transport.hpp"

using namespace keyra::api;
int main() {
  static_assert(transport::kTls);
  // Not static_assert: GCC with UBSan rejects string_view::find in a constant expression.
  const std::string_view cookie = transport::kCookie;
  CHECK(cookie.find(" Secure;") != cookie.npos && cookie.find(" HttpOnly;") != cookie.npos);
  CHECK(isAllowedOrigin("https://keyra.local", true));
  CHECK(isAllowedOrigin("https://192.168.4.1:443", true));
  CHECK(!isAllowedOrigin("http://keyra.local", true));
  CHECK(!isAllowedOrigin("https://other.local", true));
  CHECK(!isAllowedOrigin("null", true));
  return 0;
}
