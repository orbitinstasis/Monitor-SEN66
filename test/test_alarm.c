// Host unit test for main/alarm.c (no ESP-IDF needed).
// Build and run from the repo root:
//   gcc -std=c11 -Wall -Wextra -Werror -Imain test/test_alarm.c main/alarm.c main/air.c -lm -o /tmp/test_alarm && /tmp/test_alarm
#include "alarm.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
int main(void){
  alarm_hyst_t h={0};
  assert(alarm_hyst_update(&h,true,100,250,150)==ALARM_EV_NONE);
  assert(alarm_hyst_update(&h,true,260,250,150)==ALARM_EV_TRIGGER);
  assert(alarm_hyst_update(&h,true,200,250,150)==ALARM_EV_NONE);
  assert(alarm_hyst_update(&h,true,NAN,250,150)==ALARM_EV_NONE && h.active);
  assert(alarm_hyst_update(&h,true,140,250,150)==ALARM_EV_CLEAR);
  assert(alarm_hyst_update(&h,false,300,250,150)==ALARM_EV_NONE && !h.active);
  alarm_rise_t r; alarm_rise_reset(&r);
  int trig=-1,clr=-1;
  // flat 100 for 5 min, then +20 per minute
  for(uint32_t t=0;t<3600;t++){
    float v = t<300?100: 100+ (t-300)/3.0f; if(v>400)v=400;
    alarm_event_t e=alarm_rise_update(&r,true,v,t,100,600);
    if(e==ALARM_EV_TRIGGER&&trig<0)trig=t;
    if(e==ALARM_EV_CLEAR&&clr<0)clr=t;
  }
  printf("rise trigger at t=%d s (expect ~600), clear at t=%d s (plateau)\n",trig,clr);
  assert(trig>=590&&trig<=620);
  assert(clr>trig);
  // warm-up zero resets
  alarm_rise_reset(&r);
  for(uint32_t t=0;t<100;t++) alarm_rise_update(&r,true,0,t,100,600);
  assert(r.count==0);
  // slow drift: +100 over 30 min must not trigger with 10 min window
  alarm_rise_reset(&r); trig=-1;
  for(uint32_t t=0;t<1800;t++){ if(alarm_rise_update(&r,true,100+t/18.0f,t,100,600)==ALARM_EV_TRIGGER) trig=t; }
  printf("slow drift trigger: %d (expect -1)\n",trig); assert(trig==-1);
  // rule table: defaults, clamping, rounding, hysteresis repair
  alarm_rule_t a;
  for(int m=0;m<AIR_METRIC_COUNT;m++){ alarm_rule_default((air_metric_t)m,&a);
    assert(!alarm_rule_sanitize((air_metric_t)m,&a)); assert(a.off<a.on); }
  alarm_rule_default(AIR_CO2,&a); assert(a.enabled && a.on==1200 && a.off==1000);
  alarm_rule_default(AIR_NOX,&a); assert(!a.enabled);
  a=(alarm_rule_t){true,20,30}; assert(alarm_rule_sanitize(AIR_PM25,&a)); assert(a.on==20&&a.off==10);
  a=(alarm_rule_t){true,1,1}; alarm_rule_sanitize(AIR_PM25,&a); assert(a.off<a.on && a.off>=1);
  a=(alarm_rule_t){true,99999,-5}; alarm_rule_sanitize(AIR_CO2,&a); assert(a.on==5000&&a.off==400);
  a=(alarm_rule_t){true,NAN,NAN}; alarm_rule_sanitize(AIR_VOC,&a); assert(a.on==250&&a.off==150);
  a=(alarm_rule_t){true,26.55f,25.04f}; alarm_rule_sanitize(AIR_TEMP,&a); assert(fabsf(a.on-26.6f)<1e-4f&&fabsf(a.off-25.0f)<1e-4f);
  a=(alarm_rule_t){true,26.5f,26.5f}; alarm_rule_sanitize(AIR_TEMP,&a); assert(a.off<a.on);
  a=(alarm_rule_t){true,-50,-60}; alarm_rule_sanitize(AIR_TEMP,&a); assert(a.off<a.on&&a.off>=-10);
  assert(alarm_rule_limits((air_metric_t)AIR_METRIC_COUNT)==NULL);
  // sanitising twice changes nothing the second time (it runs on POST and
  // again in settings_save)
  { const float odd[][2]={{20,30},{1,1},{99999,-5},{26.55f,25.04f},{-50,-60},{0.04f,0.01f},{1200,1199.96f}};
    for(int m=0;m<AIR_METRIC_COUNT;m++) for(unsigned i=0;i<sizeof odd/sizeof odd[0];i++){
      a=(alarm_rule_t){true,odd[i][0],odd[i][1]}; alarm_rule_sanitize((air_metric_t)m,&a);
      assert(a.off<a.on); assert(!alarm_rule_sanitize((air_metric_t)m,&a)); } }
  puts("alarm tests OK"); return 0; }
