#pragma once
#include <atomic>
#include <cstdint>

#include "esp_err.h"

namespace keyra::net {
// Binds UDP :53 synchronously (so bind failures surface to start()) and spawns the responder task.
// `apIp` (host order) is read for every answer: the AP may move (ApAddress).
esp_err_t startDns(const std::atomic<uint32_t>& apIp);
}
