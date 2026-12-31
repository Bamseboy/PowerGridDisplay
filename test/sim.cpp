#include <lvgl.h>
#include "ui.h"
#include "prices.h"
#include "modbus.h"
#include "manifest.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <math.h>
static lv_color_t fb[172*320], buf[172*40];
static void flush(lv_disp_drv_t*d,const lv_area_t*a,lv_color_t*c){for(int y=a->y1;y<=a->y2;y++)for(int x=a->x1;x<=a->x2;x++)fb[y*172+x]=*c++;lv_disp_flush_ready(d);}
static int px,py;static bool pressed;
static void rd(lv_indev_drv_t*,lv_indev_data_t*d){d->point.x=px;d->point.y=py;d->state=pressed?LV_INDEV_STATE_PR:LV_INDEV_STATE_REL;}
static void run(int ms){for(int i=0;i<ms;i+=5){lv_tick_inc(5);lv_timer_handler();}}
static void shot(const char*n){run(400);std::string f=std::string("./")+n+".ppm";FILE*o=fopen(f.c_str(),"wb");fprintf(o,"P6 172 320 255\n");for(auto&c:fb){uint32_t v=lv_color_to32(c);fputc(v>>16,o);fputc(v>>8,o);fputc(v,o);}fclose(o);}
static uint8_t area;static bool upd;static bool vat;static int bri;
static std::string day(int y,int mo,int d,int h0off,int n,const char*off,float(*f)(int)){std::string s="[";for(int i=0;i<n;i++){char b[256];auto T=[&](int q,char*o){sprintf(o,"%04d-%02d-%02dT%02d:%02d:00%s",y,mo,d,q/4,q%4*15,off);};char a[40],z[40];T(i,a);if(i==n-1)sprintf(z,"%04d-%02d-%02dT23:59:59%s",y,mo,d,off);else T(i+1,z);sprintf(b,"%s{\"SEK_per_kWh\":%.5f,\"EUR_per_kWh\":0.1,\"EXR\":11.2,\"time_start\":\"%s\",\"time_end\":\"%s\"}",i?",":"",f(i),a,z);s+=b;}return s+"]";}
static float f1(int i){return 0.9f+0.35f*sinf(i/96.f*4*M_PI-2)+0.05f*(i%4);}
static float f2(int i){return 0.35f+0.6f*sinf(i/96.f*4*M_PI-2);}
struct Mock{std::string in,out;size_t write(const uint8_t*p,size_t n){uint16_t ad=p[8]<<8|p[9],ct=p[10]<<8|p[11];std::string r((const char*)p,4);auto reg=[&](std::initializer_list<int>v){assert((int)v.size()==ct);r+=std::string("\0",1)+char(3+2*ct)+char(247)+char(4)+char(2*ct);for(int x:v){r+=char(x>>8);r+=char(x);}};
 if(ad==30005)reg({0xFFFF,0xFFFF-5299});else if(ad==30014)reg({783});else if(ad==30035)reg({0,12400,0,3200});else if(ad==30272)reg({0,4520});else r+=std::string("\0\3",2)+char(247)+char(0x84)+char(2);in+=r;return n;}
 size_t readBytes(uint8_t*o,size_t n){n=std::min(n,in.size());memcpy(o,in.data(),n);in.erase(0,n);return n;}};
int main(){
 setenv("TZ","CET-1CEST,M3.5.0,M10.5.0/3",1);tzset();
 static Model m;
 int n=parsePrices(day(2026,12,31,0,96,"+01:00",f1).c_str(),m.slots,0,MAX_SLOTS);printf("n=%d first=%d last=%d\n",n,m.slots[0].start,m.slots[n-1].start);
 assert(n==96&&m.slots[0].start==1798671600&&m.slots[0].start==dayStart(1798671600+5000,0));
 assert(parsePrices("[{\"SEK_per",m.slots,96,MAX_SLOTS)==-1&&parsePrices("",m.slots,96,MAX_SLOTS)==-1&&parsePrices("<html>{}",m.slots,96,MAX_SLOTS)==-1);
 Slot h[8];assert(parsePrices("[{\"SEK_per_kWh\":-0.5,\"time_start\":\"2025-06-01T00:00:00+02:00\",\"time_end\":\"2025-06-01T01:00:00+02:00\"}]",h,0,8)==4&&h[3].sek==-0.5f);
 Slot c[12];for(int i=0;i<12;i++)c[i]={i*900,i==0?0.f:i<4?5.f:1.f};assert(cheapest(c,0,12,8)==4&&cheapest(c,0,7,8)==-1);
 assert(dayStart(1792879200+3600,1)-dayStart(1792879200+3600,0)==25*3600); // 25 okt 2026
 m.nSlots=96;Mock k;assert(sigenRead(k,m.sigen,[](int){}));auto&s=m.sigen;printf("grid %.1f soc %.1f pv %.1f ess %.1f load %.1f\n",s.grid,s.soc,s.pv,s.ess,s.load);
 assert(fabs(s.grid+5.3)<.01&&fabs(s.soc-78.3)<.01&&fabs(s.load-3.9)<.01&&s.hasPvToday&&!s.hasLoadToday);
 Manifest mf;std::string sh(64,'a');auto J=[&](std::string v,std::string z,std::string h){return "{\"version\": "+v+", \"size\": "+z+", \"sha256\": \""+h+"\"}";};
 assert(parseManifest(J("3","1582688",sh).c_str(),mf)&&mf.version==3&&mf.size==1582688&&sh==mf.sha256);
 assert(!parseManifest(J("3","9999999",sh).c_str(),mf)&&!parseManifest(J("3","100","abc").c_str(),mf)&&!parseManifest(J("x","100",sh).c_str(),mf)&&!parseManifest("404: Not Found",mf));
 if(FILE*f=fopen(getenv("APP_BIN")?:"","rb")){uint8_t h[64];assert(fread(h,1,64,f)==64&&isAppImage(h,64)&&!isAppImage(h,20));fclose(f);f=fopen(getenv("USB_BIN"),"rb");assert(f&&fread(h,1,64,f)==64&&!isAppImage(h,64));fclose(f);puts("filkoll");}
 lv_init();static lv_disp_draw_buf_t db;lv_disp_draw_buf_init(&db,buf,NULL,172*40);static lv_disp_drv_t dd;lv_disp_drv_init(&dd);dd.hor_res=172;dd.ver_res=320;dd.flush_cb=flush;dd.draw_buf=&db;lv_disp_drv_register(&dd);
 static lv_indev_drv_t id;lv_indev_drv_init(&id);id.type=LV_INDEV_TYPE_POINTER;id.read_cb=rd;lv_indev_drv_register(&id);
 uiInit({[](uint8_t a){area=a;},[](bool v){vat=v;},[](uint8_t b){bri=b;},[]{upd=true;}});
 time_t now=1798671600+8*3600+47*60;
 strcpy(m.apSsid,"Elpris-A1B2");strcpy(m.apPass,"48210573");m.net=Net::Portal;uiUpdate(m,now);shot("0portal");
 m.net=Net::Online;strcpy(m.ip,"192.168.1.57");strcpy(m.cfg.sigenIp,"192.168.1.20");m.ota=Ota::Available;m.otaVersion=3;
 uiUpdate(m,now);shot("1pris");
 // svep
 auto swipe=[&]{px=140;py=200;pressed=true;run(30);for(;px>30;px-=10)run(10);pressed=false;run(600);};
 swipe();shot("2sol");swipe();shot("3dag");
 n=parsePrices(day(2027,1,1,0,96,"+01:00",f2).c_str(),m.slots,96,MAX_SLOTS);assert(n==96);m.nSlots=192;
 uiUpdate(m,now);shot("4dag2");swipe();shot("5inst");
 auto tap=[&](int x,int y){px=x;py=y;pressed=true;run(60);pressed=false;run(100);};
 tap(66,57);assert(area==2);tap(120,125);assert(vat);tap(137,175);assert(bri==80);
 tap(86,270);assert(upd);
 uiGoHome();run(1000);uiUpdate(m,now+17*3600);shot("6neg");
 m.nSlots=96;uiUpdate(m,now+9*3600+1800);shot("7kort");
 Model e;e.net=Net::Connecting;uiUpdate(e,1000);shot("8tom");uiShowPage(1);shot("9tom");
 puts("OK");}
