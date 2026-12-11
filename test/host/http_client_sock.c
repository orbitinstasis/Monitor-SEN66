#include "esp_http_client.h"
#include <arpa/inet.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
struct esp_http_client { esp_http_client_config_t cfg; char host[64]; int port; char path[256]; char hdrs[3072];
  int fd; int status; long clen; long got; char pre[16384]; int pre_n, pre_pos; };
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *cfg){
  struct esp_http_client *c=calloc(1,sizeof *c); c->cfg=*cfg; c->fd=-1; c->port=80;
  const char *u=cfg->url; if(strncmp(u,"http://",7)) {free(c);return NULL;} u+=7;
  const char *sl=strchr(u,'/'); size_t hl=sl?(size_t)(sl-u):strlen(u); char hp[96]; snprintf(hp,sizeof hp,"%.*s",(int)hl,u);
  char *colon=strchr(hp,':'); if(colon){*colon=0;c->port=atoi(colon+1);} snprintf(c->host,sizeof c->host,"%s",hp);
  snprintf(c->path,sizeof c->path,"%s",sl?sl:"/"); return c; }
esp_err_t esp_http_client_set_header(esp_http_client_handle_t c,const char*k,const char*v){
  size_t n=strlen(c->hdrs); snprintf(c->hdrs+n,sizeof c->hdrs-n,"%s: %s\r\n",k,v); return ESP_OK; }
esp_err_t esp_http_client_open(esp_http_client_handle_t c,int len){
  struct addrinfo hints={0},*res; hints.ai_family=AF_INET; hints.ai_socktype=SOCK_STREAM; char ps[8]; snprintf(ps,sizeof ps,"%d",c->port);
  if(getaddrinfo(c->host,ps,&hints,&res))return ESP_FAIL; c->fd=socket(AF_INET,SOCK_STREAM,0);
  struct timeval tv={c->cfg.timeout_ms/1000,(c->cfg.timeout_ms%1000)*1000}; setsockopt(c->fd,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof tv);
  if(connect(c->fd,res->ai_addr,res->ai_addrlen)){freeaddrinfo(res);return ESP_FAIL;} freeaddrinfo(res);
  char req[4096]; int n=snprintf(req,sizeof req,"%s %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\nContent-Length: %d\r\n%s\r\n",
    c->cfg.method==HTTP_METHOD_GET?"GET":"POST",c->path,c->host,len,c->hdrs);
  return send(c->fd,req,n,0)==n?ESP_OK:ESP_FAIL; }
int esp_http_client_write(esp_http_client_handle_t c,const char*b,int len){ return (int)send(c->fd,b,len,0); }
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c){
  int n=0; char *end=NULL; while(n<(int)sizeof c->pre-1){int r=(int)recv(c->fd,c->pre+n,sizeof c->pre-1-n,0); if(r<=0)break; n+=r; c->pre[n]=0; if((end=strstr(c->pre,"\r\n\r\n")))break;}
  if(!end)return -1; *end=0; c->pre_n=n; c->pre_pos=(int)(end-c->pre)+4;
  if(sscanf(c->pre,"HTTP/%*s %d",&c->status)!=1)return -1; c->clen=-1;
  char *line=strstr(c->pre,"\r\n"); while(line){ line+=2; char *nl=strstr(line,"\r\n"); if(nl)*nl=0; char *col=strchr(line,':');
    if(col){*col=0; char *v=col+1; while(*v==' ')v++; if(!strcasecmp(line,"Content-Length"))c->clen=atol(v);
      if(c->cfg.event_handler){esp_http_client_event_t e={0}; e.event_id=HTTP_EVENT_ON_HEADER; e.client=c; e.user_data=c->cfg.user_data; e.header_key=line; e.header_value=v; c->cfg.event_handler(&e);} }
    line=nl; }
  return c->clen<0?0:c->clen; }
int esp_http_client_get_status_code(esp_http_client_handle_t c){return c->status;}
int esp_http_client_read(esp_http_client_handle_t c,char*b,int len){
  if(c->clen>=0&&c->got>=c->clen)return 0; int avail=c->pre_n-c->pre_pos; int r;
  if(avail>0){r=avail<len?avail:len; memcpy(b,c->pre+c->pre_pos,r); c->pre_pos+=r;} else { r=(int)recv(c->fd,b,len,0); if(r<=0)return r; }
  if(c->clen>=0&&c->got+r>c->clen)r=(int)(c->clen-c->got); c->got+=r; return r; }
esp_err_t esp_http_client_close(esp_http_client_handle_t c){ if(c->fd>=0)close(c->fd); c->fd=-1; return ESP_OK; }
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c){ free(c); return ESP_OK; }
