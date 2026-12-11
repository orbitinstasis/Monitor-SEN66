#pragma once
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_INTERNAL 2
static inline void *heap_caps_malloc(size_t n, int c){(void)c;return malloc(n);}
static inline void *heap_caps_realloc(void *p, size_t n, int c){(void)c;return realloc(p,n);}
static inline size_t heap_caps_get_free_size(int c){(void)c;return 94*1024;}
static inline size_t heap_caps_get_minimum_free_size(int c){(void)c;return 80*1024;}
static inline size_t heap_caps_get_largest_free_block(int c){(void)c;return 40*1024;}
