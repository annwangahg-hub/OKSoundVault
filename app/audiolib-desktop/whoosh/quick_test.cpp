// Standalone C++17 regression for the offline path. Run with assertions enabled.
#include "engine.hpp"
#include "print_master.hpp"
#include <cassert>
using namespace whoosh_print;

double contrast(const Track& x,int hit){
 double head=0,tail=0;
 for(int i=0;i<960;i++){
  auto energy=[](Frame f){return f.l*f.l+f.r*f.r;};
  head+=energy(x[hit+i]);tail+=energy(x[hit+4800+i]);
 }
 return 10*log10(head/tail);
}
void testRecordedContact(){
 auto v=defaults();v[PASSAT]=48;v[IMPACTSHIFT]=7.5;v[MASS]=55;v[SPEEDP]=100;
 int n=57600,hit=int(n*(v[PASSAT]+v[IMPACTSHIFT])*.01);
 Track a(n),b(n);
 Sample w;w.hz=48000;w.v.resize(24000);w.side.resize(24000);
 bool ignition=true;
 assert(!recordedContact(a,w,v,.5,&ignition)&&!ignition);
 for(int i=0;i<24000;i++){
  double t=i/48000.;
  double burst=i>=4800?.18*exp(-(t-.1)/.024):0.;
  w.v[i]=.12*sin(tau*176*t)+burst*sin(tau*2750*t);
  w.side[i]=.02*sin(tau*250*t);
 }
 assert(abs(textureOnset(w)-4800)<300);
 assert(recordedContact(a,w,v,.5));
 assert(contrast(a,hit)>4.);
 for(int i=0;i<hit-864;i++)assert(a[i].l==0.&&a[i].r==0.);
 // Reversing both source polarities must invert the entire contact,
 // including its low body. An unrelated synthesized oscillator would fail.
 for(auto& f:w.v)f=-f;
 for(auto& f:w.side)f=-f;
 assert(recordedContact(b,w,v,.5));
 for(int i=0;i<n;i++){
  assert(abs(a[i].l+b[i].l)<1.e-10&&abs(a[i].r+b[i].r)<1.e-10);
 }
}
// A louder isolated ping must not outrank a sustained rise in the recording.
void testContactTexture(){
 Sample w;w.hz=48000;w.v.resize(28800);
 for(int i=0;i<int(w.v.size());i++){
  double t=i/48000.;
  double ping=(i>=4800&&i<5184)?.32:0.;
  double swell=i>=14400&&i<21600?.16:.014;
  w.v[i]=swell*(sin(tau*180*t)+.14*sin(tau*1060*t))+ping*sin(tau*3230*t);
 }
 int anchor=textureOnset(w);
 assert(anchor>14400-1200&&anchor<14400+600);
 // Attenuate a persistent narrow line, without moving the low body or
 // changing relative stereo polarity. Repeat away from the original pitch.
 for(double hz:{1875.,2820.,5125.}){
  Track x(14400);
  for(int i=0;i<int(x.size());i++){
   double t=i/48000.,low=.14*sin(tau*170*t),ring=.1*cos(tau*hz*t);
   x[i]={low+ring,low-ring};
  }
  softenContactRinging(x,0,int(x.size()));
  double residual=0.;
  for(int i=1024;i<int(x.size())-1024;i++){
   assert(abs(.5*(x[i].l+x[i].r)-.14*sin(tau*170*i/48000.))<1.e-4);
   residual+=pow(.5*(x[i].l-x[i].r),2);
  }
  assert(residual<.02*.005*(x.size()-2048));
 }
}
// A short crack over steady broadband activity should open into a swell.
// An isolated impulse in silence must not manufacture a tail.
void testContactSwell(){
 constexpr int center=1200,first=center-864,n=21600;
 Track bed(n),empty(n),out(n),inverted(n);
 out[center+997]={.94,.73};
 assert(isolatedContactPeak(out,center,n));
 assert(!isolatedContactPeak(out,center,center+2000));
 assert(!sustainedContact(out,empty,empty,first,center,n,.16,.5));
 assert(out[center+997].l==.94);
 U seed=707u;
 for(int i=first;i<n;i++){
  double t=i/48000.;
  double x=.009*sin(tau*164*t)+.003*sin(tau*412*t)+.0015*noise(seed);
  bed[i]={x,.9*x};
 }
 assert(!isolatedContactPeak(bed,center,n));
 bed[center+997]=out[center+997];
 assert(sustainedContact(out,bed,flightLow(bed,100.),first,center,n,.16,.5));
 assert(!isolatedContactPeak(out,center,n));
 for(auto& f:bed)scale(f,-1.);
 assert(sustainedContact(inverted,bed,flightLow(bed,100.),first,center,n,.16,.5));
 double first25=0.,held=0.,total=0.;
 for(int i=0;i<n;i++){
  auto f=out[i];
  assert(abs(inverted[i].l+f.l)<1.e-11&&abs(inverted[i].r+f.r)<1.e-11);
  if(i<first)assert(f.l==0.&&f.r==0.);
  double e=f.l*f.l+f.r*f.r;
  if(i>=center&&i<center+1200)first25+=e;
  if(i>=center+1200&&i<center+7200)held+=e;
  total+=e;
 }
 // The approved broad front carries about a quarter of this fixture's
 // energy. Most must remain in the burn, with an audible tail past 150 ms.
 assert(first25>.20*total&&first25<.27*total);
 assert(held>.65*total&&held<.75*total);
 assert(total-held-first25>.035*total);
 assert(out.back().l==0.&&out.back().r==0.);
}
// Exercise the faster pressure rise on a continuous low/mid bed with
// a little broadband detail. A stronger hit must retain a substantial tail.
void testContactPressure(){
 constexpr int center=1200,first=center-864,n=21600;
 Track source(n),soft(n),strong(n);
 U seed=4242u;
 for(int i=first;i<n;i++){
  double t=(i-center)/48000.;
  double x=.06*sin(tau*78*t)+.03*sin(tau*205*t)+.012*sin(tau*590*t)+.002*noise(seed);
  source[i]={x,x};
 }
 auto sub=flightLow(source,100.);
 assert(sustainedContact(soft,source,sub,first,center,n,.16,.2));
 assert(sustainedContact(strong,source,sub,first,center,n,.16,.8));
 auto band=flightLow(strong,110.),quiet=flightLow(soft,110.);
 auto mean=[&](const Track& x,int a,int b){
  double sum=0.;
  for(int i=center+a*48;i<center+b*48;i++)sum+=x[i].l*x[i].l;
  return sum/(48.*(b-a));
 };
 assert(mean(band,0,50)>mean(quiet,0,50)*1.20);
 assert(mean(strong,0,50)>mean(strong,70,140));
 assert(mean(strong,70,140)>.20*mean(strong,0,50));
 assert(mean(strong,280,380)<.25*mean(strong,70,140));
 assert(!isolatedContactPeak(strong,center,n));
 for(auto f:strong)assert(f.l==f.r&&isfinite(f.l));
}
void testContactPlacement(){
 const int n=16800,hit=4800;
 Track x(n),left(n),right(n),quiet(n);
 for(int i=0;i<n;i++){
  double t=i/48000.;
  double y=sin(tau*1100*t);
  if(i>=hit&&i<hit+9600)x[i]={y,y};
  left[i]={y,.45*y};right[i]={.45*y,y};
 }
 Track a=x,b=x,c=x,d=x;
 double ratio=placeContact(a,left,hit,1.);
 assert(ratio>0.&&abs(ratio-placeContact(b,right,hit,1.))<1.e-9);
 placeContact(c,quiet,hit,1.);
 placeContact(d,left,hit,0.);
 double l=0.,r=0.,lt=0.,rt=0.;
 for(int i=0;i<n;i++){
  assert(c[i].l==x[i].l&&c[i].r==x[i].r);
  assert(d[i].l==x[i].l&&d[i].r==x[i].r);
  assert(abs(a[i].l-b[i].r)<1.e-10&&abs(a[i].r-b[i].l)<1.e-10);
  if(i<hit||i>=hit+9600)assert(a[i].l==0.&&a[i].r==0.);
  if(i<hit+2400){l+=a[i].l*a[i].l;r+=a[i].r*a[i].r;}
  if(i>hit+7200){lt+=a[i].l*a[i].l;rt+=a[i].r*a[i].r;}
 }
 // Start within 0.25 dB of center, even for a strongly panned flight.
 // Let the release travel a little farther along the same path.
 assert(r>0.&&l>r&&10.*log10(l/r)<.25);
 assert(rt>0.&&lt/rt>l/r&&10.*log10(lt/rt)<2.5);
 // A stereo recording can be biased even when the flight is centered.
 // Recover a steady center with channel gains, preserving stereo polarity.
 Track offset=x;
 for(auto& f:offset)f.r*=-1.5;
 assert(placeContact(offset,x,hit,1.)>0.);
 for(int i=hit;i<hit+9600;i++){
  assert(abs(offset[i].l+offset[i].r)<1.e-10);
  assert(abs(offset[i].l-sqrt(1.5)*x[i].l)<1.e-10);
 }
}
void testGeneratedContact(){
 auto v=defaults();v[PASSAT]=48;v[IMPACTSHIFT]=7.5;v[MASS]=55;v[SPEEDP]=100;
 int n=57600,hit=int(n*(v[PASSAT]+v[IMPACTSHIFT])*.01);
 Track x(n);
 defineContact(x,v,.5);
 assert(peakOf(x)==0.);
 for(int i=0;i<n;i++){
  double a=.2*sin(tau*50.*i/48000.);
  x[i]={a,-a};
 }
 defineContact(x,v,.5);
 double mono=0.,stereo=0.;
 for(int i=0;i<hit;i++)assert(x[i].l==0.&&x[i].r==0.);
 for(int i=hit;i<hit+2400;i++){
  auto f=x[i];
  mono+=.25*(f.l+f.r)*(f.l+f.r);
  stereo+=.5*(f.l*f.l+f.r*f.r);
 }
 assert(mono>.8*stereo&&contrast(x,hit)>8.);
}
void testSidechain(){
 Params v=defaults();v[SOLO]=0;
 for(int j=0;j<8;j++)v[at(j,MUTE)]=0;
 const int n=48000,hit=24000;
 Accents parts;
 for(auto& x:parts)x.resize(n);
 parts[1][hit]={0.,-.8}; // right channel only
 Track wind(n,{.1,-.1});
 parts[0]=parts[2]=parts[3]=wind;
 assert(reaperDuck(wind,parts,v,0).empty());
 auto curve=reaperDuck(wind,parts,v,4);
 assert(!curve.empty()&&curve.size()<80);
 double depth=0;
 for(auto [time,gain]:curve){
  if(time==.5)depth=-20*log10(gain);
  if(time<.492)assert(gain==1.);
  if(time>.95)assert(gain>.99);
 }
 assert(depth>3.9&&depth<=4.);
 for(int k:{0,2,3})assert(parts[k][hit].l==.1);
 assert(wind[hit].l==.1&&parts[1][hit].r==-.8);
 printf("REAPER envelope %.2f dB, %d points, dry motion and hit unchanged\n",depth,int(curve.size()));
 parts[1][hit]={};
 assert(reaperDuck(wind,parts,v,12).empty());
}
void testProject(){
 Params v=defaults();v[SOLO]=0;v[PASSAT]=48;v[IMPACTSHIFT]=10;
 for(int j=0;j<8;j++)v[at(j,MUTE)]=j!=1&&j!=6;
 auto project=[&](int mode){
  FILE* f=tmpfile();assert(f);
  writeQuickRpp(f,v,mode,mode==2?DuckCurve{{0,1},{.58,.63}}:DuckCurve{},48000);
  rewind(f);string out;int c;
  while((c=fgetc(f))!=EOF)out+=char(c);
  fclose(f);return out;
 };
 auto hybrid=project(2);
 assert(hybrid.find("MARKER 1 0.480000000")!=string::npos);
 assert(hybrid.find("MARKER 2 0.580000000")!=string::npos);
 assert(hybrid.find("01_Body.wav")!=string::npos&&hybrid.find("01_Punch.wav")!=string::npos);
 assert(hybrid.find("01_Mix.wav")==string::npos);
 assert(hybrid.find("<VOLENV2")<hybrid.find("01_Body.wav"));
 assert(hybrid.find("<VOLENV2",hybrid.find("01_Body.wav"))==string::npos);
 v[at(6,MUTE)]=1;
 auto clean=project(0);
 assert(clean.find("MARKER 2")==string::npos&&clean.find("Punch")==string::npos);
 v[at(6,MUTE)]=0;v[at(1,MUTE)]=1;
 auto impact=project(1);
 assert(impact.find("MARKER 1")==string::npos&&impact.find("Body")==string::npos);
}
void testStableSpace(){
 const int n=48000;
 Track path(n);
 vector<double> side(n);
 for(int i=0;i<n;i++){
  double t=i/48000.,m=.25*sin(tau*640.*t);
  double pan=.4*tanh(6.*(t-.5));
  path[i]={m*(1.-pan),m*(1.+pan)};
  side[i]=m*.13*sin(tau*28.*t)+.06*sin(tau*1750.*t);
 }
 auto same=path;
 addStableSpace(same,vector<double>(n,0.));
 for(int i=0;i<n;i++)assert(path[i].l==same[i].l&&path[i].r==same[i].r);
 auto result=path;
 addStableSpace(result,side);
 double before=0.,after=0.,width=0.;
 for(int i=0;i<n;i++){
  auto [l,r]=path[i];auto [a,b]=result[i];
  assert(isfinite(a)&&isfinite(b)&&abs(a+b-l-r)<1.e-12);
  if(i<4800||i>=n-4800)continue;
  double t=i/48000.,key=(l+r)*sin(tau*28.*t);
  before+=key*side[i];after+=key*(b-r);
  width+=(b-r)*sin(tau*1750.*t);
 }
 assert(abs(after)<.6*abs(before));
 assert(width>.8*.06*.5*(n-9600));
}
void testFlightSide(){
 Track x(12000);
 auto silent=[](const vector<double>& detail){
  for(double v:detail)assert(isfinite(v)&&abs(v)<1.e-10);
 };
 silent(flightSide(x));
 for(int i=0;i<int(x.size());i++){
  double m=.4*sin(tau*i*340./48000.);
  x[i]={m,m};
 }
 silent(flightSide(x));
 // An offset in channel gain alone must not produce a wider image.
 for(auto& f:x)f.r*=.75;
 silent(flightSide(x));
 for(auto& f:x)f.r=-f.l;
 silent(flightSide(x));
 for(int i=0;i<int(x.size());i++){
  double m=.4*sin(tau*i*340./48000.);
  double s=.025*sin(tau*i*560./48000.);
  x[i]={m-s,m+s};
 }
 auto detail=flightSide(x);
 for(auto& f:x)swap(f.l,f.r);
 auto flipped=flightSide(x);
 double energy=0.;
 for(int i=0;i<int(x.size());i++){
  assert(isfinite(detail[i])&&abs(detail[i]+flipped[i])<1.e-10);
  energy+=detail[i]*detail[i];
 }
 assert(energy>1.&&detail.front()==0.&&detail.back()==0.);
}
void testDirectSweep(){
 // Native 192 kHz input, exported at 48 kHz. Check the top octave and
 // rejection just above Nyquist without relying on loudness normalization.
 Sample s;s.hz=192000;s.v.resize(16384);
 auto response=[&](double hz){
  for(int i=0;i<int(s.v.size());i++)s.v[i]=float(sin(tau*hz*i/s.hz));
  double old=0.,hq=0.;
  for(int i=0;i<2400;i++){
   double t=3500.375+4*i; // Stay clear of the source edge fades.
   double a=sampleAt(s,t,4.,0,int(s.v.size()));
   double b=sampleAt<56>(s,t,4.,0,int(s.v.size()));
   old+=a*a;hq+=b*b;
  }
  printf("192k to 48k %.0f Hz: %.2f / %.2f dB\n",hz,10*log10(old/1200.),10*log10(hq/1200.));
  return sqrt(hq/1200.);
 };
 assert(abs(response(20000.)-1.)<.001);
 assert(response(24200.)<.0003);
}
void testBassDirection(){
 int n=48000,center=n/2;double nearTime=.051,beta=.31;
 Track x(n);
 for(int i=0;i<n;i++){
  double a=tau*i/48000.;
  double m=.25*sin(120.*a);
  double pan=.82*passPoint((i-center)/48000.,nearTime,beta).pan;
  double side=m*pan/(1.+sqrt(1.-pan*pan))+.10*sin(140.*a)+.04*sin(3100.*a);
  x[i]={m-side,m+side};
 }
 auto y=x;
 alignFlightBass(y,center,nearTime,beta,.82);
 double bass=0.,detail=0.;
 for(int i=0;i<n;i++){
  assert(abs(x[i].l+x[i].r-y[i].l-y[i].r)<1.e-12);
  double a=tau*i/48000.;
  double delta=y[i].l-x[i].l;
  bass+=delta*sin(140.*a);detail+=delta*sin(3100.*a);
 }
 assert(bass>.80*.10*n*.5);
 assert(abs(detail)<.14*.04*n*.5);
}
void testContinuousFlight(){
 const int n=48000,center=n/2;
 Track x(n);
 continuousFlight(x,center,.197);
 assert(peakOf(x)==0.);
 // A ringing high partial with a 4 ms secondary hit on the way out.
 for(int i=0;i<n;i++){
  double t=(i-center)/48000.,hit=(t-.095)/.004;
  double a=.04*exp(-10.*t*t)*(1.+12.*exp(-hit*hit))*sin(tau*3400.*t);
  x[i]={a,.65*a};
 }
 auto prominence=[&](){
  double peak=0,bed=0;
  for(int k=-240;k<240;k++){
   auto p=[&](int frame){return x[frame+k].l*x[frame+k].l;};
   peak+=p(center+4560);
   bed+=.5*(p(center+3360)+p(center+5760));
  }
  return peak/bed;
 };
 double original=prominence();
 continuousFlight(x,center,.197);
 assert(original>20.&&prominence()<original*.25);
 assert(peakOf(x)>.01);
 for(auto f:x)assert(isfinite(f.l)&&abs(.65*f.l-f.r)<1.e-9);
}
void testRingingPass(){
 Params v=defaults();v[SOLO]=0;v[PASSAT]=48;v[SPEEDP]=100;v[MASS]=55;
 v[PAN]=82;v[DOP]=92;v[at(1,KEY)]=0;v[at(1,MUTE)]=0;
 auto w=make_shared<Sample>();w->hz=48000;
 for(int i=0;i<120000;i++){
  double t=i/48000.-.35;
  w->v.push_back(t<0?0.:exp(-2*t)*(.55*sin(tau*110*t)+.08*sin(tau*1755*t)));
 }
 array<Audio,8> src{};src[1]=w;
 Track body(57600);Accents out;
 assert(cleanSweep(body,out,v,src,0));
 auto power=[&](int ms,int end,bool left){
  double e=0;
  for(int i=48*ms;i<48*end;i++){
   double a=left?body[i].l:body[i].r;e+=a*a;
  }
  return e;
 };
 assert(power(260,360,true)>power(520,620,true)*.02);
 assert(power(300,480,true)>power(300,480,false));
 assert(power(680,900,false)>power(680,900,true));
 assert(peakOf(body)>0 && peakOf(soloBus(body,out,v,true))==0.);
}
void testFlightControls(){
 // Changing the curve changes approach/release speed continuously. Test the
 // derivative used by the anti-alias kernel, including maximum Doppler.
 for(int dir:{0,1,2,3})for(int curve:{-100,0,100})for(bool ring:{false,true}){
  QuickFlight flight{dir,curve,true};
  auto read=[&](double t,double dop){
   return readFlight(t,flight.travel(t,.2),flight,ring,.2,.08,.32*dop,.052,.335*dop);
  };
  assert(abs(read(0.,1.).time)<1.e-12);
  double last=-10.;
  for(int k=-400;k<=400;k++){
   double t=k*.001,h=1.e-6;
   auto dry=read(t,0.),p=read(t,1.38);
   assert(abs(dry.time-t)<1.e-12&&dry.rate==1.);
   assert(p.time>last&&p.rate>0.&&isfinite(p.rate));
   assert(abs((read(t+h,1.38).time-read(t-h,1.38).time)/(2*h)-p.rate)<1.e-7);
   if(dir==2)assert(p.rate>=1.&&p.pan==0.);
   if(dir==3)assert(p.rate<=1.&&p.pan==0.);
   last=p.time;
  }
  auto a=flight.travel(-.2,.2),b=flight.travel(.2,.2);
  if(curve)assert((b.speed-a.speed)*curve>0.);
 }
}
void testQuickTiming(){
 for(int speed:{50,100,200})for(int fps:{0,24,25,30,50,60})for(int m:{0,50,100}){
  auto v=defaults();v[SPEEDP]=speed;
  int rate=fps?fps:1000;
  for(int count:{(240*rate+999)/1000,rate*4})for(int offset:{-150,45,150}){
   setQuickTiming(v,m,offset,count,fps);
   double ms=lengthMs(v),actual=ms*v[IMPACTSHIFT]*.01;
   assert(int(48*ms+.5)==48000*count/rate);
   double hit=ms*(180+3*m)*.001+actual;
   assert(hit>=2.-1.e-8&&hit<=ms-2.+1.e-8);
   int first=max(-150,2-count*(180+3*m)/rate);
   int last=min(150,count*(820-3*m)/rate-2);
   assert(abs(actual-clamp(offset,first,last))<1.e-8);
  }
  setQuickTiming(v,m,45,0,fps);
  assert(lengthMs(v)==120000./speed);
 }
}
void testPassPoint(){
 for(double beta:{0.,.15,.335}){
  double last=-1.;
  for(int ms=-500;ms<=500;++ms){
   double t=ms*.001,h=.051;
   auto point=passPoint(t,h,beta);
   assert(point.pan>last&&point.rate>0.&&point.proximity<=1.);
   assert(abs(point.time+beta*(hypot(h,point.time)-h)-t)<1.e-10);
   double rate=(passPoint(t+1.e-6,h,beta).time-passPoint(t-1.e-6,h,beta).time)/2.e-6;
   assert(abs(rate-point.rate)<1.e-7);
   last=point.pan;
  }
 }
}
void testImpactMaterial(){
 constexpr int n=48000,h=2880;
 Track x(n);
 using impact_body::process;
 assert(!process(x,h,.5,.55,1.));
 assert(!process(x,-1,.5,.55,1.));
 assert(!process(x,n-20,.5,.55,1.));
 for(int i=h;i<n;i++)x[i].l=x[i].r=.3*sin(tau*76.*i/48000);
 auto original=x;
 assert(!process(x,h,.5,.55,1.));
 for(int i=0;i<n;i++)assert(x[i].l==original[i].l&&x[i].r==original[i].r);
 for(int i=h;i<n;i++)x[i].l=x[i].r=.1*sin(tau*200.*i/48000);
 auto y=impact_body::lower(x,h);
 int rising=0;
 for(int i=12000;i<36000;i++)rising+=y[i].l<=0&&y[i+1].l>0;
 assert(abs(rising-50)<=1&&peakOf(y)>.02);
 for(int i=h;i<n;i++){
  double z=.1*sin(tau*1269.*i/8192.);
  x[i].l+=z;x[i].r-=z;
 }
 auto ring=x;impact_body::deRing(ring,h);
 auto sidePower=[](const Track&w){
  double sum=0;
  for(int i=8000;i<20000;i++)sum+=pow(w[i].l-w[i].r,2.);
  return sum;
 };
 double delta=10*log10(sidePower(ring)/sidePower(x));
 assert(delta < -6.);
 auto a=x,b=x;
 assert(process(a,h,.5,.55,1.)&&process(b,h,.5,.55,1.));
 for(int i=0;i<n;i++){
  assert(isfinite(a[i].l)&&isfinite(a[i].r));
  assert(a[i].l==b[i].l&&a[i].r==b[i].r);
  if(i<h-48)assert(a[i].l==0.&&a[i].r==0.);
 }
 for(int v:{0,50,100})for(int hit:{0,48,2399,n-3200}) {
  auto c=x;process(c,hit,.5,v*.01,.5+.015*v);
  for(auto f:c)assert(isfinite(f.l)&&isfinite(f.r));
 }
 printf("PASS: 200 Hz -> %d Hz. Persistent upper-bin ring %.2f dB. Repeatable PCM, bass bypass, edge times and silence OK.\n",rising*2,delta);
 // Exercise source analysis, quiet fallback, one-sided sources and exact
 // repeatability without depending on the user's recordings.
 Sample synthetic;synthetic.hz=48000;synthetic.v.resize(480);
 assert(impact_burst::texture(synthetic,1.).empty());
 synthetic.v.resize(48000);
 assert(impact_burst::texture(synthetic,1.).empty());
 uint32_t state=429;
 for(auto& sample:synthetic.v){
  state=state*1664525u+1013904223u;
  sample=float((double(state)/4294967296.-.5)*.6);
 }
 auto burst=impact_burst::texture(synthetic,1.);
 assert(burst.size()==31000&&peakOf(burst)>.01);
 assert(impact_body::level(burst,0,impact_burst::pre+18*48)==0.);
 assert(impact_body::level(burst,impact_burst::pre+460*48,31000)==0.);
 for(int sampleRate:{22050,48000,96000}){
  synthetic.hz=sampleRate;
  if(sampleRate==96000)synthetic.side=synthetic.v; // left silent
  Track flight(n),punch(n),mix(n);
  for(int i=0;i<n;i++){
   double wind=.07*sin(tau*612*i/48000.);
   double p=i>=h?.22*exp((h-i)/5500.)*sin(tau*76*(i-h)/48000.):0.;
   flight[i]={wind,wind};punch[i]={p,p};mix[i]={wind+p,wind+p};
  }
  auto original=punch;
  impact_burst::render(mix,punch,synthetic,h,.5,1.,.55,1.,0.,.87);
  double change=0.;
  for(int i=0;i<n;i++){
   assert(abs(punch[i].l+flight[i].l-mix[i].l)<1.e-10);
   assert(abs(punch[i].r+flight[i].r-mix[i].r)<1.e-10);
   change+=abs(punch[i].l-original[i].l);
  }
  assert(change>.01);
  assert(gainFor(mix,.87)>.999999&&gainFor(punch,.87)>.999999);
 }
 // An already loud flight requires independent punch attenuation.
 Track wind(n),hot(n);
 for(int i=0;i<n;i++){
  double a=.13*sin(tau*113*i/48000.),b=.92*sin(tau*997*i/48000.);
  wind[i]={a,.5*a};hot[i]={b,.8*b};
 }
 double g=impact_burst::safeGain(wind,hot,.87);
 assert(g>0&&g<1.);
 for(int i=0;i<n;i++){scale(hot[i],g);wind[i].l+=hot[i].l;wind[i].r+=hot[i].r;}
 assert(gainFor(wind,.87)>.999999&&gainFor(hot,.87)>.999999);
 printf("PASS: burst envelope, mono, silent left, multiple rates, protected wind, peak and rolling loudness.\n");
 // Repeated high peaks, not a sustained loud/bright source, trip the detector.
 Track chatter(31000);
 for(auto& f:chatter)f={.025,-.025};
 assert(impact_burst::chatter(chatter)==0.);
 for(int j=impact_burst::pre+48*68;j<impact_burst::pre+48*305;j+=48*50)
  for(int i=j;i<j+480;i++)chatter[i]={.28,.18};
 auto risk=impact_burst::chatter(chatter);
 assert(risk>.9);
 auto bins=impact_burst::spectrum(chatter),copy=bins;
 impact_burst::disperseRattle(copy,0.);
 assert(copy==bins);
 impact_burst::disperseRattle(copy,risk);
 for(size_t i=0;i<copy.size();i++)assert(abs(abs(copy[i])-abs(bins[i]))<1.e-9);
 assert(bins!=copy);
 printf("PASS: stable inputs bypass rattle control, repeating clicks trigger it, magnitude preserved.\n");
 // A material profile must ignore recording gain and isolated sharp peaks.
 using impact_burst::Colour;
 vector<double> power(32769,1.);
 Colour dark,bright,louder,oneRing;
 for(size_t i=0;i<power.size();i++)power[i]=1./pow(i+10.,2.);
 dark.observe(power);
 for(double& p:power)p*=100.;
 louder.observe(power);
 power[2600]=1.e6;
 oneRing.observe(power);
 fill(power.begin(),power.end(),.0001);
 bright.observe(power);
 auto darkDb=dark.gains(0.),brightDb=bright.gains(0.);
 for(size_t i=0;i<5;i++){
  assert(isfinite(darkDb[i])&&isfinite(brightDb[i]));
  assert(abs(darkDb[i]-louder.gains(0.)[i])<1.e-8);
  assert(abs(louder.gains(0.)[i]-oneRing.gains(0.)[i])<.03);
 }
 assert(darkDb[0]>darkDb[4]+3.);
 assert(brightDb[4]>brightDb[0]+3.);
 assert(brightDb[2]<=2.25&&brightDb[3]<=2.25);
 assert(bright.gains(1.)[4]<brightDb[4]);
 printf("PASS: gain-independent profiles, bright vs dark separation, narrow-line rejection, upper-mid caps.\n");
}

int main(){
 testImpactMaterial();
 testRecordedContact();
 testContactTexture();
 testContactSwell();
 testContactPressure();
 testContactPlacement();
 testGeneratedContact();
 testDirectSweep();
 testBassDirection();
 testContinuousFlight();
 testStableSpace();
 testFlightSide();
 testPassPoint();
 testFlightControls();
 testQuickTiming();
 testRingingPass();
 testProject();
 testSidechain();
 assert(quickTiming(0,200).minimum()==-106);
 assert(quickTiming(0,100).minimum()==-150);
 for(int m=0;m<=100;m++)for(int speed=50;speed<=200;speed++){
  int lo=quickTiming(m,speed).minimum();
  double base=(21600.+360.*m)/speed;
  assert(lo>=-150&&base+lo>=2.&&(lo==-150||base+lo<3.));
  assert(base+150.<120000./speed);
 }
 array<Audio,8> src{};
 auto w=make_shared<Sample>();w->hz=48000;
 for(int i=0;i<96000;i++){
  w->v.push_back(.27*sin(tau*92*i/48000)+.15*sin(tau*1440*i/48000));
  w->side.push_back(.08*sin(tau*3120*i/48000));
 }
 src.fill(w);
 // Changing the movement source must not replace the frozen strike input.
 QuickMix frozen;frozen.strike=src;
 auto other=make_shared<Sample>(*w);
 for(auto&f:other->v)f=-f;
 src.fill(other);
 assert(frozen.strike[1]==w&&src[1]!=frozen.strike[1]);
 // Render in Impact mode with the same frozen hit and a different Body.
 auto isolated=[&](const QuickMix& locked){
  auto v=defaults();v[LAYERED]=1;v[at(1,TYPE)]=8;v[CHARACTER]=50;
  v[SOLO]=0;v[FXOFF]=1;v[PASSAT]=18;
  for(int j=0;j<8;j++)v[at(j,MUTE)]=j!=6;
  array<Track,9> tracks;tracks[8].resize(28800);tracks[1].resize(28800);
  Accents parts;
  finish(tracks,v,&parts,{},src[1].get(),&src,0,0.,.5,1,0.,&locked);
  return tracks[8];
 };
 auto held=isolated(frozen),changed=isolated(QuickMix{});
 src.fill(w);
 auto original=isolated(frozen);
 assert(peakOf(held)>0.);
 double delta=0;
 for(size_t i=0;i<held.size();i++){
  assert(held[i].l==original[i].l&&held[i].r==original[i].r);
  delta+=abs(held[i].l-changed[i].l);
 }
 assert(delta>1.);
 src.fill(w);
 for(int mode:{0,1,2})for(int speed:{50,100,200}){
  Params v=defaults();
  v[LAYERED]=1;v[at(1,TYPE)]=8;v[CHARACTER]=50;v[SOLO]=0;
  v[PASSAT]=mode==1?18:48;v[SPEEDP]=speed;v[MASS]=55;v[FXOFF]=1;
  for(int j=0;j<8;j++)v[at(j,MUTE)]=!((mode!=1&&j==1)||(mode!=0&&j==6));
  int n=57600*100/speed,hit=int(n*v[PASSAT]*.01);
  array<Track,9> tracks;tracks[8].resize(n);tracks[1].resize(n);
  for(int i=0;i<n;i++)tracks[1][i]={w->v[i%96000],w->v[i%96000]};
  Accents parts;
  QuickMix quick;quick.strike=src;
  finish(tracks,v,&parts,{},w.get(),&src,0,0.,mode?.5:0.,mode,mode==1?0.:1.,&quick);
  auto wind=soloBus(tracks[1],parts,v,false),hits=soloBus(tracks[1],parts,v,true);
  if(mode==2){
   assert(peakOf(wind)>.0001&&peakOf(hits)>.0001);
   assert(peakOf(wind)<=.870001&&peakOf(hits)<=.870001);
  }
  auto& x=tracks[8];
  assert(peakOf(x)>.001&&peakOf(x)<=.870001);
  assert(maxEnergy(x)<=pow(10.,(-12.+.691)/10.));
  for(int i=0;i<n;i++){
   assert(abs(wind[i].l+hits[i].l-x[i].l)<1e-8);
   assert(abs(wind[i].r+hits[i].r-x[i].r)<1e-8);
   Frame sum=tracks[1][i];
   for(int k=0;k<7;k++)if(audible(v,layerIds[k])){
    sum.l+=parts[k][i].l;sum.r+=parts[k][i].r;
   }
   assert(abs(x[i].l-sum.l)<1e-8&&abs(x[i].r-sum.r)<1e-8);
  }
  if(mode==1){
   auto dry=motionStrike(src,v,0,n,.5,true);
   printf("%d%% attack/tail %.2f -> %.2f dB\n",speed,contrast(dry,hit),contrast(x,hit));
   assert(contrast(x,hit)>contrast(dry,hit)+2);
  }
 }
}
