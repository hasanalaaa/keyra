#include "provisioned.hpp"
#ifdef KEYRA_PROVISIONED
#include <array>
#include "esp_https_server.h"
#include "mbedtls/platform_util.h"
#include "nvs.h"
#include "validate.hpp"

namespace keyra::api::provisioned {
namespace {
// The identity is outside the mutable "keyra" settings namespace. A settings
// reset must never turn a provisioned board into a public-password AP.
template <size_t N>
esp_err_t read(const char* key, std::array<char, N>& out, size_t& length) {
  nvs_handle_t h;
  esp_err_t err = nvs_open("keyra_tls", NVS_READONLY, &h);
  if (err != ESP_OK) return err;
  length = out.size();
  err = nvs_get_str(h, key, out.data(), &length);
  nvs_close(h);
  if (err != ESP_OK) return err;
  return length > 1 && length <= out.size() && out[length - 1] == 0 ? ESP_OK : ESP_ERR_INVALID_SIZE;
}
}  // namespace

esp_err_t setupPassword(std::string& password) {
  std::array<char, 64> raw{};
  size_t length = 0;
  esp_err_t err = read("setup", raw, length);
  if (err == ESP_OK) {
    password.assign(raw.data(), length - 1);
    if (password.size() < 20 || !validate::wifiPassword(password)) err = ESP_ERR_INVALID_ARG;
  }
  mbedtls_platform_zeroize(raw.data(), raw.size());
  return err;
}

esp_err_t start(httpd_handle_t* server, const httpd_config_t& http) {
  std::array<char, 1536> cert{};
  std::array<char, 512> key{};
  httpd_ssl_config_t cfg = HTTPD_SSL_CONFIG_DEFAULT();
  cfg.httpd = http;
  cfg.httpd.stack_size = 16384;
  cfg.httpd.max_open_sockets = 3;
  cfg.transport_mode = HTTPD_SSL_TRANSPORT_SECURE;
  cfg.port_secure = 443;
  esp_err_t err = read("cert", cert, cfg.servercert_len);
  if (err == ESP_OK) err = read("key", key, cfg.prvtkey_len);
  if (err == ESP_OK) {
    cfg.servercert = reinterpret_cast<const uint8_t*>(cert.data());
    cfg.prvtkey_pem = reinterpret_cast<const uint8_t*>(key.data());
    // ESP-IDF 6.0.2 copies the PEM buffers during httpd_ssl_start.
    err = httpd_ssl_start(server, &cfg);
  }
  mbedtls_platform_zeroize(key.data(), key.size());
  return err;
}
}  // namespace keyra::api::provisioned
#endif
