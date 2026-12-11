#pragma once
#include <stddef.h>
// Minimal cJSON stand-in for host tests: objects, arrays, strings, numbers,
// booleans and null. Only the functions the firmware uses.
typedef struct cJSON { int type; char *string; char *valuestring; double valuedouble; int valueint;
                       struct cJSON *child; struct cJSON *next; } cJSON;
#define cJSON_NumberT 1
#define cJSON_StringT 2
#define cJSON_TrueT 3
#define cJSON_FalseT 4
#define cJSON_NullT 5
#define cJSON_ObjectT 6
#define cJSON_ArrayT 7
cJSON *cJSON_Parse(const char *s);
void cJSON_Delete(cJSON *c);
cJSON *cJSON_GetObjectItemCaseSensitive(const cJSON *o, const char *k);
int cJSON_IsNumber(const cJSON *c);
int cJSON_IsString(const cJSON *c);
int cJSON_IsBool(const cJSON *c);
int cJSON_IsTrue(const cJSON *c);
int cJSON_IsArray(const cJSON *c);
int cJSON_IsObject(const cJSON *c);
typedef struct cJSON_Hooks { void *(*malloc_fn)(size_t sz); void (*free_fn)(void *ptr); } cJSON_Hooks;
void cJSON_InitHooks(cJSON_Hooks *hooks);
