#include "cJSON.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
static const char *ws(const char *p){while(*p&&isspace((unsigned char)*p))p++;return p;}
static char *str(const char **pp){const char *p=*pp;if(*p!='"')return NULL;p++;char *o=malloc(strlen(p)+1),*q=o;
 while(*p&&*p!='"'){if(*p=='\\'&&p[1])p++;*q++=*p++;}*q=0;if(*p!='"'){free(o);return NULL;}*pp=p+1;return o;}
static cJSON *value(const char **pp,int depth);
static cJSON *container(const char **pp,int depth,int obj){const char *p=*pp+1;cJSON *n=calloc(1,sizeof *n),*last=NULL;
 n->type=obj?cJSON_ObjectT:cJSON_ArrayT;p=ws(p);if(*p==(obj?'}':']')){*pp=p+1;return n;}
 for(;;){p=ws(p);char *key=NULL;if(obj){key=str(&p);if(!key)goto bad;p=ws(p);if(*p!=':'){free(key);goto bad;}p=ws(p+1);}
  cJSON *v=value(&p,depth+1);if(!v){free(key);goto bad;}v->string=key;if(last)last->next=v;else n->child=v;last=v;p=ws(p);
  if(*p==','){p++;continue;}if(*p==(obj?'}':']')){*pp=p+1;return n;}goto bad;}
bad:cJSON_Delete(n);return NULL;}
static cJSON *value(const char **pp,int depth){const char *p=ws(*pp);if(depth>32)return NULL;cJSON *n;
 if(*p=='{'||*p=='['){n=container(&p,depth,*p=='{');if(n)*pp=p;return n;}
 n=calloc(1,sizeof *n);
 if(*p=='"'){n->type=cJSON_StringT;n->valuestring=str(&p);if(!n->valuestring){free(n);return NULL;}}
 else if(*p=='-'||isdigit((unsigned char)*p)){char *e;n->valuedouble=strtod(p,&e);n->valueint=n->valuedouble>=2147483647.0?2147483647:(n->valuedouble<=-2147483648.0?(-2147483647-1):(int)n->valuedouble); /* like real cJSON */n->type=cJSON_NumberT;p=e;}
 else if(!strncmp(p,"true",4)){n->type=cJSON_TrueT;p+=4;}else if(!strncmp(p,"false",5)){n->type=cJSON_FalseT;p+=5;}
 else if(!strncmp(p,"null",4)){n->type=cJSON_NullT;p+=4;}else{free(n);return NULL;}
 *pp=p;return n;}
cJSON *cJSON_Parse(const char *s){const char *p=ws(s);if(*p!='{')return NULL;cJSON *r=value(&p,0);if(r&&*ws(p)){cJSON_Delete(r);return NULL;}return r;}
void cJSON_Delete(cJSON *c){while(c){cJSON *n=c->next;cJSON_Delete(c->child);free(c->string);free(c->valuestring);free(c);c=n;}}
cJSON *cJSON_GetObjectItemCaseSensitive(const cJSON *o,const char *k){if(!o||o->type!=cJSON_ObjectT)return NULL;for(cJSON *i=o->child;i;i=i->next)if(i->string&&!strcmp(i->string,k))return i;return NULL;}
int cJSON_IsNumber(const cJSON *c){return c&&c->type==cJSON_NumberT;}
int cJSON_IsString(const cJSON *c){return c&&c->type==cJSON_StringT;}
int cJSON_IsBool(const cJSON *c){return c&&(c->type==cJSON_TrueT||c->type==cJSON_FalseT);}
int cJSON_IsTrue(const cJSON *c){return c&&c->type==cJSON_TrueT;}
int cJSON_IsArray(const cJSON *c){return c&&c->type==cJSON_ArrayT;}
int cJSON_IsObject(const cJSON *c){return c&&c->type==cJSON_ObjectT;}
void cJSON_InitHooks(cJSON_Hooks *h){(void)h;}
