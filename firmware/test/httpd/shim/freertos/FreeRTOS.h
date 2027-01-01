#pragma once
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>
typedef int BaseType_t; typedef unsigned UBaseType_t; typedef uint32_t TickType_t; typedef pthread_t TaskHandle_t; typedef void* SemaphoreHandle_t;
#define pdPASS 1
#define pdTRUE 1
#define portMAX_DELAY 0xffffffffu
#define tskIDLE_PRIORITY 0
#define tskNO_AFFINITY 0x7fffffff
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_8BIT 2
#define pdMS_TO_TICKS(x) (x)
#define portTICK_PERIOD_MS 1
#define heap_caps_malloc(n,c) malloc(n)
#define heap_caps_calloc(n,m,c) calloc(n,m)
