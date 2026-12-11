#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
typedef void *httpd_handle_t;
typedef enum { HTTP_GET, HTTP_POST } httpd_method_t;
typedef struct httpd_req { size_t content_len; const char *uri; const char *body; const char *query; size_t pos; } httpd_req_t;
typedef struct { const char *uri; httpd_method_t method; esp_err_t (*handler)(httpd_req_t*); void *user_ctx; } httpd_uri_t;
typedef struct { int stack_size; int max_uri_handlers; int lru_purge_enable; int max_open_sockets; int recv_wait_timeout; int send_wait_timeout; int server_port; int uri_match_fn_dummy; void *uri_match_fn; } httpd_config_t;
#define HTTPD_DEFAULT_CONFIG() {4096,8,0,7,5,5,80,0,0}
typedef enum { HTTPD_400_BAD_REQUEST=400, HTTPD_404_NOT_FOUND=404, HTTPD_500_INTERNAL_SERVER_ERROR=500 } httpd_err_code_t;
#define HTTPD_RESP_USE_STRLEN -1
#define HTTPD_SOCK_ERR_TIMEOUT -3
esp_err_t httpd_start(httpd_handle_t*, const httpd_config_t*);
esp_err_t httpd_stop(httpd_handle_t);
esp_err_t httpd_register_uri_handler(httpd_handle_t, const httpd_uri_t*);
esp_err_t httpd_req_get_url_query_str(httpd_req_t*, char*, size_t);
esp_err_t httpd_query_key_value(const char*, const char*, char*, size_t);
int httpd_req_recv(httpd_req_t*, char*, size_t);
esp_err_t httpd_resp_send(httpd_req_t*, const char*, long);
esp_err_t httpd_resp_send_chunk(httpd_req_t*, const char*, long);
esp_err_t httpd_resp_send_err(httpd_req_t*, httpd_err_code_t, const char*);
esp_err_t httpd_resp_sendstr(httpd_req_t*, const char*);
esp_err_t httpd_resp_set_hdr(httpd_req_t*, const char*, const char*);
esp_err_t httpd_resp_set_type(httpd_req_t*, const char*);
