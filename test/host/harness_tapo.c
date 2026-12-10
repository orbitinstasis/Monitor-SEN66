// End-to-end test of main/tapo.c (real code) against fake_tapo_plug.py, with
// esp_http_client replaced by a POSIX-socket version and mbedtls by OpenSSL.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "settings.h"
#include "tapo.h"
#include <time.h>
#include "esp_timer.h"
static settings_t CFG;
settings_t *settings_get(void){return &CFG;}
int64_t esp_timer_get_time(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (int64_t)t.tv_sec*1000000+t.tv_nsec/1000;}
int main(int argc,char**argv){
  const char *host=argv[1], *user=argv[2], *pass=argv[3], *expect=argv[4];
  snprintf(CFG.tapo_host,sizeof CFG.tapo_host,"%s",host);
  snprintf(CFG.tapo_user,sizeof CFG.tapo_user,"%s",user);
  snprintf(CFG.tapo_pass,sizeof CFG.tapo_pass,"%s",pass);
  tapo_result_t r;
  if(!strcmp(expect,"ok")){
    tapo_run(TAPO_STATUS,&r); printf("status: ok=%d on=%d %s\n",r.ok,r.on,r.msg); assert(r.ok&&!r.on);
    tapo_run(TAPO_ON,&r);     printf("on:     ok=%d on=%d %s\n",r.ok,r.on,r.msg); assert(r.ok&&r.on);
    tapo_run(TAPO_STATUS,&r); printf("status: ok=%d on=%d %s\n",r.ok,r.on,r.msg); assert(r.ok&&r.on);
    tapo_run(TAPO_OFF,&r);    printf("off:    ok=%d on=%d %s\n",r.ok,r.on,r.msg); assert(r.ok&&!r.on);
  } else {
    tapo_run(TAPO_ON,&r); printf("%s: ok=%d %s\n",expect,r.ok,r.msg); assert(!r.ok && strstr(r.msg,expect));
  }
  CFG.tapo_host[0]=0; tapo_run(TAPO_STATUS,&r); assert(!r.ok && strstr(r.msg,"no plug"));
  puts("tapo case OK"); return 0; }
