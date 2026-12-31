#pragma once
#ifdef KEYRA_PROVISIONED
#include "esp_err.h"
#include "esp_http_server.h"
#include <string>

namespace keyra::api::provisioned {
esp_err_t setupPassword(std::string& password);
esp_err_t start(httpd_handle_t* server, const httpd_config_t& http);
}  // namespace keyra::api::provisioned
#endif
