#pragma once
#include <stddef.h>
#include <stdio.h>
static inline void esp_fill_random(void *buf, size_t len){FILE*f=fopen("/dev/urandom","rb");if(f){if(fread(buf,1,len,f)!=len){}fclose(f);}}
