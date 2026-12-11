// Host harness: compiles the real webcfg.c, settings.c, alarm.c, air.c,
// history.c against stubs and exercises the settings/backup/state handlers.
#include "webcfg.c" // the real file, found through -I main
#include <assert.h>
#include "nvs.h"
#include "nvs_flash.h"
#include <stddef.h>

// ---------- fake http
static char OUT[65536]; static size_t OUTN; static int OUTERR;
static const char *QUERY;
esp_err_t httpd_start(httpd_handle_t*h,const httpd_config_t*c){(void)c;*h=(httpd_handle_t)1;return ESP_OK;}
static int STOPPED; esp_err_t httpd_stop(httpd_handle_t h){(void)h;STOPPED++;return ESP_OK;}
esp_err_t httpd_register_uri_handler(httpd_handle_t h,const httpd_uri_t*u){(void)h;(void)u;return ESP_OK;}
esp_err_t httpd_req_get_url_query_str(httpd_req_t*r,char*b,size_t n){if(!r->query)return ESP_ERR_NOT_FOUND;snprintf(b,n,"%s",r->query);return ESP_OK;}
esp_err_t httpd_query_key_value(const char*q,const char*k,char*v,size_t n){size_t kl=strlen(k);const char*p=q;
 while(p&&*p){ if(!strncmp(p,k,kl)&&p[kl]=='='){const char*e=strchr(p,'&');size_t l=e?(size_t)(e-p-kl-1):strlen(p+kl+1);if(l>=n)l=n-1;memcpy(v,p+kl+1,l);v[l]=0;return ESP_OK;} p=strchr(p,'&'); if(p)p++;} return ESP_ERR_NOT_FOUND;}
int httpd_req_recv(httpd_req_t*r,char*b,size_t n){size_t left=r->content_len-r->pos;if(n>left)n=left;memcpy(b,r->body+r->pos,n);r->pos+=n;return (int)n;}
esp_err_t httpd_resp_send(httpd_req_t*r,const char*b,long n){(void)r;if(n<0)n=strlen(b);memcpy(OUT,b,n);OUTN=n;OUT[n]=0;return ESP_OK;}
esp_err_t httpd_resp_send_chunk(httpd_req_t*r,const char*b,long n){(void)r;if(!b)return ESP_OK;if(n<0)n=strlen(b);memcpy(OUT+OUTN,b,n);OUTN+=n;OUT[OUTN]=0;return ESP_OK;}
esp_err_t httpd_resp_send_err(httpd_req_t*r,httpd_err_code_t c,const char*m){(void)r;OUTERR=c;snprintf(OUT,sizeof OUT,"%s",m);OUTN=strlen(OUT);return ESP_OK;}
esp_err_t httpd_resp_sendstr(httpd_req_t*r,const char*s){return httpd_resp_send(r,s,-1);}
esp_err_t httpd_resp_set_hdr(httpd_req_t*r,const char*a,const char*b){(void)r;(void)a;(void)b;return ESP_OK;}
esp_err_t httpd_resp_set_type(httpd_req_t*r,const char*t){(void)r;(void)t;return ESP_OK;}
// ---------- fork.10: Bambu web side (the real one is tested in harness_bambu.c)
static char LAST_EM[80],LAST_PW[80],LAST_CODE[16],LAST_SERIAL[32]; static int LAST_REG=-1;
int bambu_web_state(char*o,size_t n){return snprintf(o,n,"{\"enabled\":false,\"conn\":\"off\",\"printers\":[],\"printer\":{}}");}
int bambu_web_login(const char*e,const char*p,int r,char*o,size_t n){snprintf(LAST_EM,sizeof LAST_EM,"%s",e);snprintf(LAST_PW,sizeof LAST_PW,"%s",p);LAST_REG=r;return snprintf(o,n,"{\"ok\":true,\"step\":\"code\",\"msg\":\"sent\"}");}
int bambu_web_code(const char*c,char*o,size_t n){snprintf(LAST_CODE,sizeof LAST_CODE,"%s",c);return snprintf(o,n,"{\"ok\":true,\"step\":\"done\",\"msg\":\"in\"}");}
int bambu_web_select(const char*s,char*o,size_t n){snprintf(LAST_SERIAL,sizeof LAST_SERIAL,"%s",s);return snprintf(o,n,"{\"ok\":true}");}
int bambu_web_list(char*o,size_t n){return snprintf(o,n,"{\"ok\":true}");}
int bambu_web_logout(char*o,size_t n){return snprintf(o,n,"{\"ok\":true}");}
static int MANUAL=-1,REFRESHES; void bambu_fan_manual(bool on){MANUAL=on;}
int bambu_web_refresh(char*o,size_t n){REFRESHES++;return snprintf(o,n,"{\"ok\":true}");}
static bool SLEEP_OK=true; static int SLEEPS; static bool sleep_fn(void){SLEEPS++;return SLEEP_OK;}
// ---------- other deps
void display_set_brightness(uint8_t b){(void)b;}
bool ha_mqtt_connected(void){return false;}
const char *net_device_id(void){return "abc123";} const char *net_ip(void){return "192.168.1.5";} int net_rssi(void){return -60;}
static pmu_status_t PMU; static bool PMU_OK=true;
bool pmu_available(void){return PMU_OK;} esp_err_t pmu_read(pmu_status_t*o){*o=PMU;return ESP_OK;}
bool sen66_present(void){return true;} esp_err_t sen66_read_status(uint32_t*s){*s=0;return ESP_OK;}
void sen66_status_text(uint32_t s,char*b,size_t n){(void)s;snprintf(b,n,"OK");}
static uint16_t RC[4]; static uint8_t VOL;
bool sound_available(void){return true;} void sound_play(sound_effect_t f){(void)f;}
void sound_ring_config(uint16_t a,uint16_t b,uint16_t c,uint16_t d){RC[0]=a;RC[1]=b;RC[2]=c;RC[3]=d;}
void sound_ring_start(void){} void sound_ring_stop(void){} bool sound_ringing(void){return false;}
void sound_set_volume(uint8_t v){VOL=v;} void sound_snooze(uint32_t m){(void)m;} uint32_t sound_snooze_left_s(void){return 0;}
static uint32_t SILENCED=99999; uint32_t sound_quiet_left_s(void){return SILENCED==99999?0:SILENCED*60;}
void sound_silence(uint32_t q){SILENCED=q;}
static void reason_fn(char*o,size_t n){snprintf(o,n,"CO2 high: 1250 ppm");}
static bool raw_fn(uint16_t*v,uint16_t*x){*v=31234;*x=0xFFFF;return true;}
void ui_idle_debug(uint32_t*a,bool*b,bool*c){*a=0;*b=false;*c=false;}
const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t*p){(void)p;return NULL;}
esp_err_t esp_ota_begin(const esp_partition_t*p,size_t s,esp_ota_handle_t*h){(void)p;(void)s;(void)h;return ESP_FAIL;}
esp_err_t esp_ota_write(esp_ota_handle_t h,const void*d,size_t n){(void)h;(void)d;(void)n;return ESP_FAIL;}
esp_err_t esp_ota_end(esp_ota_handle_t h){(void)h;return ESP_FAIL;} esp_err_t esp_ota_abort(esp_ota_handle_t h){(void)h;return ESP_OK;}
esp_err_t esp_ota_set_boot_partition(const esp_partition_t*p){(void)p;return ESP_FAIL;}
void esp_restart(void){}
void tapo_run(tapo_action_t a,tapo_result_t*o){memset(o,0,sizeof *o);o->ok=(a!=TAPO_STATUS);o->on=(a==TAPO_ON);snprintf(o->msg,sizeof o->msg,"stub \"%d\"",(int)a);}
// ---------- fake NVS
static unsigned char BLOB[8192]; static size_t BLOBN; static int HAVE_BLOB; static uint8_t VER=1; static int HAVE_VER;
esp_err_t nvs_flash_init(void){return ESP_OK;} esp_err_t nvs_flash_erase(void){return ESP_OK;}
esp_err_t nvs_open(const char*n,nvs_open_mode_t m,nvs_handle_t*h){(void)n;(void)m;*h=1;return (HAVE_BLOB||m==NVS_READWRITE)?ESP_OK:ESP_ERR_NVS_NOT_FOUND;}
void nvs_close(nvs_handle_t h){(void)h;}
esp_err_t nvs_get_u8(nvs_handle_t h,const char*k,uint8_t*v){(void)h;(void)k;if(!HAVE_VER)return ESP_ERR_NVS_NOT_FOUND;*v=VER;return ESP_OK;}
esp_err_t nvs_set_u8(nvs_handle_t h,const char*k,uint8_t v){(void)h;(void)k;VER=v;HAVE_VER=1;return ESP_OK;}
esp_err_t nvs_get_blob(nvs_handle_t h,const char*k,void*o,size_t*n){(void)h;if(strcmp(k,"cfg"))return ESP_ERR_NVS_NOT_FOUND;if(!HAVE_BLOB)return ESP_ERR_NVS_NOT_FOUND;if(*n<BLOBN)return ESP_FAIL;memcpy(o,BLOB,BLOBN);*n=BLOBN;return ESP_OK;}
esp_err_t nvs_set_blob(nvs_handle_t h,const char*k,const void*d,size_t n){(void)h;if(strcmp(k,"cfg"))return ESP_OK;memcpy(BLOB,d,n);BLOBN=n;HAVE_BLOB=1;return ESP_OK;}
esp_err_t nvs_commit(nvs_handle_t h){(void)h;return ESP_OK;}
esp_err_t nvs_erase_key(nvs_handle_t h,const char*k){(void)h;(void)k;return ESP_OK;}

static void dump(const char *path){FILE*f=fopen(path,"w");fwrite(OUT,1,OUTN,f);fclose(f);}
static int post(const char *body){httpd_req_t r={0};r.body=body;r.content_len=strlen(body);OUTERR=0;OUTN=0;return h_settings_post(&r);}
static void get(esp_err_t(*h)(httpd_req_t*),const char*q){httpd_req_t r={0};r.query=q;OUTERR=0;OUTN=0;h(&r);}

int main(int argc,char**argv){
  if(argc>1&&!strcmp(argv[1],"--page")){fputs(k_page,stdout);return 0;}
  const char *form = argc>1 ? argv[1] : NULL;
  settings_load();
  settings_t *c=settings_get();
  assert(c->alarm_rule[AIR_CO2].on==1200 && c->alarm_rule[AIR_VOC].enabled && !c->alarm_rule[AIR_NOX].enabled);
  get(h_settings_get,NULL); assert(!OUTERR); dump("get_default.json"); printf("GET /api/settings: %zu bytes (max %d)\n",OUTN,SETTINGS_JSON_MAX);
  // a browser-style POST: every value a string, reversed PM2.5 thresholds, out-of-range beep
  const char *b1="{\"wifi_ssid\":\"home\",\"rule_pm25_en\":1,\"rule_pm25_on\":\"20\",\"rule_pm25_off\":\"30\","
    "\"rule_temperature_en\":1,\"rule_temperature_on\":\"26.55\",\"rule_temperature_off\":\"25\","
    "\"rule_co2_en\":0,\"rule_co2_on\":\"900\",\"rule_co2_off\":\"800\",\"rule_noise_on\":\"abc\","
    "\"alarm_beep_on_ms\":\"10\",\"alarm_beep_off_ms\":\"-5\",\"alarm_beep_hz\":\"99999\",\"alarm_ring_s\":\"45\","
    "\"alarm_snooze_min\":\"30\",\"alarm_voc_rise_en\":0,\"alarm_voc_rise\":\"80\",\"alarm_voc_rise_min\":\"99\",\"alarm_volume\":\"70\"}";
  post(b1); printf("POST1 -> %s\n",OUT); assert(!OUTERR);
  printf("pm25 %.1f/%.1f temp %.1f/%.1f co2 en=%d %.0f/%.0f noise %.0f/%.0f legacy co2 en=%d %u/%u\n",
    c->alarm_rule[AIR_PM25].on,c->alarm_rule[AIR_PM25].off,c->alarm_rule[AIR_TEMP].on,c->alarm_rule[AIR_TEMP].off,
    c->alarm_rule[AIR_CO2].enabled,c->alarm_rule[AIR_CO2].on,c->alarm_rule[AIR_CO2].off,
    c->alarm_rule[AIR_NOISE].on,c->alarm_rule[AIR_NOISE].off,c->alarm_enabled,c->alarm_co2_ppm,c->alarm_clear_ppm);
  assert(c->alarm_rule[AIR_PM25].off < c->alarm_rule[AIR_PM25].on);
  assert(fabsf(c->alarm_rule[AIR_TEMP].on-26.6f)<0.01f);
  assert(!c->alarm_enabled && c->alarm_co2_ppm==900 && c->alarm_clear_ppm==800);
  assert(c->alarm_beep_on_ms==ALARM_BEEP_MS_MIN && c->alarm_beep_off_ms==ALARM_BEEP_MS_MIN && c->alarm_beep_hz==ALARM_BEEP_HZ_MAX);
  assert(c->alarm_ring_s==45 && c->alarm_snooze_min==30 && !c->alarm_voc_rise_enabled && c->alarm_voc_rise_min==10);
  assert(RC[0]==ALARM_BEEP_MS_MIN && RC[3]==45 && VOL==70);
  // backup and restore round trip
  get(h_backup,"secrets=1"); assert(!OUTERR); dump("backup.json"); printf("backup: %zu bytes\n",OUTN);
  settings_t saved=*c; char bk[8192]; memcpy(bk,OUT,OUTN+1);
  settings_defaults(c); post(bk); assert(!OUTERR);
  assert(!memcmp(c->alarm_rule,saved.alarm_rule,sizeof saved.alarm_rule));
  assert(c->alarm_beep_hz==saved.alarm_beep_hz && c->page_dwell_s==saved.page_dwell_s && !strcmp(c->wifi_pass,saved.wifi_pass));
  puts("backup round trip OK");
  // upstream backup keys map to the CO2 rule
  settings_defaults(c); post("{\"alarm_enabled\":\"0\",\"alarm_co2_ppm\":1500,\"alarm_clear_ppm\":1300}");
  assert(!c->alarm_rule[AIR_CO2].enabled && c->alarm_rule[AIR_CO2].on==1500 && c->alarm_rule[AIR_CO2].off==1300);
  puts("upstream backup keys OK");
  // NVS migration: a blob that ends before the rule table
  settings_defaults(c); c->alarm_enabled=false; c->alarm_co2_ppm=950; c->alarm_clear_ppm=850;
  memcpy(BLOB,c,offsetof(settings_t,alarm_rule)); BLOBN=offsetof(settings_t,alarm_rule); HAVE_BLOB=1; HAVE_VER=1; VER=1;
  settings_load(); c=settings_get();
  assert(!c->alarm_rule[AIR_CO2].enabled && c->alarm_rule[AIR_CO2].on==950 && c->alarm_rule[AIR_CO2].off==850);
  assert(c->alarm_rule[AIR_VOC].enabled && c->alarm_beep_hz==ALARM_BEEP_HZ);
  puts("NVS migration OK");
  // state: USB without battery, then battery
  PMU=(pmu_status_t){0}; PMU.vbus=true; PMU.present=false; PMU.percent=-1;
  get(h_state,NULL); dump("state_usb.json"); printf("state usb: %s\n",OUT);
  PMU.present=true; PMU.percent=87; PMU.charging=true; PMU.millivolts=4100;
  get(h_state,NULL); dump("state_bat.json");
  PMU_OK=false; get(h_state,NULL); dump("state_nopmu.json");
  get(h_tapo,"do=on"); dump("tapo.json"); printf("tapo: %s\n",OUT); assert(strstr(OUT,"\"on\":true")&&strstr(OUT,"stub \\\"1\\\""));
  // fork.6: state carries the alarm reason, quiet time and raw gas ticks
  webcfg_set_diag(reason_fn,raw_fn); get(h_silence,NULL); assert(SILENCED==c->alarm_quiet_min && strstr(OUT,"quiet for"));
  get(h_state,NULL); printf("state diag: %s\n",OUT);
  assert(strstr(OUT,"\"alarm_reason\":\"CO2 high: 1250 ppm\"")&&strstr(OUT,"\"voc_raw\":31234")&&!strstr(OUT,"nox_raw"));
  assert(strstr(OUT,"\"quiet_s\":")); dump("state_diag.json");
  // fork.6 settings: defaults, POST, clamping, backup marker
  settings_defaults(c); assert(c->brightness_min==SETTINGS_BRIGHTNESS_MIN_DEFAULT && c->alarm_quiet_min==ALARM_QUIET_DEFAULT_MIN && c->show_units);
  post("{\"brightness\":\"3\",\"brightness_min\":\"20\",\"show_units\":0,\"alarm_quiet_min\":\"9999\"}");
  assert(!OUTERR && c->brightness_min==20 && c->brightness==20 && !c->show_units && c->alarm_quiet_min==ALARM_QUIET_MAX_MIN);
  post("{\"brightness_min\":\"500\"}"); assert(c->brightness_min==SETTINGS_BRIGHTNESS_MIN_MAX && c->brightness>=c->brightness_min);
  post("{\"brightness_min\":\"0\",\"brightness\":\"0\"}"); assert(c->brightness_min==0 && c->brightness==1);
  get(h_backup,NULL); assert(strstr(OUT,"\"backup_of\":\"monitor-sen66\"")&&strstr(OUT,"\"show_units\":0")&&strstr(OUT,"\"alarm_quiet_min\":"));
  get(h_settings_get,NULL); assert(!OUTERR && strstr(OUT,"\"brightness_min\":0"));
  // a fork.5 NVS blob (ends at tapo_pass): the new fields take their defaults
  settings_defaults(c); c->brightness=126; size_t old=offsetof(settings_t,tapo_pass)+sizeof c->tapo_pass;
  memcpy(BLOB,c,old); BLOBN=old; HAVE_BLOB=1; HAVE_VER=1; VER=1; settings_load(); c=settings_get();
  assert(c->brightness==126 && c->brightness_min==SETTINGS_BRIGHTNESS_MIN_DEFAULT && c->show_units && c->alarm_quiet_min==ALARM_QUIET_DEFAULT_MIN);
  puts("fork.6 settings, state and migration OK");
  // fork.10: /api/printer passes the sign-in fields through; /api/sleep asks; stop/start
  { httpd_req_t r={0}; const char *b="{\"email\":\"b@x.com\",\"password\":\"p\\\"w d\",\"region\":1}";
    r.body=b; r.content_len=strlen(b); r.query="do=login"; h_printer_post(&r);
    assert(!strcmp(LAST_EM,"b@x.com") && !strcmp(LAST_PW,"p\"w d") && LAST_REG==1 && strstr(OUT,"\"step\":\"code\""));
    const char *b2="{\"code\":\"123456\"}"; httpd_req_t r2={0}; r2.body=b2; r2.content_len=strlen(b2); r2.query="do=code";
    h_printer_post(&r2); assert(!strcmp(LAST_CODE,"123456"));
    httpd_req_t r3={0}; r3.query="do=bogus"; h_printer_post(&r3); assert(strstr(OUT,"unknown action"));
    get(h_printer_get,NULL); assert(strstr(OUT,"\"conn\":\"off\""));
    post("{\"printer_monitoring\":1,\"bambu_region\":7}"); assert(c->printer_monitoring && c->bambu_region==0);
    get(h_settings_get,NULL); assert(strstr(OUT,"\"printer_monitoring\":1"));
    get(h_sleep,NULL); assert(OUTERR==500); // no callback yet
    webcfg_set_sleep(sleep_fn); get(h_sleep,NULL); assert(!OUTERR && SLEEPS==1 && strstr(OUT,"Touch the screen"));
    SLEEP_OK=false; get(h_sleep,NULL); assert(OUTERR==500);
    assert(webcfg_start(NULL)==ESP_OK); webcfg_stop(); webcfg_stop(); assert(STOPPED==1); assert(webcfg_start(NULL)==ESP_OK);
    get(h_state,NULL); assert(strstr(OUT,"\"heap_kb\":94") && !strstr(OUT,"noise") && !strstr(OUT,"\"mic\""));
    puts("fork.10 printer, sleep and state OK");
    // fork.10.2: refresh, fan settings, manual plug press, socket cap
    httpd_req_t r4={0}; r4.query="do=refresh"; h_printer_post(&r4); assert(REFRESHES==1);
    post("{\"fan_follows_printer\":1,\"fan_off_delay_min\":\"9999\"}"); assert(c->fan_follows_printer && c->fan_off_delay_min==SETTINGS_FAN_DELAY_MAX);
    get(h_settings_get,NULL); assert(strstr(OUT,"\"fan_follows_printer\":1")&&strstr(OUT,"\"fan_off_delay_min\":240"));
    settings_defaults(c); assert(!c->fan_follows_printer && c->fan_off_delay_min==15);
    MANUAL=-1; get(h_tapo,"do=status"); assert(MANUAL==-1); get(h_tapo,"do=off"); assert(MANUAL==0);
    puts("fork.10.2 refresh, fan settings and manual press OK"); }
  if(form){ settings_defaults(c); post(form); printf("browser form POST: %zu bytes -> %s (err %d)\n",strlen(form),OUT,OUTERR);
    // whatever came in, what is stored must be valid
    for(int m=0;m<AIR_METRIC_COUNT;m++){ const alarm_limits_t*l=alarm_rule_limits((air_metric_t)m); const alarm_rule_t*r=&c->alarm_rule[m];
      assert(r->off<r->on && r->on<=l->max && r->off>=l->min && !isnan(r->on) && !isnan(r->off)); }
    assert(c->alarm_beep_hz>=ALARM_BEEP_HZ_MIN && c->alarm_beep_hz<=ALARM_BEEP_HZ_MAX);
    assert(c->alarm_beep_on_ms>=ALARM_BEEP_MS_MIN && c->alarm_beep_off_ms<=ALARM_BEEP_MS_MAX);
    assert(c->alarm_ring_s>=ALARM_RING_S_MIN && c->alarm_ring_s<=ALARM_RING_S_MAX);
    assert(c->alarm_snooze_min>=1 && c->alarm_voc_rise>=1 && c->alarm_voc_rise_min>=1 && c->alarm_voc_rise_min<=10); }
  puts("web harness OK"); return 0; }
