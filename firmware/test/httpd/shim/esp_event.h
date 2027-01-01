#pragma once
#include "esp_err.h"
#include <stdint.h>
typedef const char* esp_event_base_t;
#define ESP_EVENT_DECLARE_BASE(x) extern esp_event_base_t const x
#define ESP_EVENT_DEFINE_BASE(x) esp_event_base_t const x = #x
#ifdef __cplusplus
extern "C" {
#endif
static inline esp_err_t esp_event_post(esp_event_base_t b,int32_t i,const void*d,size_t n,uint32_t t){(void)b;(void)i;(void)d;(void)n;(void)t;return ESP_OK;}
#ifdef __cplusplus
}
#endif
