#include "nvs.h"
#include "nvs_flash.h"
esp_err_t nvs_flash_init(void){return ESP_OK;} esp_err_t nvs_flash_erase(void){return ESP_OK;}
esp_err_t nvs_open(const char*n,nvs_open_mode_t m,nvs_handle_t*h){(void)n;(void)m;(void)h;return ESP_ERR_NVS_NOT_FOUND;}
void nvs_close(nvs_handle_t h){(void)h;}
esp_err_t nvs_get_u8(nvs_handle_t h,const char*k,uint8_t*v){(void)h;(void)k;(void)v;return ESP_ERR_NVS_NOT_FOUND;}
esp_err_t nvs_set_u8(nvs_handle_t h,const char*k,uint8_t v){(void)h;(void)k;(void)v;return ESP_OK;}
esp_err_t nvs_get_blob(nvs_handle_t h,const char*k,void*o,size_t*n){(void)h;(void)k;(void)o;(void)n;return ESP_ERR_NVS_NOT_FOUND;}
esp_err_t nvs_set_blob(nvs_handle_t h,const char*k,const void*d,size_t n){(void)h;(void)k;(void)d;(void)n;return ESP_OK;}
esp_err_t nvs_commit(nvs_handle_t h){(void)h;return ESP_OK;}
esp_err_t nvs_erase_key(nvs_handle_t h,const char*k){(void)h;(void)k;return ESP_OK;}
