#pragma once
// Keyra's values where they differ from the defaults (firmware/sdkconfig.defaults).
#define CONFIG_HTTPD_MAX_REQ_HDR_LEN 2048
#define CONFIG_HTTPD_MAX_URI_LEN 512
#define CONFIG_HTTPD_ERR_RESP_NO_DELAY 1
#define CONFIG_HTTPD_PURGE_BUF_LEN 32
#define CONFIG_HTTPD_SERVER_EVENT_POST_TIMEOUT 2000
// Host sockets start near 0, lwIP's at LWIP_SOCKET_OFFSET.
#define CONFIG_LWIP_MAX_SOCKETS 64
#define LWIP_SOCKET_OFFSET 0
#define CONFIG_IDF_TARGET_LINUX 1
