#include "watch.hpp"

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "handlers.hpp"
#include "keyra/fido.hpp"
#include "keyra/net.hpp"
#include "paced.hpp"
#include "runtime.hpp"

namespace keyra::api::watch {
namespace {

const char* TAG = "watch";
constexpr int64_t kEveryMs = 1000;

RTC_NOINIT_ATTR guard::Record g_record;
guard::Part g_restartedFor = guard::Part::None;
esp_timer_handle_t g_bootTimer = nullptr;
int64_t g_lastTick = 0;  // actions task only

void restartFor(guard::Part why) {
  if (!guard::mayRestart(g_record, why, monoMs())) return;
  ESP_LOGE(TAG, "%s is hung: restarting", guard::partName(why));
  net::dontStopWifiOnRestart();
  safeRestart();
}

}  // namespace

void bootBegin() {
  g_restartedFor = guard::takeReason(g_record);
  const esp_timer_create_args_t args{
      .callback = [](void*) { restartFor(guard::Part::Boot); },
      .arg = nullptr,
      .dispatch_method = ESP_TIMER_TASK,
      .name = "boot_watch",
      .skip_unhandled_events = false,
  };
  if (esp_timer_create(&args, &g_bootTimer) != ESP_OK ||
      esp_timer_start_once(g_bootTimer, guard::kBootMs * 1000) != ESP_OK)
    ESP_LOGW(TAG, "boot is not watched");
}

void bootDone() {
  if (!g_bootTimer) return;
  esp_timer_stop(g_bootTimer);
  esp_timer_delete(g_bootTimer);
  g_bootTimer = nullptr;
}

void tick() {
  const int64_t now = monoMs();
  if (now - g_lastTick < kEveryMs) return;
  g_lastTick = now;
  const net::Silence n = net::askForLife();
  const bool busy = typing() || fido::awaitingTouch() || slowWorkerBusy();
  const guard::Part p = guard::stuck({n.stackMs, n.taskMs, paced::requestMs()}, busy);
  if (p != guard::Part::None) restartFor(p);
}

guard::Part restartedFor() { return g_restartedFor; }

}  // namespace keyra::api::watch
