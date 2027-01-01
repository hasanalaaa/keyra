#pragma once
#include <freertos/FreeRTOS.h>
#include "esp_err.h"
#define OS_SUCCESS ESP_OK
#define OS_FAIL ESP_FAIL
typedef pthread_t othread_t;
struct os_arg { void (*f)(void*); void* a; };
static inline void* os_tramp(void* p){ struct os_arg x=*(struct os_arg*)p; free(p); x.f(x.a); return 0; }
static inline int httpd_os_thread_create(othread_t*t,const char*n,uint16_t s,int p,void(*r)(void*),void*a,BaseType_t c,uint32_t k){(void)n;(void)s;(void)p;(void)c;(void)k;struct os_arg*x=malloc(sizeof*x);x->f=r;x->a=a;return pthread_create(t,0,os_tramp,x)?OS_FAIL:OS_SUCCESS;}
static inline void httpd_os_thread_delete(void){ pthread_exit(0); }
static inline void httpd_os_thread_sleep(int ms){ usleep(ms*1000); }
static inline othread_t httpd_os_thread_handle(void){ return pthread_self(); }
