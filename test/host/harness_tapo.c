// End-to-end test of main/tapo.c (real code) against fake_tapo_plug.py, with
// esp_http_client replaced by a POSIX-socket version and mbedtls by OpenSSL.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "settings.h"
#include "tapo.h"
#include <time.h>
#include "esp_timer.h"
#include <pthread.h>
static settings_t CFG;
settings_t *settings_get(void){return &CFG;}
int64_t esp_timer_get_time(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (int64_t)t.tv_sec*1000000+t.tv_nsec/1000;}
// fork.10: two threads at once, as the web server and the panel's
// background check can. Without the mutex they share one KLAP session and
// its sequence number, and the plug rejects the mixed-up requests.
static void *hammer(void *arg){ (void)arg; tapo_result_t r; int bad=0;
  for(int i=0;i<6;i++){ tapo_run(i%3==0?TAPO_ON:i%3==1?TAPO_OFF:TAPO_STATUS,&r); if(!r.ok||r.unconfirmed){printf("thread call failed: %s\n",r.msg);bad++;} }
  return (void*)(long)bad; }
int main(int argc,char**argv){
  const char *host=argv[1], *user=argv[2], *pass=argv[3], *expect=argv[4];
  snprintf(CFG.tapo_host,sizeof CFG.tapo_host,"%s",host);
  snprintf(CFG.tapo_user,sizeof CFG.tapo_user,"%s",user);
  snprintf(CFG.tapo_pass,sizeof CFG.tapo_pass,"%s",pass);
  tapo_result_t r;
  tapo_init();
  assert(tapo_last()==TAPO_KNOWN_NONE && !tapo_busy());
  if(!strcmp(expect,"concurrent")){
    pthread_t a,b; void *ra,*rb;
    pthread_create(&a,NULL,hammer,NULL); pthread_create(&b,NULL,hammer,NULL);
    pthread_join(a,&ra); pthread_join(b,&rb);
    assert(ra==NULL && rb==NULL);
    puts("two threads x 6 calls at once: all OK (mutex)"); return 0; }
  if(!strcmp(expect,"ok")){
    tapo_run(TAPO_STATUS,&r); printf("status: ok=%d on=%d %s\n",r.ok,r.on,r.msg); assert(r.ok&&!r.on);
    tapo_run(TAPO_ON,&r);     printf("on:     ok=%d on=%d %s\n",r.ok,r.on,r.msg); assert(r.ok&&r.on);
    tapo_run(TAPO_STATUS,&r); printf("status: ok=%d on=%d %s\n",r.ok,r.on,r.msg); assert(r.ok&&r.on);
    tapo_run(TAPO_OFF,&r);    printf("off:    ok=%d on=%d %s\n",r.ok,r.on,r.msg); assert(r.ok&&!r.on);
    assert(tapo_last()==TAPO_KNOWN_OFF);
  } else {
    tapo_run(TAPO_ON,&r); printf("%s: ok=%d %s\n",expect,r.ok,r.msg); assert(!r.ok && strstr(r.msg,expect));
    assert(tapo_last()==TAPO_KNOWN_NO_ANSWER);
  }
  CFG.tapo_host[0]=0; tapo_run(TAPO_STATUS,&r); assert(!r.ok && strstr(r.msg,"no plug")); assert(tapo_last()==TAPO_KNOWN_NONE);
  puts("tapo case OK"); return 0; }
