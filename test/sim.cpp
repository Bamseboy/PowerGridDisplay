#include <lvgl.h>
#include "ui.h"
#include "prices.h"
#include "modbus.h"
#include "manifest.h"
#include "charge.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <functional>
#include <math.h>
static lv_color_t fb[172*320], buf[172*40];
static void flush(lv_disp_drv_t*d,const lv_area_t*a,lv_color_t*c){for(int y=a->y1;y<=a->y2;y++)for(int x=a->x1;x<=a->x2;x++)fb[y*172+x]=*c++;lv_disp_flush_ready(d);}
static int px,py;static bool pressed;
static void rd(lv_indev_drv_t*,lv_indev_data_t*d){d->point.x=px;d->point.y=py;d->state=pressed?LV_INDEV_STATE_PR:LV_INDEV_STATE_REL;}
static void run(int ms){for(int i=0;i<ms;i+=5){lv_tick_inc(5);lv_timer_handler();}}
static void shot(const char*n){run(400);std::string f=std::string("./")+n+".ppm";FILE*o=fopen(f.c_str(),"wb");fprintf(o,"P6 172 320 255\n");for(auto&c:fb){uint32_t v=lv_color_to32(c);fputc(v>>16,o);fputc(v>>8,o);fputc(v,o);}fclose(o);}
static uint8_t area;static int chg=-1;static bool upd;static bool vat;static int bri;
static std::string day(int y,int mo,int d,int h0off,int n,const char*off,float(*f)(int)){std::string s="[";for(int i=0;i<n;i++){char b[256];auto T=[&](int q,char*o){sprintf(o,"%04d-%02d-%02dT%02d:%02d:00%s",y,mo,d,q/4,q%4*15,off);};char a[40],z[40];T(i,a);if(i==n-1)sprintf(z,"%04d-%02d-%02dT23:59:59%s",y,mo,d,off);else T(i+1,z);sprintf(b,"%s{\"SEK_per_kWh\":%.5f,\"EUR_per_kWh\":0.1,\"EXR\":11.2,\"time_start\":\"%s\",\"time_end\":\"%s\"}",i?",":"",f(i),a,z);s+=b;}return s+"]";}
static float f1(int i){return 0.9f+0.35f*sinf(i/96.f*4*M_PI-2)+0.05f*(i%4);}
static float f2(int i){return 0.35f+0.6f*sinf(i/96.f*4*M_PI-2);}
struct Mock{std::string in,out;size_t write(const uint8_t*p,size_t n){uint16_t ad=p[8]<<8|p[9],ct=p[10]<<8|p[11];std::string r((const char*)p,4);auto reg=[&](std::initializer_list<int>v){assert((int)v.size()==ct);r+=std::string("\0",1)+char(3+2*ct)+char(247)+char(4)+char(2*ct);for(int x:v){r+=char(x>>8);r+=char(x);}};
 if(ad==30005)reg({0xFFFF,0xFFFF-5299});else if(ad==30014)reg({783});else if(ad==30035)reg({0,12400,0,3200});else if(ad==30272)reg({0,4520});else r+=std::string("\0\3",2)+char(247)+char(0x84)+char(2);in+=r;return n;}
 size_t readBytes(uint8_t*o,size_t n){n=std::min(n,in.size());memcpy(o,in.data(),n);in.erase(0,n);return n;}};
// En låtsas-Shelly: rätt svar, egen timer, och går att koppla ur.
struct FakeShelly{bool on=false,up=true;long timer=0,maxTimer=1e9;int cmds=0;Shelly operator()(const char*p,bool&o){if(!up)return Shelly::NoContact;
 if(const char*t=strstr(p,"timer=");t&&atol(t+6)>maxTimer)return Shelly::Refused;
 if(strstr(p,"turn=")){cmds++;on=strstr(p,"turn=on");const char*t=strstr(p,"timer=");timer=t?atol(t+6):0;}else assert(!strcmp(p,"/relay/0"));o=on;return Shelly::Ok;}};
static void testCharge(){
 static Slot s[MAX_SLOTS];const time_t D=1798671600;const int H=3600; // 31 dec 2026 00:00
 int n=parsePrices(day(2026,12,31,0,96,"+01:00",f1).c_str(),s,0,MAX_SLOTS);
 ChargeState c;
 // före kl. 13: ingen plan, reservtimmarna 01-06 gäller
 chargeTick(c,s,n,D+12*H);assert(c.night==0&&chargeWindow(D+12*H).start==D+19*H&&chargeWindow(D+12*H).hours==11);
 for(int h=0;h<30;h++)assert(chargePlanned(c,D+h*H)==((h>=1&&h<6)||(h>=25&&h<30)));
 // priser per timme 19..05: billigast 20, 23, 01, 02, 03
 float p[11]={5,1,4,4.5,.5f,6,.2f,-.1f,.3f,3,3.5f};
 for(int i=0;i<96;i++){s[96+i]={(int32_t)(D+24*H+i*900),9};}
 n=192;for(int h=0;h<11;h++)for(int q=0;q<4;q++)s[(19+h)*4+q].sek=p[h];
 chargeTick(c,s,n,D+14*H);assert(c.night==D+19*H&&c.mask==((1<<1)|(1<<4)|(1<<6)|(1<<7)|(1<<8)));
 int cnt=0;for(int m=0;m<24*60;m++)cnt+=chargePlanned(c,D+(12*60+m)*60);assert(cnt==300);
 assert(chargeOff(c,D+14*H)==D+21*H&&chargeNextOn(c,D+14*H)==D+20*H&&chargeNextOn(c,D+20*H)==D+23*H&&chargeOff(c,D+25*H+5)==D+28*H);
 assert(chargeOff(c,D+28*H)==D+30*H&&chargeNextOn(c,D+28*H)==0);
 // planen ligger fast genom natten, även utan priser (omstart)
 int32_t mask=c.mask;for(int m=0;m<11*60;m++)chargeTick(c,s,0,D+19*H+m*60);assert(c.mask==mask&&c.night==D+19*H);
 // sent påslagen: bara timmar som är kvar
 ChargeState l;chargeTick(l,s,n,D+26*H+1800);assert(l.mask==((1<<8)|(1<<9)|(1<<10)));
 // lucka i priserna ger ingen plan
 ChargeState g;assert(!makePlan(s,96+20,D+14*H,g));
 // natten då sommartiden börjar är en timme kortare
 assert(chargeWindow(D+(86*24+20)*H).hours==10); // 27 mars 2027 20:00
 // styrning
 FakeShelly f;ShellyCtl k;Charger ch;ch.st=c;auto go=[&](time_t t,bool a=true){chargeTick(ch.st,s,n,t);Shelly r=k.step(std::ref(f),ch,a,t);ch.link=r;return r;};
 go(D+14*H);assert(!f.on&&!f.cmds);
 go(D+20*H);assert(f.on&&f.timer==H+60&&f.cmds==1);go(D+20*H+10);assert(f.cmds==1);
 go(D+21*H);assert(!f.on&&f.cmds==2);
 // manuell start mellan passen: stängs av när nästa pass tar slut
 chargeManual(ch.st,true,D+21*H+600);go(D+21*H+600);assert(f.on&&ch.st.manual==MANUAL_ON&&ch.st.until==D+24*H);
 go(D+23*H+60);assert(f.on);go(D+24*H);assert(!f.on&&!ch.st.manual);
 // manuellt stopp under ett pass: nästa pass går som vanligt
 go(D+25*H);assert(f.on);chargeManual(ch.st,false,D+25*H+60);go(D+25*H+60);assert(!f.on);go(D+27*H);assert(!f.on);go(D+28*H);assert(!f.on&&!ch.st.manual);
 // start efter sista passet: av kl. 06
 chargeManual(ch.st,true,D+28*H+60);go(D+28*H+60);assert(f.on);go(D+30*H);assert(!f.on);
 // Shelly-appen slår på: manuell start. Tappad kontakt vid avstängning: försöker igen.
 k=ShellyCtl();ch=Charger();ch.st=c;f=FakeShelly();go(D+14*H);f.on=true;go(D+14*H+10);assert(f.on&&ch.st.manual==MANUAL_ON&&f.timer==4*H);
 f.up=false;assert(go(D+21*H)==Shelly::NoContact&&f.on&&k.pending(ch,true,D+21*H));f.up=true;go(D+21*H+30);assert(!f.on);
 // omstart mitt på dagen med Shellyn på: stängs av. Under ett pass: timern ställs om.
 k=ShellyCtl();ch=Charger();ch.st=c;f.on=true;go(D+15*H);assert(!f.on);k=ShellyCtl();f.on=true;f.timer=0;go(D+20*H+60);assert(f.on&&f.timer==H);
 // utan automatik: rör inget, men knappen fungerar
 k=ShellyCtl();ch=Charger();f=FakeShelly();f.on=true;auto off=[&](time_t t){k.step(std::ref(f),ch,false,t);};
 off(D+15*H);assert(f.on&&ch.on&&!f.cmds);chargeManual(ch.st,false,D+15*H);off(D+15*H);assert(!f.on&&!ch.st.manual);
 chargeManual(ch.st,true,D+15*H);off(D+15*H);assert(f.on&&!f.timer);off(D+22*H);assert(f.on&&f.cmds==2);
 // lång manuell start: kort timer som förnyas, och aldrig hinner gå ut
 k=ShellyCtl();ch=Charger();ch.st=c;f=FakeShelly();f.maxTimer=4*H;go(D+14*H);chargeManual(ch.st,true,D+14*H+60);
 long ends=0;int was=f.cmds;for(time_t t=D+14*H+60;t<D+21*H;t+=10){assert(go(t)==Shelly::Ok&&f.on);if(f.cmds!=was){ends=t+f.timer;was=f.cmds;}assert(ends>t+H/2||ends==D+21*H+60);}
 assert(f.cmds<=4&&ends==D+21*H+60);go(D+21*H);assert(!f.on);
 // nekar Shellyn timern startar den ändå
 k=ShellyCtl();f=FakeShelly();f.maxTimer=0;go(D+20*H);assert(f.on&&!f.timer);go(D+21*H);assert(!f.on);
 // enstaka missar syns inte, men fyra i rad gör det
 k=ShellyCtl();Shelly v=Shelly::Ok;for(int i=0;i<3;i++){v=k.settle(Shelly::NoContact,v);assert(v==Shelly::Ok&&k.waitMs()==1500);}
 v=k.settle(Shelly::NoContact,v);assert(v==Shelly::NoContact&&k.waitMs()==5000);for(int i=0;i<20;i++)v=k.settle(Shelly::NoContact,v);assert(k.waitMs()==30000);
 v=k.settle(Shelly::Ok,v);assert(v==Shelly::Ok&&k.waitMs()==10000);assert(k.settle(Shelly::Refused,v)==Shelly::Refused);
 puts("laddning");}
// Sidorna som webbsidan visar. Koden för uppladdning får inte finnas med.
static std::string svgs(const Model&m){std::string s;for(int i=0;i<UI_PAGES;i++)uiSvg(i,s);assert(s.find(m.apPass)==std::string::npos);return s;}
int main(){
 setenv("TZ","CET-1CEST,M3.5.0,M10.5.0/3",1);tzset();
 testCharge();
 static Model m;
 int n=parsePrices(day(2026,12,31,0,96,"+01:00",f1).c_str(),m.slots,0,MAX_SLOTS);printf("n=%d first=%d last=%d\n",n,m.slots[0].start,m.slots[n-1].start);
 assert(n==96&&m.slots[0].start==1798671600&&m.slots[0].start==dayStart(1798671600+5000,0));
 assert(parsePrices("[{\"SEK_per",m.slots,96,MAX_SLOTS)==-1&&parsePrices("",m.slots,96,MAX_SLOTS)==-1&&parsePrices("<html>{}",m.slots,96,MAX_SLOTS)==-1);
 Slot h[8];assert(parsePrices("[{\"SEK_per_kWh\":-0.5,\"time_start\":\"2025-06-01T00:00:00+02:00\",\"time_end\":\"2025-06-01T01:00:00+02:00\"}]",h,0,8)==4&&h[3].sek==-0.5f);
 Slot c[12];for(int i=0;i<12;i++)c[i]={i*900,i==0?0.f:i<4?5.f:1.f};assert(cheapest(c,0,12,8)==4&&cheapest(c,0,7,8)==-1);
 {static Slot s[192];time_t d=1798671600;for(int i=0;i<192;i++)s[i]={(int32_t)d+i*900,2.f};bool tm;auto at=[&](int q,float p){for(int i=q;i<q+8;i++)s[i].sek=p;};
  at(8,0.1f);at(48,0.5f);at(72,0.8f);at(96+8,0.1f);at(96+60,0.3f); // natt, 12, 18, imorgon natt, imorgon 15
  auto B=[&](int n,double h){return bestDaytime(s,n,d+(time_t)(h*3600),&tm);};
  assert(B(192,3)==48&&!tm);assert(B(192,12)==48);assert(B(192,12.2)==48);          // natten räknas inte, pågående kvart gör det
  assert(B(192,14)==72&&!tm);assert(B(192,20.1)==80&&!tm);assert(B(192,22)==88&&!tm); // passerat hoppas över, sista möjliga 22-24
  assert(B(192,22.01)==96+60&&tm);assert(B(96,22.5)==-1&&tm);assert(B(0,12)==-1);
  s[32].sek=s[33].sek=-9;assert(B(192,3)==32);}                                      // 08:00 är första starten
 assert(dayStart(1792879200+3600,1)-dayStart(1792879200+3600,0)==25*3600); // 25 okt 2026
 m.nSlots=96;Mock k;assert(sigenRead(k,m.sigen,[](int){}));auto&s=m.sigen;printf("grid %.1f soc %.1f pv %.1f ess %.1f load %.1f\n",s.grid,s.soc,s.pv,s.ess,s.load);
 assert(fabs(s.grid+5.3)<.01&&fabs(s.soc-78.3)<.01&&fabs(s.load-3.9)<.01&&s.hasPvToday&&!s.hasLoadToday);
 Manifest mf;std::string sh(64,'a');auto J=[&](std::string v,std::string z,std::string h){return "{\"version\": "+v+", \"size\": "+z+", \"sha256\": \""+h+"\"}";};
 assert(parseManifest(J("3","1582688",sh).c_str(),mf)&&mf.version==3&&mf.size==1582688&&sh==mf.sha256);
 assert(!parseManifest(J("3","9999999",sh).c_str(),mf)&&!parseManifest(J("3","100","abc").c_str(),mf)&&!parseManifest(J("x","100",sh).c_str(),mf)&&!parseManifest("404: Not Found",mf));
 if(FILE*f=fopen(getenv("APP_BIN")?:"","rb")){uint8_t h[64];assert(fread(h,1,64,f)==64&&isAppImage(h,64)&&!isAppImage(h,20));fclose(f);f=fopen(getenv("USB_BIN"),"rb");assert(f&&fread(h,1,64,f)==64&&!isAppImage(h,64));fclose(f);puts("filkoll");}
 assert(isTestBranch("main")&&isTestBranch("claude/project-thread-lsuh7a"));for(const char*x:{"","fb20fa38437d9912c53abffbd218cffa6adb4ea9","refs/pull/1/head","claude/","claude/../x","claude/a?b","claude/a b"})assert(!isTestBranch(x));
 float w=-1;assert(parsePower("{\"relays\":[{\"ison\":true}],\"emeters\":[{\"power\":-2712.55,\"reactive\":5.1,\"pf\":0.00,\"voltage\":231.8,\"is_valid\":true},{\"power\":3.10,\"reactive\":9.00}],\"x\":{\"power\":9}}",w)&&fabs(w-2712.55)<.01);
 assert(!parsePower("{\"meters\":[{\"power\":1}]}",w)&&!parsePower("{\"emeters\":[]}",w)&&!parsePower("",w));
 lv_init();static lv_disp_draw_buf_t db;lv_disp_draw_buf_init(&db,buf,NULL,172*40);static lv_disp_drv_t dd;lv_disp_drv_init(&dd);dd.hor_res=172;dd.ver_res=320;dd.flush_cb=flush;dd.draw_buf=&db;lv_disp_drv_register(&dd);
 static lv_indev_drv_t id;lv_indev_drv_init(&id);id.type=LV_INDEV_TYPE_POINTER;id.read_cb=rd;lv_indev_drv_register(&id);
 uiInit({[](uint8_t a){area=a;},[](bool v){vat=v;},[](uint8_t b){bri=b;},[](bool v){chg=v;},[]{upd=true;}});
 time_t now=1798671600+8*3600+47*60;
 strcpy(m.apSsid,"Elpris-A1B2");strcpy(m.apPass,"48210573");m.net=Net::Portal;uiUpdate(m,now);shot("0portal");
 m.net=Net::Online;strcpy(m.ip,"192.168.1.57");strcpy(m.cfg.sigenIp,"192.168.1.20");m.ota=Ota::Available;m.otaVersion=3;
 uiUpdate(m,now);shot("1pris");
 // svep
 auto swipe=[&]{px=140;py=200;pressed=true;run(30);for(;px>30;px-=10)run(10);pressed=false;run(600);};
 swipe();shot("2bil_tom");strcpy(m.cfg.shellyIp,"192.168.1.30");m.charger.link=Shelly::Ok;uiUpdate(m,now);shot("2bil_vantar");
 swipe();shot("3sol");swipe();shot("4dag");
 n=parsePrices(day(2027,1,1,0,96,"+01:00",f2).c_str(),m.slots,96,MAX_SLOTS);assert(n==96);m.nSlots=192;
 chargeTick(m.charger.st,m.slots,192,now+6*3600);assert(m.charger.st.night);
 uiUpdate(m,now);shot("4dag2");swipe();shot("5inst");
 auto tap=[&](int x,int y){px=x;py=y;pressed=true;run(60);pressed=false;run(100);};
 tap(66,57);assert(area==2);tap(120,125);assert(vat);tap(137,175);assert(bri==80);
 tap(86,270);assert(upd);
 {Charger k=m.charger;uiShowPage(1);uiUpdate(m,now+6*3600);shot("6bil_plan");tap(86,267);assert(chg==1);
 time_t t=chargeNextOn(m.charger.st,now+6*3600)+600;m.charger.on=true;m.charger.hasPower=true;m.charger.watt=0;uiUpdate(m,t);shot("6bil_full");m.charger.watt=2712;uiUpdate(m,t);shot("6bil_pa");tap(86,267);assert(chg==0);
 m.charger=Charger();m.charger.link=Shelly::NoContact;m.nSlots=96;uiUpdate(m,now+11*3600);shot("6bil_reserv");
 m.charger.link=Shelly::Ok;m.charger.schedule=true;m.cfg.chargeAuto=false;uiUpdate(m,now);shot("6bil_man");m.cfg.chargeAuto=true;m.charger.link=Shelly::Refused;m.charger.code=400;uiUpdate(m,now);shot("6bil_fel");m.nSlots=192;m.charger=k;}
 uiUpdate(m,now+6*3600);{std::string s=svgs(m);size_t n=0,most=0;for(size_t p=0;(p=s.find("<svg",p))!=s.npos;p++)n++;assert(n==UI_PAGES);
 for(const char*x:{"kr/kWh","LADDAR I NATT","SOLCELLER","IMORGON","Version "})assert(s.find(x)!=s.npos);
 for(int i=0;i<UI_PAGES;i++){std::string p;uiSvg(i,p);most=std::max(most,p.size());}printf("svg %zu byte, största sidan %zu\n",s.size(),most);
 FILE*f=fopen("skarmar.html","w");fputs(s.c_str(),f);fclose(f);
 for(int i=0;i<UI_PAGES;i++){uiShowPage(i);shot(("w"+std::to_string(i)).c_str());}}
 // knapparna från webbsidan: rätt knapp, men bara om texten stämmer
 {uiShowPage(0);auto press=[&](int pg,const char*t){std::string p;uiSvg(pg,p);size_t e=p.find(std::string(">")+t+"</text></g>");assert(e!=p.npos);int k=atoi(p.c_str()+p.rfind("data-k='",e)+8);assert(!uiPress(pg,k,"fel"));return uiPress(pg,k,t);};
 area=0;chg=-1;upd=false;int b=m.cfg.brightness;assert(press(4,"SE3")&&area==3);assert(press(4,"Inkl.")&&vat);assert(press(4,"Exkl.")&&!vat);assert(press(4,"–")&&bri==b-10);uiUpdate(m,now+6*3600);assert(press(4,"+")&&bri==b+10);uiUpdate(m,now+6*3600);
 assert(press(4,"Installera version 3")&&upd);assert(press(1,"Starta laddning")&&chg==1);for(int k=-1;k<60;k++)assert(!uiPress(0,k,""));assert(!uiPress(5,0,"")&&!uiPress(-1,0,""));
 Model q=m;q.cfg.shellyIp[0]=0;uiUpdate(q,now);std::string p;uiSvg(1,p);assert(p.find("data-k")==p.npos);}
 uiGoHome();run(1000);uiUpdate(m,now+17*3600);shot("7neg");uiUpdate(m,now+14*3600);shot("7kvall");
 m.nSlots=96;uiUpdate(m,now+9*3600+1800);shot("8kort");
 Model e;e.net=Net::Connecting;uiUpdate(e,1000);shot("9tom");uiShowPage(1);shot("9tom2");
 puts("OK");}
