#pragma once
#include <deque>
#include <future>
#include "third_party/stretch/signalsmith-stretch.h"

// Offline, 48 kHz stereo. Apply identical mastering to the preview and the RPP.
namespace whoosh_print {
using Track=vector<Frame>;
using pass_detail::Bin;
double peakOf(const Track&x){
 double p=0;
 for(auto f:x)p=max(p,max(abs(f.l),abs(f.r)));
 return p;
}
void scale(Frame&f,double g){f.l*=g;f.r*=g;}

// Centred Hann smoothing via three sliding sums, including zero-padded edges.
vector<double> smooth(const vector<double>&x,int r,bool signedValues=false){
 int n=int(x.size());
 vector<double> y(n);
 double sum=0;Bin z=0,step=polar(1.,-tau/(2*r));
 for(int i=-r;i<n;i++){
  if(i>r){double old=x[i-r-1];sum-=old;z+=old;}
  z*=step;
  if(i+r<n){double next=x[i+r];sum+=next;z-=next;}
  if(i>=0){
   double value=(sum+z.real())/(2*r);
   y[i]=signedValues?value:max(0.,value);
  }
 }
 return y;
}
void control(Track& x,int span,int radius,double threshold){
 int n=int(x.size());deque<pair<int,double>> q;
 vector<double> gain(n);
 for(int i=0;i<n+span;i++){
  if(i<n){
   double level=max(abs(x[i].l),abs(x[i].r));
   while(!q.empty()&&q.back().second<=level)q.pop_back();
   q.emplace_back(i,level);
  }
  while(q.front().first<i-2*span)q.pop_front();
  if(i>=span)gain[i-span]=min(1.,threshold/max(1.e-10,q.front().second));
 }
 auto env=smooth(gain,radius);
 for(int i=0;i<n;i++)scale(x[i],env[i]);
}
void tone(Track&x,bool finish){
 int n=1;while(n<int(x.size())+4096)n*=2;
 vector<Bin> a(n);
 for(size_t i=0;i<x.size();i++)a[i]={x[i].l,x[i].r};
 pass_detail::fft(a,false);
 for(int i=0;i<=n/2;++i){
  double hz=max(1.,48000.*i/n);
  auto bell=[&](double fc,double width){
   double u=log2(hz/fc)/width;return exp(-.5*u*u);
  };
  double db=finish?(-1.6*bell(315,.62)-2.2*bell(2550,.65)-1.1*bell(6300,.6)):
                    (1.8*bell(195,.88)+2.3*bell(1800,1.45));
  double g=pow(10.,db/20.);
  if(finish)g/=sqrt(1.+pow(52./hz,6));
  a[i]*=g;if(i&&i<n/2)a[n-i]*=g;
 }
 pass_detail::fft(a,true);
 for(size_t i=0;i<x.size();i++)x[i]={a[i].real(),a[i].imag()};
}
vector<double> energy(const Track&x){
 vector<double> e;e.reserve(x.size());
 for(auto f:x)e.push_back(.5*(f.l*f.l+f.r*f.r));
 return smooth(e,1056);
}
// Linked high-band control. Symmetric FIR keeps the pass time unchanged.
void focusPass(Track& x,double pass){
 const int n=int(x.size());
 if(n<16)return;
 vector<double> bright(n),full(n);
 Track air(n);
 for(int i=0;i<n;i++){
  Frame low{};
  constexpr int weights[]={1,8,28,56,70,56,28,8,1};
  for(int k=-4;k<=4;k++){
   auto f=x[clamp(i+k,0,n-1)];
   low.l+=weights[k+4]*f.l;low.r+=weights[k+4]*f.r;
  }
  auto& h=air[i];h={x[i].l-low.l/256.,x[i].r-low.r/256.};
  bright[i]=h.l*h.l+h.r*h.r;
  full[i]=x[i].l*x[i].l+x[i].r*x[i].r;
 }
 auto fast=smooth(bright,240),slow=smooth(bright,1440);
 auto bed=smooth(full,720);
 double floorPower=*max_element(bed.begin(),bed.end())*1e-6+1e-18;
 for(int i=0;i<n;i++){
  double dt=(i-pass*n)/48000.;
  double u=dt/(dt<0?.021:.016);
  double focus=exp(-.5*u*u);
  double spike=sat((fast[i]/(slow[i]+floorPower)-1.35)*.48);
  double brightMix=sat(fast[i]/(bed[i]+floorPower)*15.);
  double trim=(.10+.23*spike+.09*brightMix+.09*(1.-focus));
  x[i].l-=trim*air[i].l;x[i].r-=trim*air[i].r;
  double shoulder=exp(-.5*pow(dt/.086,2));
  scale(x[i],exp2((5.6*focus-1.7*shoulder)/6.020599913));
 }
}
void dynamicClean(Track&x,double pass){
 double peak=peakOf(x);if(peak<1.e-8)return;
 int n=int(x.size());
 for(auto&f:x)scale(f,.82/peak);
 tone(x,false);
 for(int i=0;i<n;i++){
  double dt=i/double(n)-pass+.005;
  double u=dt/(dt<0?.158333333:.134722222);
  scale(x[i],pow(10.,(1.+6.*exp(-.5*u*u))/20.));
 }
 // The saturated signal drives the detector only. Keep the audio path linear.
 Track detector=x;
 control(detector,145,124,1.72);control(detector,45,41,1.46);control(detector,15,12,1.32);
 for(auto&f:detector)f={tanh(1.18*f.l),tanh(1.18*f.r)};
 auto before=energy(x),after=energy(detector);
 for(int i=0;i<n;i++)scale(x[i],sqrt((after[i]+1.e-10)/(before[i]+1.e-10)));
 tone(x,true);
 {
  // Linked, short crest. Reduce the shoulders without hard gating.
  auto env=smooth(energy(x),1680);
  double mx=*max_element(env.begin(),env.end());
  for(int i=0;i<n;i++){
   double dt=i/48000.-pass*n/48000.;
   double u=dt/(dt<0?.029:.023);
   scale(x[i],pow(10.,(3.6*exp(-.5*u*u)-2.3*min(1.,abs(dt)/.072)*env[i]/max(1e-18,mx))/20.));
  }
  focusPass(x,pass);
  double e=0,top=0;
  for(int i=0;i<n;i++){
   auto energyAt=[&](int j){return .5*(x[j].l*x[j].l+x[j].r*x[j].r);};
   e+=energyAt(i);if(i>=19200)e-=energyAt(i-19200);
   top=max(e,top);
  }
  double limit=5.8*sqrt(top/19200.);
  control(x,85,78,limit);
 }
 for(int i=0;i<n;i++){
  double edge=min({1.,i/143.,(n-1-i)/239.});
  scale(x[i],peak/.82*pow(sin(edge*tau*.25),2));
 }
}
struct KFilter{
 double x1=0,x2=0,y1=0,y2=0,z1=0,z2=0;
 double run(double x){
  double y=1.53512485958697*x-2.69169618940638*x1+1.19839281085285*x2
          +1.69065929318241*y1-.73248077421585*y2;
  double z=y-2*y1+y2+1.99004745483398*z1-.99007225036621*z2;
  x2=x1;x1=x;y2=y1;y1=y;z2=z1;z1=z;return z;
 }
};
// Every integrated loudness block is bounded by the maximum rolling 400 ms.
// Include filter decay and zero padding for brief passes.
double maxEnergy(const Track&x){
 constexpr int window=19200;
 KFilter l,r;vector<double> ring(window);
 double sum=0,maximum=0;
 for(size_t i=0;i<x.size()+window;++i){
  Frame f=i<x.size()?x[i]:Frame{};
  double a=l.run(f.l),b=r.run(f.r),e=a*a+b*b;
  auto&old=ring[i%window];sum+=e-old;old=e;
  maximum=max(maximum,sum);
 }
 return maximum/window;
}
double gainFor(const Track&x,double ceiling){
 constexpr double limitLUFS=-12.,margin=.15;
 double bound=pow(10.,(limitLUFS-margin+.691)/10.);
 return min({1.,sqrt(bound/max(1.e-20,maxEnergy(x))),ceiling/max(1.e-10,peakOf(x))});
}
// Only motion statistics are retained. No reference samples enter the mix.
struct Gesture {
 static constexpr int bins=96;
 struct Band{double energy=0,low=0,air=0,width=0,pan=0;};
 array<Band,bins> data{};
 double duration=0,peak=0,pass=.5;
 template<class Reader> bool measure(int n,int sr,Reader read){
  if(n<sr*.08||n>sr*4||sr<8000)return false;
  double lo=1-exp(-tau*310/sr),hi=1-exp(-tau*3400/sr);
  Frame bass{},high{};
  for(int i=0;i<n;i++){
   auto x=read(i);
   if(!isfinite(x.l)||!isfinite(x.r))return false;
   bass.l+=lo*(x.l-bass.l);bass.r+=lo*(x.r-bass.r);
   high.l+=hi*(x.l-high.l);high.r+=hi*(x.r-high.r);
   auto& z=data[int(int64_t(i)*bins/n)];
   z.energy+=x.l*x.l+x.r*x.r;
   z.low+=bass.l*bass.l+bass.r*bass.r;
   z.air+=(x.l-high.l)*(x.l-high.l)+(x.r-high.r)*(x.r-high.r);
   z.width+=.5*(x.r-x.l)*(x.r-x.l);z.pan+=x.r*x.r-x.l*x.l;
  }
  auto raw=data;
  int r=clamp(int(.017*sr*bins/n),2,12);
  for(int i=0;i<bins;i++){
   Band z{};
   for(int j=max(0,i-r);j<=min(bins-1,i+r);j++){
    double w=1.-abs(i-j)/double(r+1);auto& a=raw[j];
    z.energy+=w*a.energy;z.low+=w*a.low;z.air+=w*a.air;
    z.width+=w*a.width;z.pan+=w*a.pan;
   }
   double norm=1./(z.energy+1.e-18);
   z.low*=norm;z.air*=norm;z.width*=norm;z.pan*=norm;
   data[i]=z;
   if(z.energy>peak){peak=z.energy;pass=clamp((i+.5)/bins,.10,.90);}
  }
  duration=n*1000./sr;
  return peak>1.e-10&&isfinite(peak);
 }
};
using Guide=shared_ptr<const Gesture>;
Track bandBase(const Track&,double);
void matchMotion(Track&x,const Gesture&g,bool mono,double amount){
 Gesture src;
 if(!src.measure(int(x.size()),48000,[&](int i){return x[i];}))return;
 auto low=bandBase(x,310),top=bandBase(x,3400);
 array<array<double,5>,Gesture::bins> envelope{};
 for(int k=0;k<Gesture::bins;k++){
  auto a=g.data[k],b=src.data[k];
  double strength=amount*sat(50*a.energy/g.peak);
  envelope[k]={amount*clamp(.36*log((a.energy/g.peak+.0002)/(b.energy/src.peak+.0002)),-1.35,.72),
   strength*clamp((a.low-b.low)*.82,-.32,.39),
   strength*clamp(.22*log((.005+a.air)/(.005+b.air)),-.48,.35),
   strength*clamp(a.width-b.width,-.38,.34),
   strength*clamp((a.pan-b.pan)*.30,-.32,.32)};
 }
 for(int i=0;i<int(x.size());i++){
  double at=clamp((i+.5)*Gesture::bins/x.size()-.5,0.,double(Gesture::bins-1));
  int k=int(at);auto z=envelope[k];
  for(int j=0;j<5;j++)z[j]+=(at-k)*(envelope[min(k+1,Gesture::bins-1)][j]-z[j]);
  auto f=x[i];double l=f.l+z[1]*low[i].l+z[2]*(f.l-top[i].l);
  double r=f.r+z[1]*low[i].r+z[2]*(f.r-top[i].r);
  double mid=.5*(r+l),side=mono?0.:.5*(r-l)*(1.+z[3])+z[4]*mid;
  x[i]={mid-side,mid+side};scale(x[i],exp(z[0]));
 }
}
// Short interaural cue in the side signal only. The mono sum is unchanged.
void passWidth(Track&x,const Params&v){
 if(v[CENTERED]||v[PAN]<=0||v[PATH]!=0)return;
 double mid[32]={};
 for(int i=0;i<int(x.size());i++){
  double t=i/double(x.size()),p=v[PASSAT]*.01;
  double angle=tanh((t-p)*v[RANGE]/max(.5,v[CLOSEST]))*(v[REV]?-1.:1.)*v[PAN]*.01;
  double d=abs(angle)*18.;int delay=int(d);
  double m=.5*(x[i].l+x[i].r);mid[i&31]=m;
  double echo=mid[(i-delay+32)&31]*(1.-d+delay)+mid[(i-delay+31)&31]*(d-delay);
  double cue=.12*angle*(m-echo)*min(1.,(x.size()-1-i)/96.);
  x[i].l-=cue;x[i].r+=cue;
 }
}
using Accents=array<Track,7>;
constexpr int layerIds[]={0,6,2,3,4,5,7};
constexpr const char* layerNames[]={"Air","Body","Texture","Wake","Crack","Weight","Punch","Resonance"};
bool layered(const Params&v){return v[LAYERED]&&v[at(1,TYPE)]==8&&v[CHARACTER]<100;}
bool lane(int j){return j>=0&&j<8;}
bool audible(const Params&v,int j){return !v[at(j,MUTE)]&&(!v[SOLO]||v[SOLO]==j+1);}
bool accentsEnabled(const Params&v){
 return layered(v) || (v[at(1,TYPE)]==8 && (!v[SOLO]||v[SOLO]==2) && v[CHARACTER]<100);
}
// Forward/backward poles for time-aligned, complementary source bands.
Track bandBase(const Track&x,double hz){
 Track y=x;double g=1-exp(-tau*hz/48000.);
 Frame z{};
 auto tick=[&](Frame&f){z.l+=g*(f.l-z.l);z.r+=g*(f.r-z.r);f=z;};
 for(auto&f:y)tick(f);
 z={};for(auto it=y.rbegin();it!=y.rend();++it)tick(*it);
 return y;
}
// Read the selected WAV directly. Never use another pool slot or data outside the scan range.
void sourceAttack(const Sample&w,const Params&v,Track&hit,double pass,double ref,double wet){
 int size=int(w.v.size());if(size<16||w.hz<1||ref<1e-16)return;
 auto g=v.data()+grain(1,0);auto l=v.data()+at(1,0);
 int lo=clamp(int(min(g[SCANSTART],g[SCANEND]-1.)*.01*size),0,size-1);
 int hi=clamp(int(g[SCANEND]*.01*size+.5),lo+1,size);
 bool rev=l[FLIP]!=0;int off=int((hi-lo-1)*l[OFFSET]*.01);
 if(rev)hi-=off;else lo+=off;
 const int hop=max(1,w.hz/500),len=hi-lo;
 if(len<16)return;
 auto energyAt=[&](int k){return w.energyAt(rev?hi-1-k:lo+k);};
 double floor=0,best=0;int anchor=0;
 for(int k=0;k<len;k+=hop){
  double e=0;for(int j=k;j<min(k+hop,len);j++)e+=energyAt(j);
  e/=hop;
  double strength=max(0.,e-floor)+.15*e;
  if(strength>best){best=strength;anchor=k+min(hop,len-k)/2;}
  floor+=.14*(e-floor);
 }
 if(best<1e-14)return;
 const int radius=2400,n=int(hit.size()),center=int(round(pass*n));
 const double step=w.hz/48000.*exp2(l[KEY]/12.);
 Track piece(radius*2);
 for(int k=-radius;k<radius;k++){
  double pos=anchor+k*step,d=0;
  double m=sampleAt(w,rev?hi-1-pos:lo+pos,step,lo,hi,&d);
  if(v[CENTERED])d=0;
  piece[k+radius]={m-d,m+d};
 }
 auto top=bandBase(piece,7500),dc=bandBase(piece,95);
 double e=0,dot=0;
 for(int k=-radius;k<radius;k++){
  int i=k+center,j=k+radius;if(i<0||i>=n)continue;
  double envelope=exp(-.5*pow(k/(k<0?210.:590.),2))*min({1.,i/144.,(n-1-i)/240.,(radius-abs(k))/144.});
  auto&f=piece[j];f={(top[j].l-dc[j].l)*envelope,(top[j].r-dc[j].r)*envelope};
  e+=f.l*f.l+f.r*f.r;dot+=f.l*hit[i].l+f.r*hit[i].r;
 }
 if(e<best*.02)return;
 double level=wet*sqrt(.17*ref/e)*(dot<0?-1.:1.);
 for(int i=max(0,center-radius);i<min(n,center+radius);i++){
  auto f=piece[i-center+radius];hit[i].l+=level*f.l;hit[i].r+=level*f.r;
 }
}
void makeAccents(Track&body,Accents&out,double pass,double wet,const Sample*src=nullptr,const Params*params=nullptr){
 int n=int(body.size());
 auto&air=out[0];auto&hit=out[1];
 air.assign(n,{});hit.assign(n,{});auto&rim=out[2];rim.assign(n,{});
 if(n<48||wet<=0)return;
 double center=n*pass;
 int start=max(0,int(center)-8640),end=min(n,int(center)+8640);
 if(end<=start)return;
 Track x(body.begin()+start,body.begin()+end);
 auto top=bandBase(x,7900),edge=bandBase(x,1350);
 auto presence=bandBase(x,3100);
 auto weight=bandBase(x,350),sub=bandBase(x,100),rumble=bandBase(x,40);
 auto knock=bandBase(x,2000);
 // Pressure follows available low energy. Protect bright or bass-poor material.
 double lowPower=0,midPower=0,highPower=0;
 for(int k=0;k<int(x.size());k++)if(abs(k+start-center)<1440){
  auto diff=[](Frame f,Frame g){return (f.l-g.l)*(f.l-g.l)+(f.r-g.r)*(f.r-g.r);};
  lowPower+=diff(sub[k],rumble[k]);midPower+=diff(weight[k],sub[k]);
  highPower+=diff(top[k],knock[k]);
 }
 double norm=lowPower+midPower+highPower+1.e-16;
 double pressure=.66*sat(5.*lowPower/norm);
 double punch=.78+.28*sat(2.*midPower/norm);
 double bite=.18+.44*sat(3.*highPower/norm);
 // Find a short, broad attack close to the pass, retaining the stereo image.
 Track snap(x.size());
 vector<double> onset(x.size());
 double bodyEnergy=0,attackEnergy=0;
 for(int k=0;k<int(x.size());k++){
  snap[k]={knock[k].l-weight[k].l,knock[k].r-weight[k].r};
  onset[k]=snap[k].l*snap[k].l+snap[k].r*snap[k].r;
  if(abs(k+start-center)<1100){
   bodyEnergy+=x[k].l*x[k].l+x[k].r*x[k].r;
   attackEnergy+=onset[k];
  }
 }
 auto quick=smooth(onset,96),floorEnv=smooth(onset,480);
 int pivot=clamp(int(round(center))-start,0,int(x.size())-1),offset=0;
 double score=0;
 for(int k=max(0,pivot-720);k<min(int(x.size()),pivot+721);k++){
  double rise=max(0.,quick[k]-.65*floorEnv[max(0,k-192)]);
  double value=rise*exp(-.5*pow((k-pivot)/360.,2));
  if(value>score){score=value;offset=k-pivot;}
 }
 // Select polarity by correlation with the local signal, never per ear.
 double dot=0;
 for(int j=-144;j<=144;j++){
  int k=pivot+j,r=k+offset;
  if(min(k,r)>=0&&max(k,r)<int(x.size()))
   dot+=snap[k].l*snap[r].l+snap[k].r*snap[r].r;
 }
 double snapGain=(dot<0?-1.:1.)*clamp(sqrt(.16*bodyEnergy/(attackEnergy+1e-18)),.45,1.65);
 // Read the lead-in texture independently. Accelerate through the
 // pressure front, then decelerate. Both channels follow one clock.
 Sample jet;jet.hz=48000;jet.v.resize(x.size());jet.side.resize(x.size());
 for(size_t k=0;k<x.size();k++){
  jet.v[k]=float(top[k].l-edge[k].l);
  jet.side[k]=float(top[k].r-edge[k].r);
 }
 double ref=0,ea=0,eh=0;
 auto power=[](Frame f){return f.l*f.l+f.r*f.r;};
 auto bell=[](double u){return exp(-.5*u*u);};
 for(int i=start;i<end;i++){
  int k=i-start;double t=(i-center)/48000.;
  double wind=t+.009;
  double tear=bell(wind/(wind<0?.026:.010));
  double impact=bell((t-.001)/(t<.001?.0045:.0105));
  // Open the air band in two stages, closing the upper edge first.
  double bright=bell((wind+.004)/.014);
  auto rip=[&](double full,double high,double low,double mid){
   return tear*((high-low)+.22*bright*(full-high)-.62*bright*(mid-low));
  };
  air[i]={rip(x[k].l,top[k].l,edge[k].l,presence[k].l),rip(x[k].r,top[k].r,edge[k].r,presence[k].r)};
  if(tear>1e-5 && x.size()>64){
   double q=tanh(wind/.022);
   double read=k-1584.+480.*q;
   double step=1.+480./1056.*(1.-q*q);
   if(read>0 && read<double(x.size()-1)){
    double right=0,left=sampleAt(jet,read,step,0,int(x.size()),&right);
    double jetGain=tear*.86*sat(min(read,double(x.size()-1)-read)/240.);
    air[i].l+=left*jetGain;air[i].r+=right*jetGain;
   }
  }
  double push=pressure*bell((t-.003)/(t<.003?.008:.016));
  hit[i]={punch*(weight[k].l-sub[k].l)*impact+push*(sub[k].l-rumble[k].l),
          punch*(weight[k].r-sub[k].r)*impact+push*(sub[k].r-rumble[k].r)};
  double crack=bite*bell((t+.0008)/.0028);
  hit[i].l+=crack*(top[k].l-knock[k].l);hit[i].r+=crack*(top[k].r-knock[k].r);
  // Edge is the material's upper articulation, separate from accelerated air.
  double cut=wet*.64*bell((t+.005)/(t<-.005?.042:.017));
  rim[i]={cut*(presence[k].l-weight[k].l),cut*(presence[k].r-weight[k].r)};
  body[i].l-=rim[i].l;body[i].r-=rim[i].r;
  int r=k+offset;
  if(r>=0&&r<int(x.size())){
   double fade=sat(min(r,int(x.size())-1-r)/96.);
   double gain=snapGain*bell(t/(t<0?.0024:.0048))*fade;
   hit[i].l+=gain*snap[r].l;hit[i].r+=gain*snap[r].r;
  }
  ea+=power(air[i]);eh+=power(hit[i]);ref+=power(x[k])*bell(t/.022);
 }
 // Bounded gain avoids making noise from weak or missing bands.
 double a=wet*min(3.6,sqrt(.060*ref/(ea+1e-18)));
 double b=wet*min(1.7,sqrt(.315*ref/(eh+1e-18)));
 for(int i=start;i<end;i++){
  scale(air[i],a);scale(hit[i],b);
  double dt=(i-center)/48000.;
  double fade=min({1.,i/143.,(n-1-i)/239.});
  scale(air[i],fade);scale(hit[i],fade);
  double duck=1.-.14*b*bell((dt-.001)/.009);
  scale(body[i],duck);scale(rim[i],duck);
 }
 if(src&&params)sourceAttack(*src,*params,hit,pass,ref,wet);
 // Control only overshoots of the combined layers. Reapply the same
 // gain to each stem so their sample-wise sum stays identical.
 Track sum(n);
 for(int i=0;i<n;i++)sum[i]={body[i].l+rim[i].l+air[i].l+hit[i].l,body[i].r+rim[i].r+air[i].r+hit[i].r};
 const double cap=4.15*sqrt(maxEnergy(sum));
 if(cap<=1e-12)return;
 Track bounded=sum;
 control(bounded,84,72,cap);
 for(int i=0;i<n;i++){
  double e=power(sum[i]);
  if(e<=1e-22)continue;
  double g=min(1.,sqrt(power(bounded[i])/e));
  scale(body[i],g);scale(rim[i],g);scale(air[i],g);scale(hit[i],g);
 }
}
// Suppress isolated tonal peaks against a local spectral floor. A shared
// stereo mask preserves the phase of the recorded turbulent component.
// Diffuse a short recorded spectrum over the pass. Preserve inter-channel
// phase, with independently advancing phase per bin and overlap window.
void spreadAir(Track&x,int center,double light,double motion,double width){
 constexpr int N=2048,H=N/4;
 vector<Bin> l(N),r(N),a(N),b(N);
 int peak=0;double best=0;
 vector<double> e(x.size()+1);
 for(int i=0;i<int(x.size());i++){
  auto f=x[i]; e[i+1]=e[i]+f.l*f.l+f.r*f.r;
  double score=e[i+1]-e[max(0,i-511)];
  if(score>best){peak=max(0,i-256);best=score;}
 }
 if(best<1e-13)return;
 for(int k=0;k<N;k++){
  int i=peak+k-N/2;if(i<0||i>=int(x.size()))continue;
  double w=.5-.5*cos(tau*k/N);l[k]=x[i].l*w;r[k]=x[i].r*w;
 }
 pass_detail::fft(l,false);pass_detail::fft(r,false);
 Track y(x.size());U seed=0x701294u+U(peak);
 for(int off=-N+H;off<int(x.size());off+=H){
  double t=(off+N/2-center)/48000.;
  double rate=1.-.42*motion*tanh(t/.034);
  a[0]=b[0]=a[N/2]=b[N/2]=0;
  for(int k=1;k<N/2;k++){
   int j=clamp(int(k/rate+.5+noise(seed)*(2+.036*k)),1,N/2-1);
   double hp=1./((1.+pow((12.+light*30)/k,4))*(1.+pow(k/(320.+light*85),4)));
   auto phase=polar(hp,tau*noise(seed));
   a[k]=l[j]*phase;b[k]=r[j]*phase;
   a[N-k]=conj(a[k]);b[N-k]=conj(b[k]);
  }
  pass_detail::fft(a,true);pass_detail::fft(b,true);
  for(int k=max(0,-off);k<min(N,int(x.size())-off);k++){
   double win=.5-.5*cos(tau*k/N);
   y[off+k].l+=a[k].real()*win;y[off+k].r+=b[k].real()*win;
  }
 }
 double gain=min(24.,.85*peakOf(x)/max(1e-10,peakOf(y)));
 for(int i=0;i<int(x.size());i++){
  double t=(i-center)/48000.,pan=width*tanh(t/.068);
  double env=gain*exp(-abs(t+.008)/(t<0?.110+.046*light:.067+.032*light));
  x[i].l=(.28*x[i].l+env*y[i].l)*sqrt(1-pan);
  x[i].r=(.28*x[i].r+env*y[i].r)*sqrt(1+pan);
 }
}
void airResidual(Track&x){
 constexpr int size=1024,hop=size/4;
 vector<Bin> l(size),r(size);
 vector<double> win(size),mag(size/2+1);
 Track sum(x.size());
 for(int k=0;k<size;k++)win[k]=.5-.5*cos(tau*k/size);
 for(int off=-size+hop;off<int(x.size());off+=hop){
  for(int k=0;k<size;k++){
   int i=off+k;auto f=i>=0&&i<int(x.size())?x[i]:Frame{};
   l[k]=win[k]*f.l;r[k]=win[k]*f.r;
  }
  pass_detail::fft(l,false);pass_detail::fft(r,false);
  for(int k=0;k<=size/2;k++)mag[k]=sqrt(norm(l[k])+norm(r[k]));
  for(int k=0;k<=size/2;k++){
   double floor=0;int count=0;
   for(int b=max(0,k-8);b<=min(size/2,k+8);b++)if(abs(b-k)>2){floor+=mag[b];count++;}
   double g=.055+.945*sat(1.45*floor/(count*mag[k]+1e-16));
   l[k]*=g;r[k]*=g;
   if(k&&k<size/2){l[size-k]*=g;r[size-k]*=g;}
  }
  pass_detail::fft(l,true);pass_detail::fft(r,true);
  for(int k=max(0,-off);k<min(size,int(x.size())-off);k++){
   sum[off+k].l+=l[k].real()*win[k]/1.5;
   sum[off+k].r+=r[k].real()*win[k]/1.5;
  }
 }
 x.swap(sum);
}
// Independent dry players. Align attack using 2 ms energy rises, retaining
// the recording's stereo phase. Automatic lanes respect the Body selection.
// Score recorded contacts by role. Use both mid and side energy so that
// wide stereo files and phase-inverted channels retain their attacks.
struct Contact {
 int onset=0;
 double score=-1;
};
Contact probeContact(const Sample&w,int lo,int hi,bool rev,int role){
 Contact best;
 int length=hi-lo,hz=w.hz,hop=max(1,hz/1000);
 if(length<hop*5||hz<8000||lo<0||hi>int(w.v.size()))return best;
 struct Bands{double low=0,mid=0,high=0,full=0;};
 vector<Bands> bins((length+hop-1)/hop);
 double low[2]{},top[2]{},dc[2]{};
 double a=1-exp(-tau*185/hz),b=1-exp(-tau*2300/hz),c=1-exp(-tau*36/hz);
 double strongest=0;
 for(int k=0;k<length;k++){
  int at=rev?hi-1-k:lo+k;
  auto&f=bins[k/hop];
  for(int ch=0;ch<(w.side.empty()?1:2);ch++){
   double x=ch?w.side[at]:w.v[at];
   dc[ch]+=c*(x-dc[ch]);low[ch]+=a*(x-low[ch]);top[ch]+=b*(x-top[ch]);
   double l=low[ch]-dc[ch],m=top[ch]-low[ch],h=x-top[ch];
   f.low+=l*l;f.mid+=m*m;f.high+=h*h;f.full+=x*x;
  }
  strongest=max(strongest,f.full);
 }
 if(strongest/hop<1.e-9)return best;
 int n=int(bins.size());
 double winner=0;
 for(int k=0;k<n-3;k++){
  if(bins[k].full<strongest*.0008)continue;
  double before=0,peak=0,early=0,tail=0,l=0,m=0,h=0;
  for(int i=max(0,k-12);i<k;i++)before+=bins[i].full;
  for(int i=k;i<min(n,k+8);i++)peak=max(peak,bins[i].full);
  if(peak<.042*strongest||bins[k].full<peak*.02)continue;
  double jump=10*log10((peak+.0001*strongest)/(before/12+.0001*strongest));
  if(jump<5.)continue;
  for(int i=k;i<min(n,k+175);i++){
   auto&f=bins[i];
   if(i<k+32){early+=f.full;l+=f.low;m+=f.mid;h+=f.high;}
   if(i>=k+40)tail+=f.full;
  }
  double energy=l+m+h+1.e-16;
  l/=energy;m/=energy;h/=energy;
  double sustain=sat(tail/(early+1.e-16));
  double attack=sat((jump-5)/24.),density=sat(early/(peak*18));
  double affinity=role==4?sat(3*h)*(1.-.46*density):
                  role==5?sat(2.8*l)*(.35+.65*density):
                  role==6?sqrt(m)*(.58+.42*density)*(1.-.32*sustain):
                          sqrt(sustain)*sat(1.45*(m+h));
  // Periodic sparse partials rarely supply convincing body or pressure.
  // Inspect a 32 ms window independently of the filename.
  if((role==6||role==5)&&affinity>.08){
   double corr=0;
   for(int lag=max(2,hz/1700);lag<=hz/85;lag+=max(1,hz/8000)){
    double aa=0,bb=0,ab=0;
    for(int t=k*hop+lag;t<min(length,(k+32)*hop);t+=max(1,hz/12000)){
     int q=rev?hi-1-t:lo+t,r=q+(rev?lag:-lag);
     double x=w.v[q],y=w.v[r];
     aa+=x*x;bb+=y*y;ab+=x*y;
    }
    if(aa*bb>1e-16)corr=max(corr,ab/sqrt(aa*bb));
   }
   affinity*=1.-.72*sat((corr-.78)/.20);
   if(role==6)affinity*=.75+.60*sat(l*4)+.48*sat(h*9);
  }
  double score=affinity*(.45+.55*attack)*pow(peak/strongest,.22);
  if(score>winner){
   int onset=k*hop;
   for(int t=k*hop;t<min(length,(k+1)*hop);t++)
    if(w.energyAt(rev?hi-1-t:lo+t)>.08*peak/hop){onset=t;break;}
   winner=score;best={onset,score};
  }
  k+=7;
 }
 if(best.score>0 && role==6){
  // Prefer occupied low-mid bands over isolated ringing partials.
  int size=2048;
  while(size<hz*.042&&size<16384)size*=2;
  vector<Bin> spec(size);
  int st=best.onset;
  for(int k=0;k<size&&k+st<length;k++){
   int idx=rev?hi-1-st-k:lo+st+k;
   spec[k]=Bin(w.v[idx],w.side.empty()?0.:w.side[idx])*(.5-.5*cos(tau*k/size));
  }
  pass_detail::fft(spec,false);
  double total=1.e-16,lower=0,mid=0,high=0;
  vector<double> bins;
  for(int k=1;k<size/2;k++){
   double hzBin=k*double(hz)/size;if(hzBin>11000)break;
   double e=norm(spec[k])+norm(spec[size-k]);total+=e;
   if(hzBin<210.)lower+=e;else{bins.push_back(e);if(hzBin<2100.)mid+=e;else high+=e;}
  }
  int top=min(6,int(bins.size()));partial_sort(bins.begin(),bins.begin()+top,bins.end(),greater<double>());
  double concentrated=0;for(int k=0;k<top;k++)concentrated+=bins[k];
  double spread=1.-concentrated/(mid+high+1.e-16);
  best.score*= (.25+.75*sat(lower/total*1.60))*(.5+.50*sat(mid/total*6.))*(.20+.8*sat((spread-.22)*2.8));
 }
 if(best.score<(role==6?.19:.075))best.score=-1;
 return best;
}
void renderLane(Track&dst,const Sample&w,const Params&v,int j,bool follow,double hardness=0.,double sustain=0.,double impulse=-1.){
 int size=int(w.v.size()),n=int(dst.size());
 if(size<16||w.hz<1||n<16)return;
 auto g=v.data()+grain(follow?1:j,0),l=v.data()+at(j,0);
 int lo=clamp(int(min(g[SCANSTART],g[SCANEND]-1.)*.01*size),0,size-1);
 int hi=clamp(int(g[SCANEND]*.01*size+.5),lo+1,size);
 bool rev=l[FLIP]!=0;
 if(follow){
  int skip=int((hi-lo-1)*v[at(1,OFFSET)]*.01);
  if(v[at(1,FLIP)]){hi-=skip;rev=!rev;}else lo+=skip;
 }
 int skip=int((hi-lo-1)*l[OFFSET]*.01);
 if(rev)hi-=skip;else lo+=skip;
 if(hi-lo<16)return;
 int hop=max(1,w.hz/500),anchor=0;
 double bed=0,best=0;
 for(int k=0;k<hi-lo;k+=hop){
  double e=0;
  int stop=min(k+hop,hi-lo);
  double flux=0;
  for(int t=k;t<stop;t++){
   int i=rev?hi-1-t:lo+t;
   e+=w.energyAt(i);
   if(t&&j>=4){
    int prev=i+(rev?1:-1);
    double d=w.v[i]-w.v[prev],q=w.side.empty()?0.:w.side[i]-w.side[prev];
    flux+=d*d+q*q;
   }
  }
  e+=flux*pow(w.hz/5000.,2);
  e/=hop;
  double score=j>=4?max(0.,e-bed)+.12*e:.65*bed+.35*e;
  if(score>best){best=score;anchor=(stop+k)/2;}
  bed+=.13*(e-bed);
 }
 if(best<1e-14)return;
 if(j>=4&&!follow){
  auto contact=probeContact(w,lo,hi,rev,j);
  if(contact.score>=0)anchor=contact.onset;
 }
 Material m=v[ADAPT]?analyse(w,lo,hi):Material{};
 double light=sat(m.centroid/5200.),tone=sat(3*m.tonality);
 double dt=j>=4?(l[POS]-50+v[IMPACTSHIFT])*.01:0;
 int center=int(clamp(v[PASSAT]*.01+dt,0.,.99)*n);
 double step=w.hz/48000.*exp2(l[KEY]/12.);
 if(!v[at(j,LOCK)]&&j!=4){
  double depth=(v[MASS]-55)*.01;
  step*=exp2(-depth*(j==5?.68:j==6?.43:j==0?.28:.51));
 }
 // Couple playback rate and decay to Body brightness and transient density.
 if(!v[WHOLEHIT]||j<4)step*=exp2(hardness*(j==5?.105:j==6?.14:j==0?.075:.21));
 bool whole=j>=4&&!follow&&v[WHOLEHIT];
 double tail=j>=4&&!follow?(j==4?.020:j==5?.106:j==6?.137:.250):j==4?.014:j==7?.205+.090*tone:j==5?.083:j==3?.155+.075*tone:j>=4?(follow?.092+.048*tone+.024*m.low:.092+.044*tone):j==0?.105+.060*light:.078+.038*tone;
 double lead=j>=4&&!follow?.0035:j==3?.018:j>=4?.0018:j==0?.14:.085;
 if(!whole)tail*=exp2(sustain*(j==7?1.2:j==4?.18:.68)-hardness*(j==5?.32:.44));
 if(whole){tail=n/48000.;lead=.005;}
 if(impulse>=0&&j>=4&&!whole)tail*=.72+impulse*(j==4?.36:j==7?.98:.72);
 int start=max(0,center-int(lead*3*48000)),end=min(n,center+int(tail*5*48000));
 Track x(end-start);
 for(int i=start;i<end;i++){
  double t=(i-center)/48000.,side=0;
  double pos=anchor+(i-center)*step;
  if(j==3&&follow)pos=anchor+abs(i-center)*step*.79;
  double rate=step;
  if(impulse>=0&&j<4){
   // Integrate a smooth pitch bend around the closest point so the
   // sample anchor stays fixed as the curve changes.
   double tauMs=j==0?.067:j==2?.112:.185;
   double bend=(j==0?.245:j==2?.115:.17)*v[DOP]*.01;
   double u=t/tauMs;
   double direction=(j==3&&follow&&t<0)?-1.:1.;
   double baseRate=step*(j==3&&follow?.79:1.);
   pos=anchor+direction*baseRate*48000.*(t-bend*tauMs*log(cosh(u)));
   rate=baseRate*(1.-bend*tanh(u));
  }
  double mid=sampleAt(w,rev?hi-1-pos:lo+pos,rate,lo,hi,&side);
  if(v[CENTERED])side=0;
  double fade=sat(min({pos+1,hi-lo-pos,step*i,step*(n-1-i)})/(step*(j>=4?16.:115.)));
  double env=t<0?exp(-.5*t*t/(lead*lead)):(whole?exp(-max(0.,t-.042)/(.065+.0021*l[REL])):exp(-t/tail));
  x[i-start]={(mid-side)*fade*env,(mid+side)*fade*env};
 }
 if(j==0&&follow)airResidual(x);
 // Read into the decay on both sides of the pass for short, front-loaded
 // sounds. Crossfade to the original attack without a loop boundary.
 if(j==2&&follow){
  double amount=sat(1.-anchor/(.065*w.hz));
  double speed=.73-.16*tone;
  for(int i=start;i<end&&amount>0;i++){
   double t=(i-center)/48000.;
   double turn=.5*(1.+tanh(t/.035));
   double rate=speed*(1.+.29*v[DOP]*.01*(1.-2.*turn));
   double pos=anchor+abs(i-center)*step*rate;
   double side=0,mid=sampleAt(w,rev?hi-1-pos:lo+pos,step*rate,lo,hi,&side);
   if(v[CENTERED])side=0;
   double wet=amount*sat(abs(t)/.013)*exp(-abs(t)/(t<0?.135:.094));
   double pan=v[CENTERED]?0:(v[REV]?-.006:.006)*v[PAN]*tanh(t/.055);
   auto&f=x[i-start];
   f.l=f.l*(1.-wet)+wet*(mid-side)*sqrt(1-pan);
   f.r=f.r*(1.-wet)+wet*(mid+side)*sqrt(1+pan);
  }
 }
 auto top=bandBase(x,min(l[CUT],.46*w.hz)),base=bandBase(top,j>=4?35.:j==0?750.+1900*light:105.);
 auto power=[](Frame f){return f.l*f.l+f.r*f.r;};double powerIn=0,powerOut=0;
 for(int k=0;k<int(x.size());k++){
  powerIn+=power(x[k]);
  x[k]={top[k].l-base[k].l,top[k].r-base[k].r};
  powerOut+=power(x[k]);
 }
 if(powerOut<1e-15)return;
 double gain=pow(10.,(l[VOL]+v[LEVEL])/20.);
 if(j==0&&follow)spreadAir(x,center-start,light,v[DOP]*.01,v[CENTERED]?0:(v[REV]?-.86:.86)*v[PAN]*.01);
 if(j==6&&follow){
  auto bass=bandBase(x,175),mid=bandBase(x,1750);
  double treble=0,body=0;
  for(int i=0;i<int(x.size());i++){
   treble+=power({x[i].l-mid[i].l,x[i].r-mid[i].r});
   body+=power({mid[i].l-bass[i].l,mid[i].r-bass[i].r});
  }
  double edge=clamp(sqrt(.32*powerOut/(treble+1e-18)),1.,10.);
  double knock=clamp(sqrt(.56*powerOut/(body+1e-18)),1.,6.);
  for(int i=0;i<int(x.size());i++){
   double t=abs((i+start-center)/48000.);
   double bright=.67+edge*exp(-t/.010);
   double weight=1.01+knock*exp(-t/.036);
   double low=.65*exp(-t/.068);
   auto shape=[&](double f,double m,double b){return bright*(f-m)+weight*(m-b)+low*b;};
   x[i]={shape(x[i].l,mid[i].l,bass[i].l),shape(x[i].r,mid[i].r,bass[i].r)};
  }
 }
 if(whole){
  // Keep the entire selected decay and the recorded stereo field.
  double peak=peakOf(x);
  double trim=clamp(1.30/max(1.e-6,peak),.22,18.)*(.75+.005*v[FORCE]);
  for(int i=start;i<end;i++){dst[i]=x[i-start];scale(dst[i],gain*trim*sat(i/96.)*sat((n-1-i)/min(3600.,n*.18)));}
  return;
 }
 // A soft cap on compensation prevents boosting a missing frequency band.
 gain*=min(3.,sqrt(powerIn/powerOut));
 if(j<4){
  double peak=peakOf(x);
  if(peak>1e-6)gain*=clamp((j==0?1.39:1.53)/peak,.7,48.);
 }
 if(j>=4){
  // Retain the recorded midrange and hand the sub band to Weight.
  if(j==6&&!follow){
   auto sub=bandBase(x,105);
   for(size_t k=0;k<x.size();k++){
    x[k].l-=.55*sub[k].l;x[k].r-=.55*sub[k].r;
   }
  }
  // Separate contact, mass and decay in both timing and bandwidth.
  if(j!=6){
   auto low=bandBase(x,j==4?1550.:j==5?220.:360.);
   for(int k=0;k<int(x.size());k++){
    if(j==5)x[k]=low[k];
    else{
     x[k].l-=low[k].l;x[k].r-=low[k].r;
     if(j==7)scale(x[k],sat((k+start-center)/590.));
    }
   }
  }
  // A contact excites two short, material-dependent damped modes.
  // Explicit external impact recordings keep their original attack and pitch.
  if(j==5&&follow&&peakOf(top)>1.e-5){
   int contact=clamp(center-start,0,int(x.size())-1);
   double peak=max(peakOf(x),.28*peakOf(top)),sign=1,largest=0;
   for(int k=contact;k<min(contact+384,int(x.size()));k++){
    double mid=(x[k].l+x[k].r)*.5;
    if(abs(mid)>largest){largest=abs(mid);sign=mid<0?-1.:1.;}
   }
   double hard=sat(.60*light+.19*tone+.21*sat(m.dynamics/19.));
   double hz=73.+hard*60.-m.low*14.;
   double decay=.052+.013*m.low-.014*hard;
   double weight=peak*sign*(.47+.20*hard)*v[WEIGHT]*.02;
   for(int k=contact;k<int(x.size());k++){
    double t=(k-contact)/48000.;
    double phi=tau*hz*(t+.0052*(1.-exp(-t/.006)));
    double pressure=sin(phi)*exp(-t/decay);
    double knock=sin(phi*(1.89+.65*hard))*exp(-t/.010);
    double g=weight*(pressure+.39*knock)*(1.-exp(-t/.00055));
    // Decay into the recorded texture, leaving room for the attack.
    g*=sat((x.size()-k)/240.);
    x[k].l+=g;x[k].r+=g;
   }
  }
  double peak=peakOf(x);
  if(peak>1.e-5)gain*=clamp((j==6?1.58:j==4?1.23:1.05)/peak,.35,18.)*(.75+.005*v[FORCE]);
 }
 for(int i=start;i<end;i++){dst[i]=x[i-start];scale(dst[i],gain*sat(min(i,n-1-i)/96.));}
}
// Restore the recorded low-mid sustain behind the contact, preserving the
// strongest attacks. Parallel path is band-limited and follows the stereo envelope.
void fillMaterial(Track&x,double amount,double pass){
 if(amount<=0||x.empty())return;
 auto mid=bandBase(x,860),bass=bandBase(mid,120);
 vector<double> e(x.size());
 for(size_t i=0;i<x.size();++i){
  mid[i].l-=bass[i].l;mid[i].r-=bass[i].r;
  e[i]=mid[i].l*mid[i].l+mid[i].r*mid[i].r;
 }
 auto rms=smooth(e,480);
 double ref=*max_element(rms.begin(),rms.end());
 if(ref<1e-12)return;
 for(size_t i=0;i<x.size();++i){
  double rel=sqrt(rms[i]/ref);
  double g=amount*(.14+.86*sat((double(i)-pass*x.size()+280.)/840.))*sat((1.-rel)*1.35)*sat(rel*24.)*sat(min(i,x.size()-1-i)/144.);
  x[i].l+=g*mid[i].l;x[i].r+=g*mid[i].r;
 }
}
// A short cross-correlation window detects cancellation without shifting
// intentionally staggered transients. Only correct strongly inverted bass.
void alignPolarity(const Track&ref,Track&x,int center){
 int n=int(ref.size());double ab=0,aa=0,bb=0;
 for(int i=max(0,center-96);i<min(n,center+1248);i++){
  double a=ref[i].l+ref[i].r,b=x[i].l+x[i].r;
  aa+=a*a;bb+=b*b;ab+=a*b;
 }
 if(ab<-.48*sqrt(aa*bb)&&aa*bb>1.e-17)for(auto&f:x)scale(f,-1.);
}
// Add short, decorrelated reflections of the recorded attack, with a
// band-limited parallel path for sustained low-mid detail. No external noise.
void contactBody(Track& x,int j,int anchor,double amount){
 int n=int(x.size());
 if(n<96||amount<=0||peakOf(x)<1.e-7)return;
 auto band=bandBase(x,j==7?2900.:j==5?310.:1150.);
 auto sub=bandBase(band,j==5?46.:115.);
 vector<double> energy(n);
 for(int i=0;i<n;i++){
  auto&f=band[i];f.l-=sub[i].l;f.r-=sub[i].r;
  energy[i]=.5*(f.l*f.l+f.r*f.r);
 }
 auto rms=smooth(energy,336);
 double ref=sqrt(*max_element(rms.begin(),rms.end()));
 if(ref<1.e-7)return;
 // Back off sustained narrow-band recordings so a bell stays a bell.
 double periodic=0;
 for(int lag=16;lag<=480;lag+=4){
  double a=0,b=0,c=0;
  for(int i=anchor+lag+192;i<min(n,anchor+4320);i+=4){
   auto u=band[i],z=band[i-lag];
   a+=u.l*u.l+u.r*u.r;b+=z.l*z.l+z.r*z.r;c+=u.l*z.l+u.r*z.r;
  }
  if(a*b>1.e-16)periodic=max(periodic,c/sqrt(a*b));
 }
 double ring=sat((periodic-.70)/.27);
 if(j!=5)amount*=1.-.63*ring;
 double drive=1.45/ref;
 for(int i=0;i<n;i++){
  double level=sqrt(max(0.,rms[i]))/ref;
  double up=min(5.,1./pow(.060+level,.75))*sat(level*60.);
  auto shape=[&](double a){return ref*tanh(a*up*drive)*.73;};
  band[i]={shape(band[i].l),shape(band[i].r)};
 }
 // Diffuse the contact over 12-100 ms; keep mono sources centred.
 constexpr int taps[]={599,887,1201,1559,2017,2477,3079,3749,4613};
 constexpr double coeff[]={.54,-.40,.39,.31,-.28,.24,-.19,-.15,.10};
 for(int i=max(0,anchor);i<n;i++){
  double t=(i-anchor)/48000.;
  double env=sat(t/.005)*(1.+.64*sat(t/.080))*exp(-t/.23)*sat((n-1-i)/240.);
  Frame f=band[i];
  if(j!=5)for(int k=0;k<9;k++){
   int pos=i-taps[k];if(pos<0)break;
   f.l+=coeff[k]*band[pos].l;f.r+=coeff[k]*band[pos].r;
  }
  x[i].l+=amount*env*f.l;x[i].r+=amount*env*f.r;
 }
}
// Short non-recursive reflections, sourced only from the current lane.
// Keep the direct arrival intact and collapse lateral cues when centered.
void releaseField(Track& x,int anchor,double width,double wet){
 int n=int(x.size());
 if(wet<=0||anchor>=n||peakOf(x)<1e-8)return;
 auto dark=bandBase(x,3900),sub=bandBase(dark,190);
 for(int i=max(0,anchor);i<n;i++){
  double sum=0,side=0;
  int k=0;
  for(int lag:{557,811,1049,1399,1783,2161,2693,3331,4013,4937,5981,7393}){
   int t=i-lag;
   if(t<0)break;
   double a=(dark[t].l-sub[t].l+dark[t].r-sub[t].r)*.5;
   double e=a*(1.-.064*k);
   sum+=(k%3==1?-e:e);
   side+=(k%2==1?-e:e);
   ++k;
  }
  double g=wet*sat((i-anchor)/960.)*sat((n-1-i)/720.);
  x[i].l+=g*(sum-width*side);
  x[i].r+=g*(sum+width*side);
 }
}
// Parallel overlap-add on the selected 48 kHz stream. All reads are
// confined to this lane. Keep stereo phase paired, including reverse takes.
double modWave(const Params&v,int j,double sec,bool fast){
 return sin(tau*(sec*v[fast?LFOB:LFOA]+j*(fast?.327:.213)+(fast?.16:0.)));
}
void scatter(Track&x,int j,const Params&v){
 const int n=int(x.size()),b=adv(j,0),g=grain(j,0);
 if(n<64||!v[CLOUD]||peakOf(x)<1e-8)return;
 Sample clip;clip.hz=48000;clip.v.resize(n);clip.side.resize(n);
 int start=n,end=0;
 double floorAmp=peakOf(x)*.001;
 for(int i=0;i<n;i++){
  clip.v[i]=float((x[i].l+x[i].r)*.5);clip.side[i]=float((x[i].r-x[i].l)*.5);
  if(max(abs(x[i].l),abs(x[i].r))>floorAmp){start=min(start,i);end=i+1;}
 }
 if(end-start<32)return;
 Track grains(n),detail(n);vector<double> norm(n);
 for(int layer=0;layer<2;layer++){
 auto&dst=layer?detail:grains;
 fill(norm.begin(),norm.end(),0.);
 U random=U(v[SEED])+197101u*(j+1)+layer*317u;
 double size=v[at(j,GR)]*48*(layer?.38:1.85),density=1.+.5*v[g+DENSITY];
 for(int center=0;center<n+int(size);){
  double t=center/48000.,a=modWave(v,j,t,false),bmod=modWave(v,j,t,true);
  double nearPass=exp(-pow((center-n*v[PASSAT]*.01)/3900.,2));
  int len=clamp(int(size*(1.+noise(random)*v[b+SIZEVAR]*.01)*(1.-.28*nearPass)),48,n);
  double speed=exp2((v[g+PVAR]*noise(random)+a*v[MODPITCH])/12.);
  if(layer) speed*=exp2(.047*a*nearPass);
  double pan=v[CENTERED]?0.:clamp((v[g+SPREAD]*noise(random)+v[MODWIDTH]*bmod*.65)*.01,-.95,.95);
  double l=sqrt(1-pan),r=sqrt(1+pan);
  double rate=v[b+SCANRATE],u=double(center-start)/(end-start);
  if(v[b+FREEZEG])u=v[b+FRPOS]*.01;
  else if(rate!=1.){u*=abs(rate);u-=floor(u);if(rate<0)u=1-u;}
  double src=start+u*(end-start-1)+noise(random)*v[g+JITTER]*48;
  double half=min((end-start-1)*.5,len*speed*.5);
  src=clamp(src,start+half,end-1-half);
  for(int i=max(0,center-len/2);i<min(n,center+len/2);i++){
   double h=.5+.5*cos(tau*(i-center)/len),side=0;
   double mid=sampleAt(clip,src+(i-center)*speed,speed,start,end,&side);
   dst[i].l+=h*l*(mid-side);dst[i].r+=h*r*(mid+side);norm[i]+=h;
  }
  center+=max(12,int(len/density));
 }

 for(int i=0;i<n;i++)scale(dst[i],sat(min(i,n-1-i)/240.)/max(.65,norm[i]));
 }
 // Long windows carry mass. Short, decorrelated windows supply the top.
 auto weight=bandBase(grains,j==0?2700.:j==1?820.:1250.);
 auto rolling=bandBase(detail,j==0?2700.:j==1?820.:1250.);
 double mix=v[CLOUD]*.01;
 for(int i=0;i<n;i++){
  double fine=1.+.32*exp(-pow((i-n*v[PASSAT]*.01)/3800.,2));
  x[i].l+=(weight[i].l+fine*(detail[i].l-rolling[i].l)-x[i].l)*mix;
  x[i].r+=(weight[i].r+fine*(detail[i].r-rolling[i].r)-x[i].r)*mix;
 }
}
// Damped state-variable bandpass. Derive motion from the existing path.
// Only the side channel receives the moving reflection, so it folds out in mono.
struct PassField {
 double first[2]{},second[2]{},ring[128]{},bass=0;
 void process(Frame&f,int j,int i,int n,double close,double approach,double travel,double room,const Params&v){
  double env=sat(min(i,n-1-i)/288.)*sqrt(close);
  double hz=(j==0?1960.:j==1?228.:j==2?650.:395.)*(.74+.55*close+.32*approach);
  double g=tan(tau*.5*hz/48000.),k=1.12;
  double a=1./(1.+g*(g+k));
  double mix=env*room*(j==0?.66:j==1?.98:j==2?.74:.57)*sat(v[WEIGHT]*.02);
  auto colour=[&](double x,int c){
   double bp=a*(first[c]+g*(x-second[c]));
   double lp=second[c]+g*bp;
   first[c]=2*bp-first[c];second[c]=2*lp-second[c];
   return x+mix*bp;
  };
  f.l=colour(f.l,0);f.r=colour(f.r,1);
  if(v[CENTERED]||!v[PAN])return;
  double mid=.5*(f.l+f.r);
  bass+=.048*(mid-bass);ring[i&127]=mid-bass;
  double lag=16.+j*14.+12.*abs(travel);
  int d=int(lag);double h=lag-d;
  double side=ring[(i-d+128)&127]*(1.-h)+ring[(i-d+127)&127]*h;
  double shift=side*.44*env*travel*sat(v[PAN]*.01);
  f.l-=shift;f.r+=shift;
 }
};
// Attenuate only the portions of a passing source occupied by a hit.
void maskBands(array<Track*,8>&lanes,const Params&v,int n){
 if(v[CROSSDUCK]<=0||v[DUCK]<=0)return;
 Frame lf[8]{},mf[8]{};
 double env[3]{},release=exp(-1./(48.*max(1.,v[RECOVER])));
 for(int i=0;i<n;i++){
  double key[3]{};
  for(int j=7;j>=0;j--)if(audible(v,j)){
   Frame& f=(*lanes[j])[i];auto&l=lf[j];auto&m=mf[j];
   l.l+=.029*(f.l-l.l);l.r+=.029*(f.r-l.r);
   m.l+=.31*(f.l-m.l);m.r+=.31*(f.r-m.r);
   Frame band[]={l,{m.l-l.l,m.r-l.r},{f.l-m.l,f.r-m.r}};
   if(j<4)f={};
   for(int k=0;k<3;k++){
    if(j>=4)key[k]+=max(abs(band[k].l),abs(band[k].r));
    else{
     double gain=1./(1.+v[CROSSDUCK]*.01*sat(env[k]*(k==2?7.:3.)));
     f.l+=band[k].l*gain;f.r+=band[k].r*gain;
    }
   }
  }
  for(int k=0;k<3;k++)env[k]=max(env[k]*release,env[k]+.04*(key[k]-env[k]));
 }
}
// Compare the energy of the first contact and its decay. Preserve dense
// recordings. Revoice a short, fast-decaying hit from its own low mids.
void shapeContact(Track& x,int hit,double force,bool linked,const array<Track*,8>& lanes,const Params& v){
 int n=int(x.size()),end=min(n,hit+14880);
 if(force<=0||end-hit<1008)return;
 auto rms=[&](int a,int b){
  a+=hit;b=min(end,hit+b);if(a>=b)return 0.;
  double e=0;
  for(int i=a;i<b;i++){
   Frame f{};
   for(int j=4;j<8;j++)if(audible(v,j)&&abs(v[at(j,POS)]-v[at(6,POS)])<4.){
    auto y=(*lanes[j])[i];f.l+=y.l;f.r+=y.r;
   }
   e+=f.l*f.l+f.r*f.r;
  }
  return sqrt(e/(2.*(b-a)));
 };
 double onset=rms(0,1056),middle=rms(2400,5280),late=rms(5280,9120);
 if(onset<1.e-6)return;
 double fill=sat((.85-middle/onset)*2.5);
 double dense=sat((middle/onset-.52)*1.9);
 double release=sat((late/onset-.34)*2.);
 auto band=bandBase(x,1300.),bass=bandBase(band,105.);
 for(int i=hit;i<end;i++){
  band[i].l-=bass[i].l;band[i].r-=bass[i].r;
 }
 // Two slightly different playback rates give a short, non-looped
 // shoulder. Avoid tonal beating on sustained sources.
 // Avoid adding pitched copies to a sustained narrow-band signal.
 double coherence=0;
 for(int lag=36;lag<=512;lag+=4){
  double aa=0,bb=0,ab=0;
  for(int i=hit+lag;i<min(end,hit+3456);i+=4){
   auto u=band[i],z=band[i-lag];
   aa+=u.l*u.l+u.r*u.r;bb+=z.l*z.l+z.r*z.r;ab+=u.l*z.l+u.r*z.r;
  }
  if(aa*bb>1.e-14)coherence=max(coherence,ab/sqrt(aa*bb));
 }
 fill*=1.-sat((coherence-.78)/.19);
 // Minimise alignment changes on independently positioned layers.
 double rate=linked?.694:.82;
 for(int i=hit;i<end;i++){
  double t=(i-hit)/48000.;
  double fade=sat((end-1-i)/960.);
  double attack=exp(-pow((t-.009)/.016,2));
  double hold=sat((t-.018)/.024)*exp(-pow((t-.094)/.091,2));
  double g=force*fade*hold*fill;
  attack*=sat(t/.002);
  double dry=1.+force*fade*((.16+.64*dense+.46*fill)*attack-.36*release*sat((t-.087)/.065));
  scale(x[i],dry);
  for(double step:{rate,rate*.819}){
   double pos=(i-hit)*step;
   int k=hit+int(pos);
   if(k+1>=end)continue;
   double u=pos-int(pos),wet=g*(step==rate?1.85:1.02);
   x[i].l+=wet*(band[k].l+(band[k+1].l-band[k].l)*u);
   x[i].r+=wet*(band[k].r+(band[k+1].r-band[k].r)*u);
  }
  x[i].l+=g*1.38*band[i].l;x[i].r+=g*1.38*band[i].r;
 }
}
// Phase diffusion on the actual lane spectrum, preserving interchannel
// phase. Three time scales follow the pass. No broadband noise is added.
void turbulentField(Track& x,const Params&v,int lane){
 constexpr int size=1024,hop=256;
 int n=int(x.size());
 if(n<64||v[AIR]<=0||peakOf(x)<1e-7)return;
 U seed=U(v[SEED])*31u+lane*1231u+17u;
 vector<Bin> l(size),r(size);
 vector<double> window(size),phase(size/2);
 for(int k=0;k<size;k++)window[k]=.5-.5*cos(tau*k/size);
 Track sum(n);
 double mass=v[MASS]*.01;
 double flow=tanh(2.*v[RANGE]*48000./n/43.);
 double slow=0,fast=0;
 for(int off=hop-size;off<n;off+=hop){
  double t=(off+size*.5-n*v[PASSAT]*.01)/48000.;
  slow=.93*slow+.35*noise(seed);fast=.61*fast+.79*noise(seed);
  double wake=exp(-abs(t)/(t<0?.074+.085*mass:.083+.18*mass));
  double swirl=clamp((.52+.48*flow)*wake*(1.+.28*slow+.21*fast),0.,1.4);
  for(int k=0;k<size;k++){
   int p=off+k;Frame f=p>=0&&p<n?x[p]:Frame{};
   l[k]=f.l*window[k];r[k]=f.r*window[k];
  }
  pass_detail::fft(l,false);pass_detail::fft(r,false);
  for(int k=1;k<size/2;k++){
   double hz=k*48000./size;
   double high=sat((hz-250.)/1500.);
   phase[k]=.78*phase[k]+.62*noise(seed);
   double angle=phase[k]*swirl*high*(lane==0?1.68:.94)*v[AIR]*.015;
   double gain=1.+swirl*v[AIR]*.01*(.30+.64*high+.22*slow);
   Bin h=polar(gain,angle);
   l[k]*=h;r[k]*=h;l[size-k]=conj(l[k]);r[size-k]=conj(r[k]);
  }
  pass_detail::fft(l,true);pass_detail::fft(r,true);
  for(int k=max(0,-off);k<min(size,n-off);k++){
   double w=window[k]/1.5;
   sum[k+off].l+=l[k].real()*w;sum[k+off].r+=r[k].real()*w;
  }
 }
 for(int i=0;i<n;i++){
  double w=sat(min(i,n-1-i)/288.);
  x[i].l+=w*(sum[i].l-x[i].l);x[i].r+=w*(sum[i].r-x[i].r);
 }
}
// Select independent resonances from the recorded attack. Limit the
// excitation of pitched material and preserve late, independent hits.
void impactModes(Track&x,int hit,int lane,double mass,double force){
 constexpr int size=4096;
 int n=int(x.size()),len=min(n-hit,size);
 if(len<384||force<=0)return;
 vector<Bin> a(size);
 double peak=0,early=0,tail=0;
 for(int k=0;k<len;k++){
  auto f=x[hit+k];double y=.5*(f.l+f.r);
  peak=max(peak,abs(y));(k<len/3?early:tail)+=y*y;
  a[k]=y*sat(k/48.)*sat((len-k)/512.);
 }
 if(peak<1e-6||early<1e-9)return;
 pass_detail::fft(a,false);
 double total=0,top=0,centroid=0;
 for(int k=4;k<768;k++){
  double e=norm(a[k]);total+=e;top=max(top,e);centroid+=k*e;
 }
 if(total<1.e-10)return;
 double brightness=sat(centroid/total/176.),ring=sat(3.*top/total);
 double sustain=sat(tail/(2.*early)),wet=force*(1.-.89*ring)*(1.-.5*sustain);
 double decay=(.033+.092*mass)*(.88+.27*brightness-.28*sustain);
 double ref=sqrt(early/max(1,len/3));
 constexpr int bounds[]={5,13,30,69,149};
 for(int m=0;m<4;m++){
  int best=bounds[m];double power=0;
  for(int k=bounds[m];k<bounds[m+1];k++){
   if(norm(a[k])>norm(a[best]))best=k;
   power+=norm(a[k]);
  }
  double f=best*48000./size*exp2((.42-mass)*.83);
  double damp=exp(-1./(48000.*decay/(1.+m*.42)));
  Bin step=polar(damp,tau*f/48000.),state{};
  double amount=wet*sqrt(power/total)*(lane==5?(m<2?1.:.14):.75);
  double normIn=(1.-damp)*6.;
  for(int k=0;k<min(n-hit,21600);k++){
   double t=k/48000.;
   double y=0.;
   if(k<len)y=.5*(x[hit+k].l+x[hit+k].r);
   double drive=ref*tanh(1.75*y/ref)*exp(-t/.028);
   state=step*state+drive*normIn;
   double gain=sat(t/.004)*sat((min(n-hit,21600)-k)/1440.);
   double add=amount*gain*state.real();
   x[hit+k].l+=add;x[hit+k].r+=add;
  }
 }
}
// Automatic layers only. Measure pre-fader energy so user trims still work.
// Link both channels and preserve the direct contact before damping the tail.
void blendMatched(array<Track*,8>&lanes,const Params&v,unsigned mask,int center,const Sample* material){
 if(!mask||v[SOLO]||lanes[1]->empty())return;
 const int n=int(lanes[1]->size());
 auto power=[](Frame f){return f.l*f.l+f.r*f.r;};
 auto level=[&](int j){
  double sum=0;
  for(auto f:*lanes[j])sum+=power(f);
  return sqrt(sum/max(1,n))*pow(10.,-v[at(j,VOL)]/20.);
 };
 // Transfer only relative spectral shape. No Body samples in muted stems.
 constexpr int bands=6;
 double color[bands]{};
 const double edges[bands-1]={145.,380.,950.,2400.,5600.};
 if(material&&material->hz>0&&v[ADAPT]){
  const auto& w=*material;
  double a[bands-1],energy[bands]{},avg=0;
  for(int k=0;k<bands-1;k++)a[k]=1.-exp(-tau*edges[k]/w.hz);
  int count=int(w.v.size()),len=min(count,1024),blocks=min(64,count/max(1,len));
  for(int b=0;b<blocks;b++){
   int start=int(double(count-len)*b/max(1,blocks-1));
   for(int ch=0;ch<(w.side.empty()?1:2);ch++){
    const auto&src=ch?w.side:w.v;double z[bands-1]{};
    for(int i=start;i<start+len;i++){
     double f=src[i],last=0;
     for(int k=0;k<bands-1;k++){
      z[k]+=a[k]*(f-z[k]);double y=z[k]-last;energy[k]+=y*y;last=z[k];
     }
     energy[bands-1]+=(f-last)*(f-last);
    }
   }
  }
  for(double e:energy)avg+=log(e+1.e-12)/bands;
  for(int k=0;k<bands;k++)color[k]=clamp((log(energy[k]+1.e-12)-avg)*1.8,-5.,4.);
 }
 double body=level(1);
 if(body<1.e-8)return;
 auto bodyLow=bandBase(*lanes[1],2150.);
 double top=0,all=0;
 for(int i=0;i<n;i++){
  auto a=(*lanes[1])[i],b=bodyLow[i];
  top+=power({a.l-b.l,a.r-b.r});all+=power(a);
 }
 double brightness=sat(sqrt(top/max(1.e-18,all))*2.);
 // Track the rendered leading edge near the scheduled hit. A late
 // resonance or weight swell should never move the apparent contact.
 int contact=n;
 for(int j:{4,6})if(audible(v,j)){
  int pos=clamp(center+int(n*(v[at(j,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1);
  int lo=max(0,pos-1152),hi=min(n,pos+1440);
  const auto& x=*lanes[j];
  double peak=0;
  for(int i=lo;i<hi;i++)peak=max(peak,power(x[i]));
  if(peak>1.e-10)for(int i=lo;i<hi;i++)if(power(x[i])>=peak*.15){
   contact=min(contact,i);break;
  }
 }
 double drive=sat(v[FORCE]*.02);
 for(int j:{0,2,3,4,5,6,7}){
  if(!(mask&(1u<<j))||!audible(v,j)||v[at(j,LOCK)])continue;
  auto&x=*lanes[j];double rms=level(j);
  if(rms<1.e-7)continue;
  const double target[]={.50,1.,.48,.36,1.,1.,1.,.35};
  double trim=j<4?clamp(pow(body*target[j]/rms,.76),.62,j==2?10.:j==0?1.:2.5):1.;
  // Spectral prominence is held across overlapping frames. Ignore the
  // broadband attack and soften persistent partials against a local floor.
  constexpr int size=1024,hop=256;
  vector<Bin> l(size),r(size);vector<double> win(size),mag(size/2+1),hold(size/2+1);
  for(int k=0;k<size;k++)win[k]=.5-.5*cos(tau*k/size);
  Track sum(n);
  U seed=U(v[SEED])*137u+211u;
  vector<Bin> airL(size/2),airR(size/2);
  int hit=clamp(center+int(n*(v[at(j,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1);
  for(int off=hop-size;off<n;off+=hop){
   for(int k=0;k<size;k++){
    int i=off+k;Frame f=i>=0&&i<n?x[i]:Frame{};
    l[k]=win[k]*f.l;r[k]=win[k]*f.r;
   }
   pass_detail::fft(l,false);pass_detail::fft(r,false);
   double high=0,total=0;
   for(int k=0;k<=size/2;k++){
    double e=norm(l[k])+norm(r[k]);mag[k]=sqrt(e);
    total+=e;if(k>=47)high+=e;
   }
   double excess=sat((sqrt(high/(total+1.e-18))-.12-.27*brightness)*1.6);
   double t=(off+size/2-hit)/48000.;
   double wet=j<4?1.:sat((t-.010)/.023);
   for(int k=1;k<size/2;k++){
    double hz=k*48000./size;
    if(hz>17000.)continue;
    int band=0;while(band<bands-1&&hz>edges[band])++band;
    double amt=(j==2||j==3||j==7)?1.:j==0?.52:.40;
    double tint=exp(wet*.11512925*amt*color[band]);
    l[k]*=tint;r[k]*=tint;l[size-k]*=tint;r[size-k]*=tint;
    if(hz<340.)continue;
    double floor=0;int count=0;
    for(int m=k-7;m<=k+7;m++)if(abs(m-k)>2){floor+=mag[m];++count;}
    double prominence=sat((mag[k]/(floor/count+1.e-9)-2.)/5.);
    hold[k]+=(prominence-hold[k])*(prominence>hold[k]?.34:.19);
    double harsh=exp(-pow(log2(hz/4150.)/.89,2));
    double db=(j==7?10.:j==0?8.:3.2)*hold[k]+excess*harsh*(j==0?7.5:j==2?3.:2.);
    if(j==0)db+=4.*excess*sat((hz-4150.)/2450.);
    double g=exp(-wet*.11512925*db);
    l[k]*=g;r[k]*=g;l[size-k]*=g;r[size-k]*=g;
   }
   // Disperse narrow moving partials into a wider, lower band.
   // Both channels use the same offsets and phases to retain the image.
   if(j==0&&v[AIR]>0&&total>1.e-16){
    fill(airL.begin(),airL.end(),Bin{});
    fill(airR.begin(),airR.end(),Bin{});
    double flow=sat(v[AIR]*.023);
    for(int k=13;k<340;k++){
     double focus=sat(mag[k]*mag[k]/total*32.+hold[k]*.65);
     double share=flow*sat((k-13)/11.)*(.32+.60*focus);
     double wetGain=sqrt(share*.52);
     for(int tap=0;tap<6;tap++){
      int dest=clamp(int(k*(.57+.39*noise(seed))+9.*sat((45.-k)/22.)),9,339);
      Bin h=polar(wetGain,tau*noise(seed));
      airL[dest]+=l[k]*h;airR[dest]+=r[k]*h;
     }
     double direct=sqrt(1.-share);
     l[k]*=direct;r[k]*=direct;
    }
    for(int k=9;k<340;k++){
     l[k]+=airL[k];r[k]+=airR[k];
     l[size-k]=conj(l[k]);r[size-k]=conj(r[k]);
    }
   }
   pass_detail::fft(l,true);pass_detail::fft(r,true);
   for(int k=max(0,-off);k<min(size,n-off);k++){
    double w=win[k]/1.5;
    sum[k+off].l+=l[k].real()*w;sum[k+off].r+=r[k].real()*w;
   }
  }
  for(int i=0;i<n;i++){
   double edge=sat(min(i,n-1-i)/128.);
   double t=(i-hit)/48000.;
   double wet=j<4?edge:edge*sat((t-.008)/.020);
   double phase=(i-center)/48000.;
   double gain=trim;
   if(j==2)gain*=1.+.52*exp(-pow((phase+.078)/.072,2));
   if(j==3)gain*=1.+.33*exp(-pow((phase-.116)/.084,2));
   if(contact<n&&j<4){
    double dt=(i-contact)/48000.;
    // A short pressure build gives way to the attack, then the wake.
    double lead=exp(-pow((dt+.024)/.023,2));
    double dip=exp(-pow((dt-.004)/.010,2));
    double tail=exp(-pow((dt-.048)/.036,2));
    gain*=1.+drive*(j==0?.36*lead-.46*dip-.32*sat(dt/.09):
                    j==2?.58*lead-.31*dip:.52*tail-.22*dip);
   }
   if(j==7)gain*=1.-.27*sat((t-.033)/.074);
   x[i].l+=wet*(gain*sum[i].l-x[i].l);
   x[i].r+=wet*(gain*sum[i].r-x[i].r);
  }
 }
}
// Use the spectral peaks around the strongest source event as a short
// resonator bank. Excite it only from the current lane, never the Body PCM.
// Continuous acoustic responses. These are not semantic filename labels.
struct ImpactColour {
 double metal=0,stone=0,wood=0,cloth=0,shimmer=0,wind=0;
 void measure(const Material&m,double sustain){
  if(m.centroid<=0)return;
  double sharp=sat((m.dynamics-16.)/9.+.9*m.attacks-.31*sustain);
  double bright=sat((m.centroid-780.)/1750.+1.35*m.high);
  double pitched=sat((m.tonality-.038)/.12)*sat((m.centroid-155.)/330.);
  double deep=sat((m.low-.22)/.55);
  metal=bright*(.35+.65*pitched)*(.52+.48*sharp);
  stone=sharp*(1.-metal)*(.23+.77*deep)*(1.-.72*pitched);
  wood=sharp*(1.-metal)*pitched*(1.-deep);
  shimmer=(1.-sharp)*pitched*(1.-metal)*(1.-deep);
  wind=deep*(1.-sharp);
  cloth=(1.-sharp)*(1.-deep)*(1.-pitched)*(1.-metal);
 }
 double gain(int j,double t)const{
  double start=exp(-pow((t-.007)/.019,2));
  double body=sat((t-.008)/.034);
  double bloom=sat((t-.018)/.105);
  double db=0.;
  if(j==4)db=metal*.55+stone*1.6+wood*2.-cloth*16.-wind*10.-shimmer*4.;
  if(j==5)db=stone*2.6+wind*(3.-5.*start)-wood*(2.+5.*bloom)-metal*3.-cloth*10.-shimmer*3.;
  if(j==6)db=wood*(1.-11.*bloom)+stone*(2.-3.*bloom)-cloth*(11.+9.*start)-wind*(5.+7.*start)-shimmer*4.+1.8*metal;
  if(j==7)db=metal*(1.+2.*body)+shimmer*(4.+10.*bloom)-wood*6.-stone*3.-wind*3.-cloth*10.;
  return db;
 }
};
struct ContactModes {
 struct Mode{double hz,strength;};
 vector<Mode> modes;
 void measure(const Sample&w,int lo,int hi){
  if(hi-lo<128||w.hz<8000)return;
  constexpr int N=4096;
  int len=min(hi-lo,min(4096,w.hz/12)),anchor=lo;
  double best=0;
  for(int i=lo;i<hi;i+=len/3){
   double e=0;
   for(int k=i;k<min(i+len,hi);k+=4)e+=w.energyAt(k);
   if(e>best){best=e;anchor=i;}
  }
  if(best<1.e-10)return;
  anchor=min(anchor,hi-len);
  vector<Bin> bins(N);
  for(int i=0;i<N;i++){
   int k=anchor+int(double(i)*len/N);
   bins[i]=Bin(w.v[k],w.side.empty()?0.:w.side[k])*(.5-.5*cos(tau*i/N));
  }
  pass_detail::fft(bins,false);
  auto mag=[&](int k){return sqrt(norm(bins[k])+norm(bins[N-k]));};
  double step=double(w.hz)/len;
  vector<Mode> candidates;
  for(int k=2;k<N/2-1;k++){
   double hz=k*step;
   if(hz<135.||hz>4100.)continue;
   double e=mag(k);
   if(e>mag(k-1)&&e>=mag(k+1))candidates.push_back({hz,e*sqrt(hz)});
  }
  sort(candidates.begin(),candidates.end(),[](Mode a,Mode b){return a.strength>b.strength;});
  for(auto m:candidates){
   if(m.strength<candidates.front().strength*.038||modes.size()>=9)break;
   bool close=false;
   for(auto f:modes)if(abs(f.hz-m.hz)<max(52.,.145*m.hz))close=true;
   if(!close){m.strength=sqrt(m.strength/candidates.front().strength);modes.push_back(m);}
  }
 }
 void excite(Track&x,int hit,double sustain,double amount,double decayScale=1.)const{
  int n=int(x.size()),end=min(n,hit+14400);
  if(modes.empty()||amount<=0||hit>=end)return;
  double e=0;
  vector<double> impulse(end-hit),response(end-hit);
  for(int i=hit;i<min(end,hit+3600);i++){
   double m=(x[i].l+x[i].r)*.5;
   impulse[i-hit]=m*exp(-(i-hit)/1220.);e+=m*m;
  }
  if(e<1.e-14)return;
  for(auto mode:modes){
   double angle=tau*mode.hz/48000.;
   double r=exp(-1./((470.+205.*sustain)*decayScale*sqrt(900./mode.hz)));
   Bin pole=polar(r,angle),state{};
   for(int k=0;k<end-hit;k++){
    state=state*pole+impulse[k];
    response[k]+=mode.strength*sqrt(1.-r)*state.real();
   }
  }
  double energy=0;
  for(double f:response)energy+=f*f;
  double gain=amount*min(3.,sqrt(e/max(1.e-15,energy)));
  for(int i=hit;i<end;i++){
   double f=response[i-hit]*gain*sat((end-i-1)/720.)*sat((i-hit)/96.);
   x[i].l+=f;x[i].r+=f;
  }
 }
};
// Broad pass for adaptive pure whooshes. Share grain offsets across
// all four stems and both channels to preserve the source phase relationships.
void broadPass(array<Track*,8>&lane,const Params&v,int center){
 const int n=int(lane[1]->size());
 if(n<4096||center<1800||n-center<1800)return;
 double amount=sat((1.40-n/48000.)/.68);
 auto active=[&](int j){return audible(v,j)&&!v[at(j,LOCK)];};
 // Monotonic continuous read with no splice or phase reset. Limit
 // stretching on the long pass, anchor pass timing with smooth edge fades.
 vector<double> pos(n),rate(n);
 for(int i=0;i<n;i++){

  double k=.06+.20*amount;
  double u=(i-center)/4800.;
  pos[i]=center+(i-center)*(1.-k)-.09*4800.*(abs(u)+log1p(exp(-2.*abs(u)))-log(2.));
  rate[i]=1.-k-.09*tanh(u);
 }
 double width=v[CENTERED]?0.:sat(v[PAN]*.01);
 for(int j=0;j<4;j++)if(active(j)){
  Track&x=*lane[j];Track y(n);
  // Only suppress narrow, pitched texture around the pass.
  double ring=0;
  if(j==2||j==3){
   constexpr int N=2048;
   vector<Bin> frame(N);
   double total=0,peaks=0;
   for(int a=max(0,center-7200);a+N<=min(n,center+10560);a+=N/2){
    for(int k=0;k<N;k++)frame[k]=Bin(x[a+k].l,x[a+k].r)*(.5-.5*cos(tau*k/N));
    pass_detail::fft(frame,false);
    double pk=0;
    for(int k=30;k<245;k++){
     double e=norm(frame[k])+norm(frame[N-k]);pk=max(pk,e);total+=e;
    }
    peaks+=pk;
   }
   ring=sat((peaks/(total+1.e-16)-.05)/.16);
  }
  Sample stream;stream.hz=48000;stream.v.resize(n);stream.side.resize(n);
  for(int i=0;i<n;i++){stream.v[i]=x[i].l;stream.side[i]=x[i].r;}
  for(int i=0;i<n;i++){
   double r=0,l=sampleAt(stream,pos[i],rate[i],0,n,&r);
   double fade=sat(min(i,n-1-i)/1440.);y[i]={l*fade,r*fade};
  }
  // Dampen isolated ringing with stereo-linked soft spectral masks.
  constexpr int size=2048,hop=512;
  vector<Bin> left(size),right(size);vector<double> win(size),mag(size/2+1),hold(size/2+1);
  Track clean(n);
  U streamSeed=U(v[SEED])+j*1337u;
  vector<Bin> phase(size/2);
  vector<double> drift(size/2);
  // Stereo-linked inter-frame phase advance. Sustained partials have
  // consistent rotation even when they sit between FFT bins.
  vector<Bin> prevL(512),prevR(512),rotation(512);
  vector<double> stable(512);
  vector<double> envL(350),envR(350),sumL(380),sumR(380);
  for(int k=0;k<size;k++)win[k]=.5-.5*cos(tau*k/size);
  for(int a=hop-size;a<n;a+=hop){
   for(int k=0;k<size;k++){
    Frame f=a+k<0||a+k>=n?Frame{}:y[a+k];
    left[k]=f.l*win[k];right[k]=f.r*win[k];
   }
   pass_detail::fft(left,false);pass_detail::fft(right,false);
   for(int k=0;k<=size/2;k++)mag[k]=sqrt(norm(left[k])+norm(right[k]));
   for(int k=2;k<512;k++){
    Bin step=left[k]*conj(prevL[k])+right[k]*conj(prevR[k]);
    double energy=mag[k]*mag[k]+norm(prevL[k])+norm(prevR[k]);
    rotation[k]=.79*rotation[k]+step*(.42/(energy+1.e-20));
    prevL[k]=left[k];prevR[k]=right[k];
    double confidence=sat((abs(rotation[k])-.48)/.39);
    stable[k]+=.32*(confidence*confidence*(3.-2.*confidence)-stable[k]);
   }
   for(int k=8;k<512;k++){
    double bed=0;
    for(int q=3;q<=8;q++)bed+=(mag[k-q]+mag[k+q])/12.;
    double tone=sat((mag[k]/(bed+1.e-12)-1.6)/3.5);
    hold[k]+=.44*(tone-hold[k]);
    double cut=sat((k-8.)/12.)*(.48+.52*sat((a+size/2-center)/2900.));
    double g=exp(-cut*(1.94*hold[k]+.26*tone+.68*stable[k]*hold[k]));
    left[k]*=g;right[k]*=g;left[size-k]*=g;right[size-k]*=g;
   }
   // Diffuse partials over a local spectral envelope with continuous
   // phase advance between overlapping frames, retaining the dry core.
   for(int k=0;k<379;k++){
    sumL[k+1]=sumL[k]+norm(left[k]);sumR[k+1]=sumR[k]+norm(right[k]);
   }
   for(int k=2;k<350;k++){
    double el=0,er=0;
    int rad=min(k-1,4+k/18);
    el=sqrt(max(0.,sumL[k+rad+1]-sumL[k-rad]));
    er=sqrt(max(0.,sumR[k+rad+1]-sumR[k-rad]));
    double time=(a+size/2-center)/48000.;
    double inertia=.28-.075*tanh(time/.068)-.054*sat((k-17.)/74.);
    envL[k]+=inertia*(el-envL[k]);envR[k]+=inertia*(er-envR[k]);
    double gain=1.17/sqrt(2.*rad+1.);
    Bin advance=polar(1.,tau*(k%4)*.25);
    // Keep the diffuse layer continuous through the pass. Limit the
    // amplitude modulation created by random phase cancellation.
    double r=noise(streamSeed);
    double high=sat((k-31.)/59.);
    drift[k]=.76*drift[k]+.67*r;
    Bin next=phase[k]*advance*.86+polar(.51,tau*r);
    if(high>0.){
     Bin coherent=a==hop-size?polar(1.,tau*r):phase[k]*advance*polar(1.,.68*drift[k]);
     next=(1.-high)*next+high*coherent;
     next*=1.+high*(1./max(.55,abs(next))-1.);
    }
    phase[k]=next;
    double tail=.5+.5*tanh((time-.036)/.058);
    double wet=sat((k-2.)/7.)*(j==1?.69:.55)*sat((350.-k)/70.);
    wet+=.13*tail*sat((k-3.)/8.)*sat((300.-k)/60.);
    // Preserve moving air detail. Diffuse persistent narrow peaks
    // gradually, without opening/closing bins on individual frames.
    double ridge=(stable[k-1]+2.*stable[k]+stable[k+1])*.25;
    double blend=sat((k-12.)/22.)*sat((350.-k)/70.);
    wet+=blend*(.18*ridge*(1.-wet)+.078*(1.-ridge)*(.92-.47*tail));
    left[k]=(1.-wet)*left[k]+wet*gain*(.06*el+.94*envL[k])*phase[k];
    right[k]=(1.-wet)*right[k]+wet*gain*(.06*er+.94*envR[k])*phase[k];
    left[size-k]=conj(left[k]);right[size-k]=conj(right[k]);
   }
   pass_detail::fft(left,true);pass_detail::fft(right,true);
   for(int k=max(0,-a);k<min(size,n-a);k++){
    clean[a+k].l+=left[k].real()*win[k]/1.5;
    clean[a+k].r+=right[k].real()*win[k]/1.5;
   }
  }
  y.swap(clean);
  auto lo=bandBase(y,1600.),bass=bandBase(y,145.),bodyBand=bandBase(y,780.);
  double mid=0,side=0,cross=0,ref=0;
  for(int i=0;i<n;i++){
   double m=(y[i].l+y[i].r)*.5,s=(y[i].l-y[i].r)*.5;
   mid+=.0016*(m*m-mid);side+=.0016*(s*m-side);
   double pan=clamp(side/(mid+1.e-12),-.85,.85);
   auto tap=[&](int k){return k<0?0.:.5*(lo[k].l+lo[k].r-bass[k].l-bass[k].r);};
   double field=width*(1.18*tap(i-397)-.84*tap(i-653)+.62*tap(i-977));
   double edge=sat(min(i,n-1-i)/256.);
   cross+=.0014*(field*m-cross);ref+=.0014*(m*m-ref);
   double diffuse=edge*(field-clamp(cross/(ref+1.e-12),-.85,.85)*m-.78*width*pan*m);
   double phase=(i-center)/48000.;
   double focus=exp(-pow((phase+.013)/.029,2));
   double dark=(.88-.31*exp(-pow((phase+.012)/.057,2))-.54*exp(-pow((phase+.139)/.083,2)))*sat(v[AIR]*.024)*edge;
   double tone=(.49+.38*focus)*edge;
   if(j==2){double suppress=ring*.8*exp(-pow((phase-.027)/.155,2));tone-=suppress;dark+=suppress*(1.-dark);}
   if(j==3)tone-=ring*.44*sat((phase+.025)/.1);
   x[i]={y[i].l+dark*(lo[i].l-y[i].l)+diffuse+tone*(bodyBand[i].l-bass[i].l),
         y[i].r+dark*(lo[i].r-y[i].r)-diffuse+tone*(bodyBand[i].r-bass[i].r)};
   scale(x[i],(1.+.56*focus+.34*sat((abs(phase)-.10)/.09))*(j==2?1.-.72*ring:j==3?1.-.24*ring:j==0?1.32:1.));
  }
 }
 // Derive common band gains from the moving bus, then apply to each
 // stem. Identical stereo gains keep the existing motion and mono image.
 Track bus(n);
 for(int j=0;j<4;j++)if(active(j))for(int i=0;i<n;i++){
  bus[i].l+=(*lane[j])[i].l;bus[i].r+=(*lane[j])[i].r;
 }
 constexpr int N=1024,H=240;
 vector<Bin> bins(N);
 vector<double> window(N);
 for(int k=0;k<N;k++)window[k]=.5-.5*cos(tau*k/N);
 vector<array<double,4>> curves;
 double spread=.115+.045*amount,peak=0;
 for(int i=0;i<=n+H;i+=H){
  for(int k=0;k<N;k++){
   int idx=i+k-N/2;
   bins[k]=idx<0||idx>=n?Bin{}:window[k]*Bin(bus[idx].l,bus[idx].r);
  }
  pass_detail::fft(bins,false);
  double total=0,midEnergy=0,brightness=0;
  for(int k=1;k<N/2;k++){
   double e=norm(bins[k])+norm(bins[N-k]),hz=k*48000./N;
   total+=e;brightness+=hz*e;
   if(hz>=250&&hz<1800)midEnergy+=e;
  }
  peak=max(peak,total);
  curves.push_back({total,midEnergy/(total+1.e-15),brightness/(total+1.e-15),0.});
 }
 if(peak<1.e-10)return;
 double air=sat(v[AIR]*.022);
 for(int k=0;k<int(curves.size());k++){
  auto&g=curves[k];
  double u=(k*H-center)/(48000.*spread);
  double focus=exp(-pow((u+.06)/.20,2));
  // Spread the return of the source colour over the outgoing pass.
  // Keep the approach fixed and avoid a second narrow brightness spike.
  double release=sat(u/.42);
  release=release*release*(3.-2.*release);
  double rear=exp(-pow((u-.69)/.32,2));
  rear+=release*(.86*exp(-pow((u-.70)/.398,2))-rear);
  double shoulder=exp(-pow((u+.80)/.36,2))+.94*rear;
  double turn=exp(-pow((u-.13)/.32,2));
  double motion=(.51+.39*amount)*air*sat(g[0]*580./peak);
  double fill=clamp((.21-g[1])*12.,-1.9,2.4);
  double gain=amount*(4.8*focus-2.6*exp(-u*u/.43)+.4*shoulder);
  double body=fill+.65+amount*6.35+shoulder*7.5-turn*1.8-1.45*(1.-amount);
  double clarity=clamp((235.-g[2])*.012,-2.,1.2);
  double sweep=exp(-pow((u+.88)/.24,2))+.84*exp(-pow((u-.72)/.21,2));
  sweep+=release*(.59*exp(-pow((u-.715)/.31,2))-.84*exp(-pow((u-.72)/.21,2)));
  double high=clarity+shoulder*10.+11.5*sweep-5.2*turn;
  g={gain-4.4*shoulder*motion,gain+body*motion,gain+high*motion,gain+(min(8.,high)-4.)*motion};
 }
 vector<array<double,4>> levels=curves;
 for(int k=0;k<int(curves.size());k++)for(int band=0;band<4;band++){
  double db=0;
  for(int m=-5;m<=5;m++)db+=curves[clamp(k+m,0,int(curves.size())-1)][band]*(6-abs(m))/36.;
  if(band>=2 && k*H>center){
   double slow=0;
   for(int m=-10;m<=10;m++)slow+=curves[clamp(k+m,0,int(curves.size())-1)][band]*(11-abs(m))/121.;
   double fade=sat((k*H-center)/2880.);
   db+=fade*fade*(3.-2.*fade)*(slow-db);
  }
  levels[k][band]=exp(.11512925*db);
 }
 for(int j=0;j<4;j++)if(active(j)){
  auto&x=*lane[j];auto low=bandBase(x,170.),core=bandBase(x,700.),airband=bandBase(x,3200.);
  for(int i=0;i<n;i++){
   double w=double(i%H)/H,edge=sat(min(i,n-1-i)/256.);
   double a[4];
   for(int k=0;k<4;k++)a[k]=1.+edge*((1.-w)*levels[i/H][k]+w*levels[i/H+1][k]-1.);
   auto sum=[&](double l,double c,double h,double dry){return a[0]*l+a[1]*(c-l)+a[2]*(h-c)+a[3]*(dry-h);};
   x[i]={sum(low[i].l,core[i].l,airband[i].l,x[i].l),sum(low[i].r,core[i].r,airband[i].r,x[i].r)};
  }
 }

 // Smooth only fast upper-band amplitude flutter. Common control preserves
 // stereo placement and relative levels. Limit gain in gaps and at the edges.
 fill(bus.begin(),bus.end(),Frame{});
 for(int j=0;j<4;j++)if(active(j))for(int i=0;i<n;i++){
  bus[i].l+=(*lane[j])[i].l;bus[i].r+=(*lane[j])[i].r;
 }
 auto treble=[](const Track&x){
  auto out=x;
  for(int stage=0;stage<2;stage++){
   auto lp=bandBase(out,1940.);
   for(int i=0;i<int(x.size());i++){out[i].l-=lp[i].l;out[i].r-=lp[i].r;}
  }
  return out;
 };
 auto smooth=[](vector<double>&e,double ms){
  double a=1.-exp(-1./(48.*ms)),z=0;
  for(auto&x:e){z+=a*(x-z);x=z;}
  z=0;
  for(auto it=e.rbegin();it!=e.rend();++it){z+=a*(*it-z);*it=z;}
 };
 // Detect rapid beats in the low mids separately from the slower pass.
 // Apply a common, bounded gain to preserve the four stem sum and stereo image.
 auto bodyBand=[](const Track&x){
  auto top=bandBase(x,1250.),bottom=bandBase(x,155.);
  for(size_t i=0;i<x.size();i++){
   top[i].l-=bottom[i].l;top[i].r-=bottom[i].r;
  }
  return top;
 };
 {
  auto body=bodyBand(bus);
  vector<double> local(n),trend(n);
  double maxE=0;
  for(int i=0;i<n;i++){
   local[i]=trend[i]=body[i].l*body[i].l+body[i].r*body[i].r;
   maxE=max(maxE,local[i]);
  }
  smooth(local,2.6);smooth(trend,21.);
  const double floor=max(1.e-16,maxE*.00028);
  for(int i=0;i<n;i++){
   double t=(i-center)/48000.;
   double protect=1.-.54*exp(-pow(t/.026,2));
   double g=pow((trend[i]+floor)/(local[i]+floor),.60);
   local[i]=(clamp(g,.56,1.46)-1.)*protect*sat(trend[i]/floor);
  }
  smooth(local,2.);
  for(int j=0;j<4;j++)if(active(j)){
   auto&x=*lane[j];auto band=bodyBand(x);
   for(int i=0;i<n;i++){
    double g=local[i]*sat(min(i,n-1-i)/480.);
    x[i].l+=g*band[i].l;x[i].r+=g*band[i].r;
    bus[i].l+=g*band[i].l;bus[i].r+=g*band[i].r;
   }
  }
 }
 // Tame short outgoing mid-band bursts, linked across the stereo stems.
 {
  auto presence=[](const Track&x){
   auto top=bandBase(x,4050.),bottom=bandBase(x,940.);
   for(size_t i=0;i<x.size();i++){
    top[i].l-=bottom[i].l;top[i].r-=bottom[i].r;
   }
   return top;
  };
  auto band=presence(bus);
  vector<double> fast(n),slow(n);
  double peakE=0;
  for(int i=0;i<n;i++){
   fast[i]=slow[i]=band[i].l*band[i].l+band[i].r*band[i].r;
   peakE=max(peakE,fast[i]);
  }
  smooth(fast,1.8);smooth(slow,12.);
  double noiseFloor=max(1.e-15,peakE*.00012);
  for(int i=0;i<n;i++){
   double g=pow((slow[i]+noiseFloor)/(fast[i]+noiseFloor),.48);
   fast[i]=(clamp(g,.68,1.32)-1.)*sat(slow[i]/noiseFloor);
  }
  smooth(fast,1.45);
  for(int j=0;j<4;j++)if(active(j)){
   auto&x=*lane[j];auto part=presence(x);
   for(int i=0;i<n;i++){
    double t=sat((i-center)/1920.);
    double g=fast[i]*t*t*(3.-2.*t)*sat((n-1-i)/480.);
    x[i].l+=g*part[i].l;x[i].r+=g*part[i].r;
    bus[i].l+=g*part[i].l;bus[i].r+=g*part[i].r;
   }
  }
 }
 auto brightBus=treble(bus);
 vector<double> fast(n),slow(n);
 double maxPower=0;
 for(int i=0;i<n;i++){
  double l=brightBus[i].l,r=brightBus[i].r;
  fast[i]=slow[i]=l*l+r*r;maxPower=max(maxPower,fast[i]);
 }
 smooth(fast,1.9);smooth(slow,19.);
 double floor=max(1.e-14,maxPower*.00002);
 for(int i=0;i<n;i++){
  double g=pow((slow[i]+floor)/(fast[i]+floor),.66);
  fast[i]=(clamp(g,.51,1.6)-1.)*sat(slow[i]/floor);
 }
 smooth(fast,1.25);
 for(int j=0;j<4;j++)if(active(j)){
  auto&x=*lane[j];auto hi=treble(x);
  for(int i=0;i<n;i++){
   double g=fast[i]*sat(min(i,n-1-i)/512.);
   x[i].l+=g*hi[i].l;x[i].r+=g*hi[i].r;
  }
 }

}
// Reconstruct a continuous pressure and air field from this lane's
// spectrum. Independent phases avoid repeating the recorded attack.
// Spread only the upper part of the recorded crack. Four incommensurate
// allpasses break up discrete repeats without changing the dry onset.
void tameRinging(Track& x,int hit,double depth){
 constexpr int N=4096;
 int n=int(x.size()),start=max(0,hit-384);
 if(depth<=0.||start+N>n)return;
 vector<Bin> spec(N);
 for(int k=0;k<N;k++){
  auto f=x[start+k];
  spec[k]=Bin(f.l,f.r)*(.5-.5*cos(tau*k/N));
 }
 pass_detail::fft(spec,false);
 auto energy=[&](int i){return norm(spec[i])+norm(spec[N-i]);};
 vector<pair<double,int>> peaks;
 for(int k=70;k<720;k++){
  double p=energy(k);
  if(p<1.e-12||p<energy(k-1)||p<=energy(k+1))continue;
  double nearby=0.;
  for(int i=4;i<=16;i++)nearby+=energy(k-i)+energy(k+i);
  if(p>nearby*.32)peaks.emplace_back(p,k);
 }
 sort(peaks.rbegin(),peaks.rend());
 vector<int> used;
 for(auto peak:peaks){
  int k=peak.second;
  if(any_of(used.begin(),used.end(),[&](int i){return abs(i-k)<max(6,k/10);}))continue;
  double theta=tau*k/N,alpha=sin(theta)/16.,c=2.*cos(theta);
  Frame u{},v{};
  for(int i=start;i<min(n,hit+14400);i++){
   double t=(i-hit)/48.;
   double wet=.73*depth*sat((t-3.)/14.)*sat((300.-t)/70.);
   auto reduce=[&](double& sample,double& a,double& b){
    double state=(sample+c*a-(1.-alpha)*b)/(1.+alpha);
    sample-=wet*alpha*(state-b);b=a;a=state;
   };
   reduce(x[i].l,u.l,v.l);reduce(x[i].r,u.r,v.r);
  }
  used.push_back(k);if(used.size()==3)break;
 }
}
void contactScatter(Track& x,int hit,double amount,double metal){
 int a=max(0,hit-2880),b=min(int(x.size()),hit+20640);
 if(b-a<4096||amount<=0.)return;
 Track wet(x.begin()+a,x.begin()+b);
 auto low=bandBase(wet,2400.),top=bandBase(wet,12500.);
 double energy=0.,total=0.;
 for(int k=0;k<b-a;k++){
  double t=(a+k-hit)/48.;
  double w=sat((t+60.)/12.)*sat((72.-t)/32.);
  auto& f=wet[k];
  total+=w*w*(f.l*f.l+f.r*f.r);
  f={w*(top[k].l-low[k].l),w*(top[k].r-low[k].r)};
  energy+=f.l*f.l+f.r*f.r;
 }
 if(energy<1.e-12)return;
 for(int d:{239,379,601,947,1279,1543}){
  Track ring(d);
  for(int k=0;k<b-a;k++){
   auto& f=wet[k];auto& z=ring[k%d];
   Frame out{z.l-.69*f.l,z.r-.69*f.r};
   z={f.l+.69*out.l,f.r+.69*out.r};
   f=out;
  }
 }
 double level=amount*clamp(.94*sqrt(total/energy),1.15,3.2);
 for(int k=0;k<b-a;k++){
  double t=(a+k-hit)/48.;
  double gate=sat((t-6.)/42.);
  double gain=level*exp(-max(0.,t-75.+46.*metal)/(112.-67.*metal))*gate*gate*(3.-2.*gate)*sat((b-a-1-k)/1920.);
  x[a+k].l+=gain*wet[k].l;x[a+k].r+=gain*wet[k].r;
 }
}
// Derive the field from the selected region, including when Body is muted.
// Only descriptors are shared, never the dry samples.
struct PassSignature {
 unsigned seed=2166136261u;
 double attack=.5,brightness=.5,ring=.5,base=82.,duration=1.;
 void scan(const Sample& w,int lo,int hi,double mass,double speed){
  if(hi-lo<128||w.hz<8000)return;
  int hop=max(1,(hi-lo)/32000),anchor=lo;
  double peak=0,total=0,flux=0,last=0;
  for(int i=lo;i<hi;i+=hop){
   double e=w.energyAt(i);
   if(e>peak){peak=e;anchor=i;}
   total+=e;flux+=abs(e-last);last=e;
  }
  if(total<1.e-12)return;
  attack=sat(.17*log(peak*(hi-lo)/(hop*total))+.16*flux/total);
  int n=min(hi-lo,min(4096,w.hz/12));
  int start=clamp(anchor-n/3,lo,hi-n);
  vector<Bin> spec(4096);
  double early=0,late=0;
  for(int i=0;i<n;i++){
   int k=start+i;
   spec[i]=Bin(w.v[k],w.side.empty()?0.:w.side[k])*(.5-.5*cos(tau*i/n));
   if(i%19==0)seed=(seed^unsigned(65535.*sat(w.energyAt(k)/peak)))*16777619u;
   if(anchor+i<hi)(i<n/3?early:late)+=w.energyAt(anchor+i);
  }
  ring=sat(late/(early+late+1.e-18));
  pass_detail::fft(spec,false);
  double sum=0,centroid=0,low=0,root=0;
  for(int k=1;k<2048;k++){
   double hz=k*w.hz/4096.;
   double e=norm(spec[k])+norm(spec[4096-k]);
   sum+=e;centroid+=e*hz;
   if(hz>=42.&&hz<680.){low+=e;root+=e*hz;}
  }
  brightness=sat(log1p(centroid/(sum+1.e-18)/300.)/3.);
  double f=low>sum*.0001?root/low:105.+220.*brightness;
  base=clamp(49.+.094*f+16.*attack-13.*ring,54.,116.);
  duration=clamp((.78+.45*ring+.32*mass-.13*attack)/sqrt(clamp(speed,.5,2.)),.66,1.48);
 }
};
// Diffuse above the bass in the side channel only. Bound side energy
// against the local mid envelope without changing the mono sum.
void passSpace(Track& x,int hit,double width,double amount,const PassSignature& src){
 if(!width||amount<=0)return;
 int a=max(0,hit-15360),b=min(int(x.size()),hit+28800);
 if(b-a<1024)return;
 vector<double> delay(149+src.seed%137);
 double lp=0,me=0,se=0;
 for(int i=a;i<b;i++){
  double t=(i-hit)/48.,mid=.5*(x[i].l+x[i].r),side=.5*(x[i].l-x[i].r);
  lp+=.024*(mid-lp);
  double in=mid-lp;
  auto& tap=delay[(i-a)%delay.size()];
  double diffuse=tap-.61*in;tap=in+.61*diffuse;
  double bloom=sat((t-8.)/105.)*exp(-max(0.,t-173.)/(168.*src.duration));
  double spread=.24*exp(-pow((t+119.)/95.,2))+.64*bloom;
  double wet=amount*sat(min(i-a,b-i-1)/1440.);
  double candidate=side*(1.+abs(width)*(spread-.22*exp(-pow(t/27.,2))))+width*spread*diffuse;
  me+=.001*(mid*mid-me);se+=.001*(candidate*candidate-se);
  double delta=wet*(candidate*min(1.,sqrt((me+1.e-14)/(se+1.e-14)))-side);
  x[i].l+=delta;x[i].r-=delta;
 }
}
void passField(Track& x,int hit,int j,double drive,double mass,double width,double dop,
               double speed,double distance,const PassSignature& src){
 // Effective size from mass at constant density. Keep the pressure
 // bounded even on a fast pass with a very small closest approach.
 double radius=cbrt(.08+.92*sat(mass));
 double velocity=clamp(speed,.25,3.);
 double proximity=2.4/(.75+max(.2,distance));
 double pressure=tanh(.82*velocity*velocity*proximity*radius);
 double span=clamp((.48+.77*radius)/sqrt(velocity),.59,1.65);
 double recovery=span*(78.+72.*radius)*sqrt(src.duration);
 double returnRate=1.-exp(-tau*(j==0?3100.-1250.*radius:172.)/48000.);
 double returnMid=0.,returnSide=0.;
 int n=int(x.size());
 int a=max(0,hit-27840),b=min(n,hit+33600),len=b-a;
 if(len<4096||drive<=0)return;
 constexpr int N=2048;
 vector<Bin> frame(N);
 vector<double> power(N/2+1);
 double peak=0;
 for(int start=a;start+N<=b;start+=N/2){
  double e=0;
  for(int k=0;k<N;k++){
   auto f=x[start+k];
   frame[k]=Bin(f.l,f.r)*(.5-.5*cos(tau*k/N));
   e+=norm(frame[k]);
  }
  peak=max(peak,e);
  pass_detail::fft(frame,false);
  for(int k=1;k<N/2;k++)power[k]+=norm(frame[k])+norm(frame[N-k]);
 }
 if(peak<1.e-12)return;
 double ref=sqrt(peak/(.75*N));
 int size=1;while(size<len)size*=2;
 vector<Bin> bed(size);
 unsigned seed=src.seed^(0x354ac141u+unsigned(j)*127u);
 auto phase=[&](){seed=1664525u*seed+1013904223u;return polar(1.,tau*double(seed)/4294967296.);};
 // Use a broad spectral envelope, preserving material while suppressing whistles.
 double sum=0;
 for(int k=1;k<size/2;k++){
  double hz=48000.*k/size;
  if((j==5&&hz>310)||(j==0&&(hz<520||hz>15200))||(j==7&&(hz<130||hz>3900)))continue;
  double pos=double(k)*N/size;
  int bin=int(pos),r=max(2,bin/6);
  double p=0;
  for(int h=max(1,bin-r);h<=min(N/2-1,bin+r);h++)p+=power[h];
  double level=pow(p/(2*r+1),.28);
  auto bell=[&](double freq,double spread){double y=log(hz/freq)/spread;return exp(-.5*y*y);};
  level*=j==5?bell(.52*(154.-96.*radius)+.48*src.base,.39+.16*src.ring):j==0?bell(3860.-1130.*radius+2050.*src.brightness,.68):bell(510.,.71);
  auto mid=phase()*level,side=phase()*(level*width*(j==5?.63:1.10));
  bed[k]=mid+Bin(0.,1.)*side;bed[size-k]=conj(mid)+Bin(0.,1.)*conj(side);
  sum+=level*level;
 }
 if(sum<1.e-15)return;
 pass_detail::fft(bed,true);
 double normGain=ref*drive*size/sqrt(.5*sum);
 // Follow the actual air lane with a slow, bounded stereo envelope.
 vector<double> drift;
 if(j==0){
  drift.resize(len);
  for(int k=0;k<len;k++){
   auto f=x[a+k];drift[k]=.5*(f.l*f.l+f.r*f.r);
  }
  drift=smooth(drift,1584);
 }
 double lpMid=0,lpSide=0;
 for(int k=0;k<len;k++){
  double t=(a+k-hit)/48.;
  double fade=sat(min(k,len-1-k)/2160.);

  double release=src.duration*(j==5?1.07:j==0?.83+.29*src.ring:.95);
  double shock=sat((t+7.)/(25.-11.*src.attack))*exp(-max(0.,t-44.)/((103.+90.*mass)*release));
  double travel=t/(span*(j==0?.82+.25*src.ring:1.05));
  double front=exp(-.5*pow((travel+86.)/175.,2));
  double air=exp(-.5*pow((travel+55.)/123.,2));
  double envelope=j==5?.50*front+.91*shock+.48*exp(-.5*pow((t+21.)/48.,2)):
                  j==0?.61*air+.24*shock:.23*shock;
  // Continuous Doppler bend with fixed endpoints, strongest in the air band.
  double u=double(k)/(len-1);
  double warp=dop*(j==0?.12:j==5?.052:.034)*len*4.*u*(1.-u);
  double pos=clamp(k+warp,0.,double(len-1));
  int l=int(pos);
  double q=pos-l;
  auto v0=bed[max(0,l-1)],v1=bed[l],v2=bed[min(l+1,len-1)],v3=bed[min(l+2,len-1)];
  auto sample=v1+.5*q*(v2-v0+q*(2.*v0-5.*v1+4.*v2-v3+q*(3.*(v1-v2)+v3-v0)));
  double mid=.5*sample.real(),side=.5*sample.imag();
  if(j==0){
   double motion=sat(sqrt(drift[k])/ref);
   double approach=exp(-.5*pow((t+36.)/(t<-36.?142.:69.),2));
   double eddy=sin(t*(.023+.024*src.attack)+double(src.seed%97))*
               sin(t*(.057+.027*src.brightness)+double(src.seed%41));
   double cutoff=1900.+approach*(3250.+2400.*motion+1300.*src.brightness+950.*eddy);
   envelope*=1.+.19*eddy;
   double alpha=1.-exp(-tau*cutoff/48000.);
   lpMid+=alpha*(mid-lpMid);lpSide+=alpha*(side-lpSide);
   mid=lpMid;side=lpSide*1.15;
   envelope*=(.87+.46*motion)*(.89+.30*approach);
  }
  double pan=width*tanh(t/115.)*(j==5?.17:.50);
  double g=fade*normGain*envelope;
  if(j==5)g*=.88+1.23*exp(-.5*pow((t-8.)/52.,2));
  if(j==0)g*=.95+.60*exp(-.5*pow((t+98.)/77.,2));
  if(j==0||j==5){
   // Peak compression ahead of the strike, leaving room for Crack/Punch.
   double push=exp(-.5*pow((travel+58.)/(travel<-58.?94.:32.),2));
   if(j==5){
    double arrival=sat((t+42.)/42.);
    arrival*=arrival*(3.-2.*arrival);
    g*=.52+.48*arrival+pressure*(.25*push+.20*arrival);
   }else g*=.82+.28*pressure+pressure*push*.49;
   // A separate section of the same stochastic field drives a darker,
   // outward-moving release. No replay of the attack or dry signal.
   // Gradually lower the pressure field after contact, preserving phase.
   double elapsed=max(0.,t);
   double read=k-(j==5?(.32+.14*mass)*48.*(elapsed-38.*(1.-exp(-elapsed/38.))):0.);
   read=clamp(read,0.,double(len-1));
   int idx=int(read);
   auto lowered=bed[idx]+(read-idx)*(bed[min(idx+1,len-1)]-bed[idx]);
   double blend=j==5?exp(-.5*pow((t-59.)/39.,2)):0.;
   auto wake=bed[k]+blend*(2.25*lowered-.72*bed[k]);
   returnMid+=returnRate*(.5*wake.real()-returnMid);
   returnSide+=returnRate*(.5*wake.imag()-returnSide);
   double u=max(0.,t-12.)/recovery;
   double flow=u*u*exp(2.*(1.-u))*fade*normGain*pressure*radius;
   double back=width*tanh(u)*(j==0?.42:.12);
   double tail=flow*(j==0?.85:1.78);
   x[a+k].l+=tail*(returnMid*(1.+back)+returnSide);
   x[a+k].r+=tail*(returnMid*(1.-back)-returnSide);
  }
  x[a+k].l+=g*(mid*(1.-pan)+side);
  x[a+k].r+=g*(mid*(1.+pan)-side);
 }
}
// A single bank of damped modes keeps ringing through the handoff from
// moving air to contact. Only the active, automatically routed lanes excite it.
// Keep the leading edge but damp the pitched, sustained part of a hard
// contact. Use one envelope for both channels to preserve the stereo image.
void dampContact(Track& x,int hit,int j,double amount){
 int a=max(0,hit-960),b=min(int(x.size()),hit+28800);
 if(amount<=0||b-a<960)return;
 Track part(x.begin()+a,x.begin()+b);
 auto bass=bandBase(part,180.),upper=bandBase(part,3900.);
 vector<double> band(part.size());
 for(int k=0;k<int(part.size());k++){
  auto l=upper[k].l-bass[k].l,r=upper[k].r-bass[k].r;
  band[k]=l*l+r*r;
 }
 auto env=smooth(band,720);
 double peak=*max_element(env.begin(),env.end());
 if(peak<1.e-12)return;
 for(int i=a;i<b;i++){
  int k=i-a;
  double ms=(i-hit)/48.,ring=sat((ms-21.)/109.);
  double density=sqrt(env[k]/peak);
  double wet=amount*sat(min(k,b-i-1)/720.)*sat((ms+3.)/12.);
  double cut=wet*min(.92,(j==7?.84:.64)*ring+.21*density);
  double tail=wet*ring*(j==7?.54:.22);
  auto reduce=[&](double f,double lo,double hi){
   return f-cut*(hi-lo)-tail*(.55*lo+f-hi);
  };
  x[i]={reduce(x[i].l,bass[k].l,upper[k].l),reduce(x[i].r,bass[k].r,upper[k].r)};
 }
}
void sharedContact(array<Track*,8>& lanes,const Params& v,const array<Audio,8>& sources,
                   unsigned mask,int center,double width,double force,const ContactModes& material){
 int n=int(lanes[1]->size());
 if(!v[ADAPT]||v[SOLO]||force<=0||n<4096||!sources[1])return;
 int motion=-1,contact=-1;
 auto eligible=[&](int j){
  return audible(v,j)&&!v[at(j,LOCK)]&&sources[j]&&int(lanes[j]->size())==n&&
   (sources[j]==sources[1]||(mask&(1u<<j)))&&peakOf(*lanes[j])>1.e-6;
 };
 for(int j:{0,2,3,1})if(eligible(j)){motion=j;break;}
 for(int j:{6,4,5})if(eligible(j)){contact=j;break;}
 if(motion<0||contact<0)return;
 int hit=center+int(n*(v[at(contact,POS)]-50+v[IMPACTSHIFT])*.01);
 if(hit<960||hit>=n-960||abs(hit-center)>7200)return;
 auto& air=*lanes[motion];auto& hitTrack=*lanes[contact];
 int start=max(0,hit-17280),end=min(n,hit+20160);
 double pa=0,pc=0;
 for(int i=start;i<end;i++){
  pa=max({pa,abs(air[i].l),abs(air[i].r)});
  pc=max({pc,abs(hitTrack[i].l),abs(hitTrack[i].r)});
 }
 if(min(pa,pc)<1.e-6)return;
 struct Pole{double angle,radius,gain;Bin left{},right{};};
 vector<Pole> bank;
 auto add=[&](double hz,double w){
  double r=exp(-tau*max(18.,hz*.105)/48000.);
  bank.push_back({tau*hz/48000.,r,w*sqrt(1.-r*r)});
 };
 add(190.,.36);add(520.,.38);add(1550.,.35);
 for(auto m:material.modes)add(m.hz,.66*m.strength);
 Track response(end-start);
 double dop=sat(v[DOP]*.01),prevL=0,prevR=0;
 for(int i=start;i<end;i++){
  double t=(i-hit)/48.,u=sat((t+26.)/98.);
  u=u*u*(3.-2.*u);
  double bend=1.-dop*.29*tanh((t+5.)/69.);
  double flow=(1.-u)*exp(-.5*pow((t+60.)/125.,2));
  double strike=sat((t+3.)/10.)*exp(-max(0.,t-19.)/78.);
  auto excite=[&](double a,double c,double& z){
   double input=flow*a/pa+.85*strike*c/pc;
   z+=.022*(input-z);return input-z;
  };
  double l=excite(air[i].l,hitTrack[i].l,prevL),r=excite(air[i].r,hitTrack[i].r,prevR);
  Frame f{};
  for(auto& p:bank){
   auto rot=polar(p.radius,p.angle*bend);
   p.left=p.left*rot+l;p.right=p.right*rot+r;
   f.l+=p.gain*p.left.real();f.r+=p.gain*p.right.real();
  }
  double pan=.38*width*tanh(t/90.);
  response[i-start]={f.l*(1.-pan),f.r*(1.+pan)};
 }
 // Carry the contact spectrum upstream on the same pressure wave.
 // Randomize phases to avoid a reversed copy of the impact.
 constexpr int fftSize=4096;
 vector<Bin> impact(fftSize),wind(fftSize);
 for(int k=0;k<fftSize;k++){
  int i=hit-384+k;if(i<0||i>=n)continue;
  auto f=hitTrack[i];impact[k]=Bin(f.l,f.r)*sat(k/384.)*sat((fftSize-1-k)/960.);
 }
 pass_detail::fft(impact,false);
 vector<double> shape(fftSize/2+1);
 for(int k=1;k<fftSize/2;k++){
  for(int h=max(1,k-9);h<=min(fftSize/2-1,k+9);h++)
   shape[k]+=norm(impact[h])+norm(impact[fftSize-h]);
  double hz=k*48000./fftSize;
  // Carry broad features of the selected material through the airborne
  // transition. No dry audio or narrow pitched oscillators are mixed in.
  double imprint=0.;
  for(auto m:material.modes){
   double d=log(hz/m.hz)/.24;
   imprint=max(imprint,m.strength*exp(-.5*d*d));
  }
  shape[k]=(1.+.78*imprint)*pow(shape[k],.40)*sat((hz-55.)/115.)*sat((10500.-hz)/4300.);
 }
 Track bridge(end-start);unsigned seed=93817;
 auto randomPhase=[&](){seed=seed*1664525u+1013904223u;return polar(1.,tau*double(seed)/4294967296.);};
 for(int offset=-fftSize/2;offset<end-start;offset+=fftSize/2){
  double t=(start+offset+fftSize/2-hit)/48.;
  double pitch=1.-.33*dop*tanh(t/115.);
  for(int k=1;k<fftSize/2;k++){
   double bin=min(fftSize*.5,k/pitch);
   int m=int(bin);
   double mag=shape[m]+(bin-m)*(shape[min(m+1,fftSize/2)]-shape[m]);
   auto mid=randomPhase()*mag,side=Bin(0.,.65*width)*randomPhase()*mag;
   wind[k]=mid+side;wind[fftSize-k]=conj(mid-side);
  }
  wind[0]=wind[fftSize/2]=0.;
  pass_detail::fft(wind,true);
  for(int k=max(0,-offset);k<min(fftSize,end-start-offset);k++){
   double w=sin(tau*.5*k/fftSize);
   auto& f=bridge[offset+k];f.l+=w*wind[k].real();f.r+=w*wind[k].imag();
  }
 }
 double amount=force*min(.55*pc,1.95*pa)/max(1.e-10,peakOf(bridge));
 double peak=peakOf(response);if(peak<1.e-8)return;
 double gain=.64*force*min(sqrt(pa*pc),2.*min(pa,pc))/peak;
 for(int i=start;i<end;i++){
  double t=(i-hit)/48.,u=sat(t/44.);
  u=u*u*(3.-2.*u);
  auto f=response[i-start];scale(f,gain*sat(min(i-start,end-i-1)/1440.));
  double transfer=exp(-.5*pow((t+32.)/(t<-32.?122.:138.),2))*sat(min(i-start,end-i-1)/1440.);
  // Duck the diffuse field just ahead of contact, then release gradually.
  double pulse=1.-.62*exp(-pow((t-2.)/(t<2.?15.:27.),2));
  f.l+=amount*bridge[i-start].l*transfer*pulse;
  f.r+=amount*bridge[i-start].r*transfer*pulse;
  scale(air[i],1.-.12*transfer*force);
  air[i].l+=(1.-u)*f.l;air[i].r+=(1.-u)*f.r;
  hitTrack[i].l+=u*f.l;hitTrack[i].r+=u*f.r;
 }
}
struct QuickFlight {
 int direction=0,curve=0;
 bool fixed=false;
 bool axial()const{return direction==2||direction==3;}
 double width(const Params& v)const{
  double w=(.15+.085*sat(v[MASS]*.01))*100./max(1.,v[SPEEDP]);
  if(fixed)w*=sqrt(lengthMs(v)*v[SPEEDP]/120000.);
  return w;
 }
 struct Travel {double position,speed;};
 // One smooth, monotonic spatial clock, pinned at contact. Speed is the
 // exact derivative, so the sample reader can use its correct bandwidth.
 Travel travel(double t,double width)const{
  if(!curve)return {t,1.};
  double r=t/sqrt(t*t+.36*width*width),k=.0054*curve;
  return {t*(1.+k*r),1.+k*r*(2.-r*r)};
 }
 double envelopeTime(double position)const{
  if(!axial())return position;
  bool nearSide=direction==2?position<0.:position>0.;
  return position*(nearSide?.78:3.);
 }
};
void independent(Track&body,Accents&out,const Params&v,const array<Audio,8>&sources,unsigned matchedMask=0,double impulse=-1.,const QuickFlight& flight={}){
 int n=int(body.size()),center=int(n*v[PASSAT]*.01);
 array<Track*,8> lane{};lane[1]=&body;
 ContactModes modes;ImpactColour colour;
 PassSignature signature;
 if(sources[1]&&v[ADAPT]&&!v[SOLO]){
  const auto& w=*sources[1];auto g=v.data()+grain(1,0);
  int size=int(w.v.size()),lo=clamp(int(g[SCANSTART]*.01*size),0,size);
  signature.scan(w,lo,clamp(int(g[SCANEND]*.01*size),lo,size),v[MASS]*.01,v[SPEEDP]*.01);
 }
 double hardness=0,sustain=0;
 if(matchedMask&&sources[1]&&v[ADAPT]&&!v[SOLO]){
  const auto&w=*sources[1];auto g=v.data()+grain(1,0);
  int size=int(w.v.size());
  int lo=clamp(int(g[SCANSTART]*.01*size),0,size),hi=clamp(int(g[SCANEND]*.01*size),lo,size);
  modes.measure(w,lo,hi);
  auto m=analyse(w,lo,hi);
  double total=0,first=0,second=0;
  for(int k=lo;k<hi;k+=max(1,(hi-lo)/24000)){
   double e=w.energyAt(k),time=double(k-lo)/w.hz;
   total+=e;first+=e*time;second+=e*time*time;
  }
  if(total>1.e-10){
   double spread=sqrt(max(0.,second/total-pow(first/total,2)));
   sustain=tanh(log(max(.005,spread)/.105));
  }
  colour.measure(m,sustain);
  hardness=tanh(.65*log(max(80.,m.centroid)/1700.)+1.8*m.attacks+.035*(m.dynamics-14.));
 }
 // Workers write disjoint stems. Keep summation, side chains and
 // the limiter on the calling thread in their original order.
 int enabled=0;
 for(int k=0;k<7;k++){
  int j=layerIds[k];lane[j]=&out[k];out[k].assign(n,{});
  if(audible(v,j))++enabled;
 }
 const bool pure=v[ADAPT]&&!v[SOLO]&&!audible(v,4)&&!audible(v,5)&&!audible(v,6)&&!audible(v,7);
 auto build=[&](int j){
  if(!audible(v,j))return;
  auto& x=*lane[j];
  if(j!=1&&sources[j]){
   bool autoLane=(matchedMask&(1u<<j))&&!v[at(j,LOCK)];
   renderLane(x,*sources[j],v,j,sources[j]==sources[1],autoLane?hardness:0.,autoLane?sustain:0.,impulse);
  }
  if(j<4&&!pure)scatter(x,j,v);
  if(j<4&&j!=1&&!v[at(j,LOCK)])turbulentField(x,v,j);
 };
 // Bound CPU and scratch memory on desktop hosts. A failed launch simply
 // leaves more work in the caller's queue.
 atomic<int> next{0};
 auto work=[&](){
  constexpr int order[]={0,2,3,6,4,5,7,1};
  for(int k=next.fetch_add(1);k<8;k=next.fetch_add(1))build(order[k]);
 };
 array<future<void>,2> tasks;
 unsigned cores=thread::hardware_concurrency();
 int helpers=n>=24000&&enabled>=2&&cores>=4?(cores>=6&&enabled>=3?2:1):0;
 for(int k=0;k<helpers;k++){
  try{tasks[k]=async(launch::async,work);}catch(const system_error&){break;}
 }
 work();
 for(auto& task:tasks)if(task.valid())task.get();
 double mass=v[MASS]*.01;
 double amount=clamp(v[WEIGHT]*.02,0.,1.5);
 fillMaterial(body,1.30*amount,v[PASSAT]*.01);
 fillMaterial(out[2],1.10*amount,v[PASSAT]*.01);
 fillMaterial(out[1],.85*amount,clamp((v[PASSAT]+v[at(6,POS)]-50+v[IMPACTSHIFT])*.01,0.,.99));
 int firstHit=n;
 for(int j=4;j<8;j++)if(audible(v,j)){
  int pos=clamp(center+int(n*(v[at(j,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1);
  auto&x=*lane[j];
  if(peakOf(x)>1.e-6)firstHit=min(firstHit,pos);
  double force=clamp(v[FORCE]*.02,0.,1.6);
  if(j!=4&&(!v[WHOLEHIT]||sources[j]==sources[1]))contactBody(x,j,pos,(sources[j]==sources[1]?1.:.52)*force*(j==5?.54:j==6?1.31:1.54));
  for(int i=0;i<n;i++){
   double t=abs(i-pos)/48000.;
   double accent=j==4?.93:j==6?.52:j==7?.89:.16;
   scale(x[i],1.+force*accent*exp(-t/(j==4?.006:j==7?.17:.045)));
  }
 }
 if(audible(v,6)){
  int hit=clamp(center+int(n*(v[at(6,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1);
  for(int j:{4,5,7})if(audible(v,j)&&!v[at(j,LOCK)])alignPolarity(out[1],*lane[j],hit);
 }
 // Integrate the radial velocity on both sides of the pass. Keep the
 // attack anchored to its authored time, including individual offsets.
 Voice motion;motion.v=v;motion.fastPass=true;motion.quickCurve=flight.curve;
 if(v[LINKDIST])motion.v[CLOSEST]=clamp(v[CLOSEST]*v[SPEEDP]*.01,.2,12.);
 // Air leads the object, texture trails slightly, wake travels wider.
 // Warp time monotonically with fixed endpoints on the authored path.
 double offsets[]={-.026,0.,.017,.062},radii[]={.79,1.,1.18,1.56};
 double passTime=v[PASSAT]*.01;
 auto linkedMotion=[&](int j){return j<4&&(matchedMask&(1u<<j))&&!v[at(j,LOCK)];};
 auto trajectory=[&](int j,double t){
  if(linkedMotion(j))return motion.motion(t);
  if(!v[at(j,LOCK)]&&j!=1&&j<4){
   double span=t<passTime?passTime:1-passTime;
   double u=(t-passTime)/span;
   t+=span*v[ASYMMETRY]*.01*u*(1.-abs(u));
  }
  if(j>=4||j==1||v[at(j,LOCK)])return motion.motion(t);
  double delay=clamp(offsets[j]*48000./n,-.09,.09);
  double u=t-4.*delay*t*(1.-t);
  double bend=j==0?.34:j==2?-.14:-.38;
  bend*=4.*passTime*(1.-passTime);
  return motion.motion(sat(u+4.*bend*u*(1.-u)*(u-passTime)));
 };
 auto nearFor=[&](int j){return motion.v[CLOSEST]*(j<4&&!linkedMotion(j)&&!v[at(j,LOCK)]?radii[j]:1.);};
 auto distanceFor=[&](int j,Point q){
  double r=nearFor(j);
  return sqrt(r*r+v[RANGE]*v[RANGE]*(q.x*q.x+q.y*q.y));
 };
 vector<double> rates(n,1.);
 for(int j=0;j<8;j++)if(j!=1&&audible(v,j)&&(j<4||!v[DIRECTBUS])){
  if(v[DOP]==0)continue;
  double last=distanceFor(j,trajectory(j,0));
  for(int i=1;i<n;i++){
   double d=distanceFor(j,trajectory(j,double(i)/n));
   rates[i]=motion.rateAt((d-last)*48000.);last=d;
  }
  auto&track=*lane[j];Sample clip;clip.hz=48000;clip.v.resize(n);clip.side.resize(n);
  for(int i=0;i<n;i++){
   clip.v[i]=float(.5*(track[i].l+track[i].r));
   clip.side[i]=float(.5*(track[i].r-track[i].l));
  }
  int anchor=j<4?center:clamp(center+int(n*(v[at(j,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1);
  for(int direction:{-1,1}){
   double pos=anchor;
   for(int i=anchor+direction;i>=0&&i<n;i+=direction){
    double rate=rates[max(i,i-direction)];
    pos+=rate*direction;
    if(abs(pos-i)<1.e-6)continue;
    double side=0,mid=sampleAt(clip,pos,rate,0,n,&side);
    double edge=sat(min(i,n-1-i)/96.);
    track[i]={(mid-side)*edge,(mid+side)*edge};
   }
  }
 }
 double weight=sat(amount),force=sat(v[FORCE]*.02);
 // Sustain only the recorded low mids. Leave the first contact untouched.
 for(int j:{5,6})if(audible(v,j)&&force>0){
  auto& x=*lane[j];
  int hit=clamp(center+int(n*(v[at(j,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1);
  auto band=bandBase(x,j==5?240.:820.),sub=bandBase(band,j==5?52.:135.);
  for(int i=hit;i<n;i++){
   double t=(i-hit)/48000.;
   double g=force*(j==5?.74:.66)*sat((t-.025)/.039)*exp(-pow((t-.094)/.089,2))*sat((n-1-i)/192.);
   x[i].l+=g*(band[i].l-sub[i].l);
   x[i].r+=g*(band[i].r-sub[i].r);
  }
 }
 if(audible(v,6)&&!v[at(6,LOCK)]){
  int hit=clamp(center+int(n*(v[at(6,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1);
  shapeContact(*lane[6],hit,force,sources[6]==sources[1],lane,v);
 }
 double width=v[CENTERED]?0.:sat(v[PAN]*.01)*(v[REV]?-1.:1.);
 for(int j:{5,6})if(audible(v,j)&&!v[at(j,LOCK)]){
  int hit=clamp(center+int(n*(v[at(j,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1);
  impactModes(*lane[j],hit,j,mass,force);
 }
 if(audible(v,3))releaseField(*lane[3],center,width,.24*weight);
 if(audible(v,7))releaseField(*lane[7],clamp(center+int(n*(v[at(7,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1),width,.23*force);
 // Stagger automatic contact layers only when a leading edge is present.
 // Keep authored offsets, locks and isolated auditions intact.
 bool event=(matchedMask&0xf0u)&&!v[SOLO]&&audible(v,4)&&peakOf(*lane[4])>1.e-6;
 if(event){
  for(int j:{5,6,7}){
   if(!audible(v,j)||!(matchedMask&(1u<<j))||v[at(j,LOCK)]||v[at(j,POS)]!=v[at(4,POS)])continue;
   auto& x=*lane[j];
   int origin=clamp(center+int(n*(v[at(j,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1);
   int shift=min((n-1-origin)/4,int(48.*force*(j==6?3.3:j==5?9.+6.*mass+4.*sustain:22.+9.*mass+10.*sustain)));
   if(shift<=0)continue;
   for(int i=n-1;i>=shift;--i){x[i]=x[i-shift];scale(x[i],sat((n-1-i)/128.));}
   fill_n(x.begin(),shift,Frame{});
   if(j==5&&audible(v,6)){
    auto ref=bandBase(*lane[6],175.),lo=bandBase(x,175.);
    alignPolarity(ref,lo,origin+shift+384);
    double dot=0;
    for(int i=origin;i<min(n,origin+3600);i++)dot+=lo[i].l*x[i].l+lo[i].r*x[i].r;
    if(dot<0)for(auto&f:x)scale(f,-1.);
   }
  }
 }
 double peak=0,env=0,release=exp(-1./(48*max(1.,v[RECOVER])));
 vector<double> key(n);
 for(int j=4;j<8;j++)if(audible(v,j)){
  for(int i=0;i<n;i++){
   auto&f=(*lane[j])[i];
   double t=(i-clamp(center+int(n*(v[at(j,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1))/48000.;
   double hit=j==4?1.68*exp(-abs(t)/.013):
              j==5?1.04*exp(-abs(t-.022)/.074):
              j==6?.83*exp(-abs(t-.009)/.022)+.14*exp(-abs(t-.065)/.061)+.22*sat((t-.065)/.075):
                   1.06*sat((t-.014)/.045);
   if(j==5&&!v[at(j,LOCK)]&&sources[j]==sources[1])
    hit+=.72*sat((t-.028)/.034)*exp(-pow((t-.105)/.084,2));
   double direct=exp(-pow((t-.009)/.016,2));
   double lift=(j==4?.18:j==6?.145:j==5?.085:0.)*force*direct;
   double depth=mass-.45;
   double pressure=sat((t-.009)/.021)*exp(-max(0.,t-.078)/(.046+.161*mass));
   double shape=j==5?1.68*depth+.26*pressure:j==4?-1.06*depth:
                j==6?.18*pressure+depth*(.13+.57*pressure):depth*.68;
   double inertia=clamp((mass-.55)*2.,-1.,1.);
   double decay=exp(-max(0.,t-.038)*max(0.,-inertia)*6.);
   double gain=v[at(j,LOCK)]?1.:exp2(shape*force)*decay*(1.+.16*direct*force);
   scale(f,gain*min(1.,v[BALANCE]*.02)*(1.+force*hit)*(1.+lift));
   if(event&&(matchedMask&(1u<<j))&&!v[at(j,LOCK)]){
    double attack=j==4?.46*exp(-pow((t-.002)/.005,2)):
                  j==6?.33*exp(-pow((t-.011)/.011,2)):
                  j==5?.19*exp(-pow((t-.039)/.027,2)):0.;
    scale(f,(1.+force*attack)*exp2(sustain*(j==5?.55:j==4?-.38:j==7?.63:0.)*sat((t+.003)/.018)));
   }
   key[i]=max(key[i],max(abs(f.l),abs(f.r)));peak=max(peak,key[i]);
  }
 }
 // Use the measured leading edge instead of opening a gap at the
 // nominal marker. Leave isolated, locked and hand-built passes alone.
 bool couple=event&&force>0&&v[ADAPT]&&firstHit<n&&peak>1.e-8&&!v[at(4,LOCK)]&&(matchedMask&16u);
 int strike=firstHit;
 if(couple){
  int lo=max(0,firstHit-1200),hi=min(n,firstHit+1200);
  double high=0.;
  for(int i=lo;i<hi;i++)high=max(high,key[i]);
  if(high<1.e-7||firstHit!=clamp(center+int(n*(v[at(4,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1))couple=false;
  else for(int i=lo;i<hi;i++)if(key[i]>=high*.19){strike=i;break;}
 }
 // Reuse the manual mixer curves and the same path as the moving Body.
 Voice mixer;mixer.v=v;mixer.fastPass=true;mixer.sr=48000;mixer.quickCurve=flight.curve;
 if(v[LINKDIST])mixer.v[CLOSEST]=clamp(v[CLOSEST]*v[SPEEDP]*.01,.2,12.);
 for(int k=0;k<4;k++){int j=(int(v[FIRST])-1+k)%4;if(audible(v,j))mixer.order[j]=mixer.active++;}
 double nearM=mixer.v[CLOSEST];Point prev=mixer.motion(0);
 PassField fields[4];
 Frame low[4]{},toneState[4]{};U seed=U(v[SEED])*97+171;
 double eddy=0,drive=0;
 for(int i=0;i<n;i++){
  double t=double(i)/n;mixer.n=i;mixer.updateMix(t);
  Point p=mixer.motion(t);double dist=mixer.distance(p);
  double speed=hypot(p.x-prev.x,p.y-prev.y)*v[RANGE]*48000.;prev=p;
  double close=nearM/dist;
  drive+=.008*(tanh(speed/55.)*close-drive);
  eddy+=(.002+.009*drive)*(noise(seed)-eddy);
  env=max(env*release,key[i]/max(peak,1.e-9));
  double pre=firstHit<n?exp(-pow((i-firstHit)/(i<firstHit?690.:420.),2)):0.;
  if(couple){double d=i-strike;pre+=force*(exp(-pow(d/(d<0?265.:420.),2))-pre);}
  double duck=pow(10.,-v[DUCK]*max(1.12*pre,sat(env*2.2))/20.)*min(1.,2-v[BALANCE]*.02);
  // Timbre handoff: texture -> body -> air -> wake. Normalize the
  // active channels only, preserving level with a sparse source pool.
  auto motionGain=[&](int j){
   double base=v[BLEND]&&mixer.active>1?mixer.mixGain[j]:1.;
   if(impulse<0||mixer.active<=1)return base;
   constexpr double turn[]={-.035,-.122,-.245,.125};
   constexpr double span[]={.108,.209,.162,.196};
   double dt=double(i-center)/n;
   return (.48+.52*base)*(.36+.91*exp(-.5*pow((dt-turn[j])/span[j],2)));
  };
  double blendSum=0;
  for(int j=0;j<4;j++)if(audible(v,j)){
   double w=motionGain(j);
   blendSum+=w*w;
  }
  double norm=v[NORMALMIX]&&blendSum>1e-9?sqrt(mixer.active/blendSum):1.;
  for(int j=0;j<4;j++)if(audible(v,j)){
   auto&f=(*lane[j])[i];
   double w=motionGain(j);
   if(j!=1){
    Point q=trajectory(j,t);
    double radius=nearFor(j),range=distanceFor(j,q),proximityRatio=radius/range;
    double pan=v[CENTERED]?0.:clamp(q.x*v[RANGE]/range*v[PAN]*.009,-.94,.94);
    double fc=18000./(1.+.42*v[AIR]*.01*(range-radius));
    double g=1.-exp(-tau*fc/48000.);
    low[j].l+=g*(f.l-low[j].l);low[j].r+=g*(f.r-low[j].r);
    double proximity=.42+.58*sqrt(proximityRatio);
    if(j==0)proximity*=clamp(.80+drive*(.52+eddy*3.2),.55,1.65);
    if(j==3)proximity*=.34+.66*sat((i-center+384.)/2400.);
    f={low[j].l*sqrt(1-pan)*proximity,low[j].r*sqrt(1+pan)*proximity};
   }
   // Sweep a broad shelf with distance and direction, no resonant oscillator.
   double dt=(i-center)/48000.;
   if(!v[at(j,LOCK)]){
    Point q=trajectory(j,t);
    double nearRatio=nearFor(j)/distanceFor(j,q);
    double approach=-tanh(dt/.069);
    double travel=clamp(q.x*v[RANGE]/distanceFor(j,q),-1.,1.);
    double room=1.-.94*pre*sat(peak*25.);
    fields[j].process(f,j,i,n,nearRatio,approach,travel,room,v);
    double pivot=(j==0?3500.:j==3?970.:1650.)*(.58+.78*nearRatio+.22*approach);
    double a=1.-exp(-tau*pivot/48000.);
    double profile=v[DAMPSTYLE]==2?-.58*approach:v[DAMPSTYLE]==1?1.16*nearRatio*nearRatio-.47:.60*nearRatio+.29*approach-.27;
    double tilt=sat(v[AIR]*.016)*profile;
    auto& z=toneState[j];z.l+=a*(f.l-z.l);z.r+=a*(f.r-z.r);
    f.l+=tilt*(f.l-z.l);f.r+=tilt*(f.r-z.r);
   }
   double bright=v[at(j,LOCK)]?0.:modWave(v,j,i/48000.,false)*v[MODCOLOR]*.006;
   f.l+=bright*(f.l-toneState[j].l);f.r+=bright*(f.r-toneState[j].r);
   scale(f,1.+modWave(v,j,i/48000.,true)*v[MODGAIN]*.01);
   double support=1.+.42*(1.-exp(-dt*dt/.0007));
   double span=clamp(n*.0000046,.052,.18)*(.70+.64*mass);
   double rush=exp(-pow((dt+.56*span)/(.64*span),2));
   double wake=exp(-pow((dt-.12-.06*mass)/(.065+.095*mass),2));
   double shape=1.+weight*(j==3?2.55*wake:j==2?.32*rush:
                            (j==0?2.05:1.12)*rush+.51*wake);
   if(j==2)shape*=1.-.38*weight*sat((-dt-.054)/.057);
   if(firstHit<n&&peak>0)shape*=1.-(couple&&!v[at(j,LOCK)]?.12:.40)*force*exp(-pow((i-firstHit+400.)/535.,2));
   if(!v[at(j,LOCK)]){
    double spread=abs(dt)/(.081+.090*mass);
    shape*=exp(clamp((mass-.55)*spread,-1.7,.48));
   }
   if(!v[at(j,LOCK)])shape*=exp2((mass-.5)*(j==0?-.65:j==3?.92:.38));
   if(event&&firstHit<n&&!v[at(j,LOCK)]&&(j==1||linkedMotion(j))){
    double ms=(i-firstHit)/48.;
    if(couple){
     double dtMs=(i-strike)/48.;
     shape*=1.+force*(.30*exp(-pow((dtMs+15.)/18.,2))-.20*exp(-pow((dtMs-3.)/6.,2)));
    }else shape*=1.+force*(.15*exp(-pow((ms+36.)/17.,2))-.56*exp(-pow((ms+5.)/7.5,2)));
   }
   scale(f,shape*(1.-.09*pre*sat(peak*25.))*duck*w*norm*(j==1||j==2?support:j==3?1.7:1.24));
  }
 }
 // Distance-dependent early reflections. The direct path stays intact
 // in mono, with no feedback or crossfeed between source lanes.
 if(matchedMask&&!v[SOLO]&&n>0){
  for(int j:{0,1,2,3}){
   if(!audible(v,j)||v[at(j,LOCK)]||(j!=1&&!(matchedMask&(1u<<j))))continue;
   auto& x=*lane[j];
   auto low=bandBase(x,610.),sub=bandBase(low,108.);
   auto room=bandBase(x,2900.);
   Point last=trajectory(j,0.);
   double rush=0;
   for(int i=0;i<n;i++){
    Point q=trajectory(j,double(i)/n);
    double vel=hypot(q.x-last.x,q.y-last.y)*v[RANGE]*48000.;last=q;
    double nearGain=sat(nearFor(j)/max(.001,distanceFor(j,q)));
    rush+=.014*(tanh(vel/49.)-rush);
    double dt=(i-center)/48000.;
    double open=firstHit<n?1.-exp(-pow((i-firstHit)/755.,2)):1.;
    double pressure=rush*open*weight*(.52+.82*mass)*(.35+.65*sqrt(nearGain))
                   *exp(-pow((dt+.054)/.069,2));
    double farGain=(1.-nearGain)*sat(v[AIR]*.021);
    double width=v[CENTERED]?0.:sat(v[PAN]*.01);
    auto mid=[&](int k){return k<0?0.:(room[k].l+room[k].r-low[k].l-low[k].r)*.5;};
    double side=width*farGain*(.7+.3*rush)*(.34*mid(i-431)-.23*mid(i-709)+.16*mid(i-983))
               *sat((n-1-i)/768.)*(v[REV]?-1.:1.);
    double g=1.-farGain*.32*sat(abs(dt)/.16);
    auto shape=[&](double f,double m,double b){
     return f+sat(min(i,n-1-i)/128.)*(g*(f+.45*farGain*(m-f))+pressure*(1.25*(m-b)+.19*f)-f);
    };
    x[i]={shape(x[i].l,low[i].l,sub[i].l)+side,shape(x[i].r,low[i].r,sub[i].r)-side};
   }
  }
  // Offset the increase in pass energy with a short contact accent.
  for(int j:{4,6})if(audible(v,j)&&!v[at(j,LOCK)]&&(matchedMask&(1u<<j))){
   int hit=clamp(center+int(n*(v[at(j,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1);
   for(int i=max(0,hit-1200);i<min(n,hit+1920);i++)
    scale((*lane[j])[i],1.+.15*force*weight*exp(-pow((i-hit-192.)/535.,2)));
  }
  // Preserve the shape of the initial transient. Add short, source-derived chest resonance
  // after contact without sustaining the sub-bass or the metal ring.
  for(int j:{5,6})if(audible(v,j)&&!v[at(j,LOCK)]&&(matchedMask&(1u<<j))){
   auto& x=*lane[j];
   auto chest=bandBase(x,j==5?390.:680.),bass=bandBase(chest,j==5?96.:152.);
   int hit=clamp(center+int(n*(v[at(j,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1);
   for(int i=hit;i<n;i++){
    double dt=(i-hit)/48000.;
    double add=force*weight*(.52+.76*mass)*sat((dt-.010)/.015)
               *exp(-pow((dt-.057)/.062,2))*sat((n-1-i)/192.);
    x[i].l+=add*(chest[i].l-bass[i].l);
    x[i].r+=add*(chest[i].r-bass[i].r);
   }
  }
 }
 blendMatched(lane,v,matchedMask,center,sources[1].get());
 if(matchedMask&&!v[SOLO]&&n>0&&v[ADAPT]){
  for(int j:{0,2,3,4,5,6,7}){
   if(!(matchedMask&(1u<<j))||!audible(v,j)||v[at(j,LOCK)])continue;
   auto&x=*lane[j];
   int hit=clamp(center+int(n*(v[at(j,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1);
   if(j>=4){
    auto low=bandBase(x,165.),presence=bandBase(x,2450.);
    for(int i=0;i<n;i++){
     double ms=(i-hit)/48.;
     double front=exp(-pow((ms-6.)/8.,2));
     double g=j==4?1.52+.57*front:j==5?.83+.22*sat((ms-49.)/65.):
              j==6?.78+.28*front:1.44;
     double lift=v[WHOLEHIT]?0.:j==4?.53*front:j==6?.42*front:0.;
     auto shape=[&](double a,double b,double c){return a*(1.+force*(g-1.))+force*lift*(c-b);};
     x[i]={shape(x[i].l,low[i].l,presence[i].l),shape(x[i].r,low[i].r,presence[i].r)};
    }
    double decay=1.+1.18*colour.metal+1.48*colour.shimmer-.42*colour.wood-.23*colour.stone;
    double modal=event?1.+(j==7?1.75:.42)*(colour.metal+colour.shimmer):1.;
    modes.excite(x,hit,sustain,modal*force*(j==4?.37:j==5?.28:j==6?.35:.38),event?decay:1.);
   }else if(j<4){
    double g=j==0?1.55:j==2?2.12:1.72;
    for(auto&f:x)scale(f,g);
   }
  }
 }
 // Restore contact decay only on automatic impact stems. Estimate
 // decay from their actual energy so a long recorded hit stays intact.
 if(event&&v[ADAPT]&&force>0){
  for(int j:{5,6,7}){
   if(!audible(v,j)||v[at(j,LOCK)]||!(matchedMask&(1u<<j)))continue;
   auto&x=*lane[j];
   int hit=clamp(center+int(n*(v[at(j,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1);
   int len=n-hit;
   if(len<3840)continue;
   vector<double> power(len);
   double ref=0.;
   for(int i=0;i<len;i++){
    auto f=x[hit+i];power[i]=f.l*f.l+f.r*f.r;
    if(i<2880)ref+=power[i]/2880.;
   }
   if(ref<1.e-12)continue;
   double z=power.front();
   for(auto&e:power){z+=(e-z)*.00135;e=z;}
   for(auto it=power.rbegin();it!=power.rend();++it){z+=(*it-z)*.00135;*it=z;}
   double tauSec=(j==5?.213:j==6?.129:.19)*clamp(1.+.48*sustain+.38*(mass-.5),.55,1.55);
   for(int i=0;i<len;i++){
    double t=i/48000.;
    double ramp=sat((t-.008)/.040);
    double target=ref*exp(-max(0.,t-.088)*2./tauSec);
    double gain=clamp(sqrt((j==5?1.38:1.)*target/(power[i]+ref*.001)),1.,j==5?6.2:3.6);
    double fade=sat((len-1-i)/2200.)*sat((.49-t)/.18);
    scale(x[hit+i],1.+force*fade*ramp*ramp*(3.-2.*ramp)*(gain-1.));
   }
  }
 }
 // Late field driven by the selected impact, independently per stem.
 // A separate mid return survives fold-down. Keep subs out of the sides.
 if(event&&v[ADAPT]&&force>0){
  for(int j:{5,6,7}){
   if(!audible(v,j)||v[at(j,LOCK)]||!(matchedMask&(1u<<j)))continue;
   auto& x=*lane[j];
   int hit=clamp(center+int(n*(v[at(j,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1);
   int len=min(n-hit,36000);
   if(len<7200)continue;
   Track src(x.begin()+hit,x.begin()+hit+len);
   auto top=bandBase(src,j==5?880.:3080.),low=bandBase(top,82.),bass=bandBase(top,195.);
   double direct=0,late=0;
   for(int i=0;i<len;i++){
    double e=src[i].l*src[i].l+src[i].r*src[i].r;
    if(i<4800)direct+=e;
    if(i>=9600&&i<16800)late+=e;
   }
   if(direct<1e-9)continue;
   double room=force*clamp(1.-.65*late/direct,.12,1.);
   for(int side=0;side<2;side++){
    if(side&&width==0.)continue;
    vector<double> y(len);
    auto& floorBand=side?bass:low;
    for(int i=0;i<len;i++){
     double m=.5*(top[i].l+top[i].r-floorBand[i].l-floorBand[i].r);
     y[i]=m*sat((.213-i/48000.)/.092);
    }
    // Cascaded allpasses scatter the original colour without copying
    // the attack at a single audible delay.
    for(int delay:{157,263,439,701,1013,1429,1999,2503,3119}){
     int d=delay+side*38+(j-5)*12;
     double g=(delay%4==1?.64:-.64);
     vector<double> line(d);
     for(int i=0;i<len;i++){
      double& z=line[i%d];
      double out=z-g*y[i];z=y[i]+g*out;y[i]=out;
     }
    }
    double energy=0;
    for(int i=0;i<len;i++){
     double t=i/48000.;
     double rise=sat((t-.052)/.156),fade=sat((len-1-i)/2880.);
     y[i]*=rise*rise*(3.-2.*rise)*fade*fade*(3.-2.*fade)*exp(-max(0.,t-.35)/.185);
     energy+=y[i]*y[i];
    }
    double g=room*min(side?3.2:1.8,sqrt(.5*direct/(energy+1.e-14))*(side?.61:.50));
    // Leave more centre energy when a short render truncates the decay.
    if(side)g*=width*(.69+.31*sat((len-16800.)/9000.));
    for(int i=0;i<len;i++){
     x[hit+i].l+=g*y[i];x[hit+i].r+=(side?-g:g)*y[i];
    }
   }
  }
 }
 // A short band-limited contact from the actual crack and punch.
 // Ease the thump in behind it so the two arrivals remain distinct.
 if(couple&&force>0){
  for(int j:{4,6}){
   if(!audible(v,j)||v[at(j,LOCK)]||!(matchedMask&(1u<<j)))continue;
   if(j!=4&&v[at(j,POS)]!=v[at(4,POS)])continue;
   auto&x=*lane[j];
   int a=max(0,strike-1440),b=min(n,strike+3840);
   Track part(x.begin()+a,x.begin()+b);
   auto top=bandBase(part,j==4?6250.:3650.),low=bandBase(part,j==4?1050.:560.);
   for(int i=a;i<b;i++){
    double ms=(i-strike)/48.;
    double edge=sat(min(i-a,b-1-i)/240.);
    double snap=force*edge*(j==4?1.35:.90)*exp(-pow((ms-(j==4?4.:14.))/(j==4?9.:16.),2));
    double trim=force*edge*(j==4?.54:.22)*exp(-pow((ms-3.)/11.,2));
    auto&f=x[i];auto h=top[i-a],l=low[i-a];
    f.l+=snap*(h.l-l.l)-trim*l.l;
    f.r+=snap*(h.r-l.r)-trim*l.r;
   }
  }
 }
 // Apply once after the energy-compensated field, so normalization
 // cannot undo the source-dependent relative balance of the stems.
 if(event&&v[ADAPT]&&force>0){
  for(int j=4;j<8;j++){
   if(!audible(v,j)||v[at(j,LOCK)]||!(matchedMask&(1u<<j)))continue;
   auto& x=*lane[j];
   int hit=clamp(center+int(n*(v[at(j,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1);
   int a=max(0,hit-2400),b=min(n,hit+31200);
   Track region(x.begin()+a,x.begin()+b);
   auto dark=bandBase(region,780.),core=bandBase(region,190.),edge=bandBase(region,2650.);
   for(int i=a;i<b;i++){
    double t=(i-hit)/48000.;
    double strength=force*sat((i-a)/960.)*sat((b-i-1)/4800.);
    double gain=exp(.11512925*strength*colour.gain(j,t));
    double hard=strength*(.52*colour.metal+.28*colour.stone)*exp(-pow((t-.009)/.033,2));
    double soft=strength*(.90*colour.cloth+.79*colour.wind);
    // Let diffuse material bend into contact rather than click.
    double flex=colour.cloth*strength;
    gain*=exp(-flex*(1.02+1.24*exp(-pow((t-.006)/.031,2))));
    double mid=strength*(.58*colour.wood+.43*colour.shimmer);
    double ring=strength*(colour.metal+.8*colour.shimmer)*sat((t-.012)/.036);
    double dry=strength*(colour.cloth*.64+colour.wood*.36)*sat((t-.055)/.1);
    if(j==5||j==6)gain*=1.-dry;
    auto shape=[&](double v,double l,double c,double h){
     return gain*(v+hard*(v-h)+soft*(l-v)+mid*(l-c)+ring*(.64*(h-l)-.42*c));
    };
    int k=i-a;
    x[i]={shape(x[i].l,dark[k].l,core[k].l,edge[k].l),
          shape(x[i].r,dark[k].r,core[k].r,edge[k].r)};
   }
  }
 }
 maskBands(lane,v,n);
 // Strengthen the moving pressure wave before limiting. Derive it only
 // from audible auto layers; muted Body must never leak into the mix.
 if(v[ADAPT]&&!v[SOLO]&&force>0&&n>=4096&&firstHit<n){
  for(int j=0;j<8;j++){
   if(!audible(v,j)||v[at(j,LOCK)]||!sources[j]||
      (sources[j]!=sources[1]&&!(matchedMask&(1u<<j))))continue;
   auto& x=*lane[j];if(int(x.size())!=n)continue;
   int hit=j<4?center:clamp(center+int(n*(v[at(j,POS)]-50+v[IMPACTSHIFT])*.01),0,n-1);
   int a=max(0,hit-12480),b=min(n,hit+17280);
   Track part(x.begin()+a,x.begin()+b);
   auto bass=bandBase(part,165.),sub=bandBase(part,32.),edge=bandBase(part,3200.);
   for(int i=a;i<b;i++){
    int k=i-a;double t=(i-hit)/48.;
    double amt=force*sat(min(k,b-i-1)/720.);
    double swell=j<4?1.55*exp(-pow((t+74.)/87.,2))+.45*exp(-pow((t-119.)/74.,2)):0.;
    double thump=(j==5?2.0:j==6?1.4:j<4?1.4:.35)*(.7+.6*mass)*exp(-pow((t-12.)/148.,2));
    double air=(j==4?.66:j==5?0.:.45)*exp(-pow(t/118.,2));
    auto shape=[&](double y,double l,double z,double e){
     return y*(1.+amt*swell)+amt*air*(y-e)+amt*thump*(l-z)*(1.+swell*.7);
    };
    x[i]={shape(x[i].l,bass[k].l,sub[k].l,edge[k].l),shape(x[i].r,bass[k].r,sub[k].r,edge[k].r)};
   }
   // Let the recording bloom briefly, then release its direct sound into
   // the moving wake. Do not truncate manually authored full hits.
   if((j==6||j==7)&&(!v[WHOLEHIT]||(matchedMask&(1u<<j)))){
    // Full-band automatic hits retain the complete recording but diffuse
    // the tail through the same release. Explicit files bypass this block.
    double depth=v[WHOLEHIT]?.82:1.;
    for(int i=hit;i<n;i++){
     double ms=(i-hit)/48.;
     double release=sat((ms-(j==7?28.:16.))/((j==7?134.:94.)*signature.duration));
     release=release*release*(3.-2.*release);
     scale(x[i],1.-depth*force*release*(j==7?.84:.66));
    }
   }
   if((j==6||j==7)&&(!v[WHOLEHIT]||(matchedMask&(1u<<j))))
    dampContact(x,hit,j,force*sat(.34+1.22*colour.metal+.56*colour.shimmer));
   if(j==0||j==5||j==7)passField(x,hit,j,force,mass,width,sat(v[DOP]*.01),v[SPEEDP]*.01,nearM,signature);
   // Make space on the approach. Synchronize with the earliest active
   // contact without advancing either of the authored attack tracks.
   if(j<4 && ((audible(v,4)&&peakOf(*lane[4])>1.e-6)||(audible(v,6)&&peakOf(*lane[6])>1.e-6))){
    for(int i=max(0,firstHit-3504);i<min(n,firstHit+2544);++i){
     double ms=(i-firstHit)/48.;
     scale(x[i],1.-force*(.49*exp(-pow((ms+19.)/20.,2))+.21*exp(-pow((ms-4.)/14.,2))));
    }
   }
   if((j==4||j==7)&&(!v[WHOLEHIT]||(matchedMask&(1u<<j)))){
    double metal=sat(colour.metal);
    tameRinging(x,hit,sat(force*metal));
    if(j==4)contactScatter(x,hit,force*(.78-.49*metal),metal);
   }
   if(j==4||j==6){
    // Detect the recorded edge and add a parallel, rounded mid-band attack.
    int lo=max(a,hit-480),hi=min(b,hit+1680);
    double top=0;
    for(int i=lo;i<hi;i++)top=max({top,abs(x[i].l),abs(x[i].r)});
    if(top<1.e-7)continue;
    int onset=lo;
    while(onset<hi&&max(abs(x[onset].l),abs(x[onset].r))<.18*top)++onset;
    auto mid=bandBase(part,j==4?6100.:2900.);
    for(int i=max(a,onset-384);i<min(b,onset+3600);i++){
     double t=(i-onset)/48.;
     double punch=force*sat(min(i-a,b-i-1)/192.)*sat((t+8.)/8.)*
      exp(-pow((t-4.)/(j==4?10.:23.),2));
     // Follow the detected onset on each lane. Let the midrange of
     // Punch crest after Crack without moving the underlying recording.
     double accent=force*sat((t+6.)/6.)*sat((75.-t)/15.)*
       exp(-pow((t-(j==4?3.:15.))/(j==4?7.:21.),2));
     int k=i-a;
     auto add=[&](double y,double m,double l){
      return y+accent*(j==4?.16*(y-l):(.32+.32*colour.metal)*(m-l)+.13*l)+punch*(.11*y+(j==4?.29:.48)*top*tanh(3.6*(m-l)/top));
     };
     x[i]={add(x[i].l,mid[k].l,bass[k].l),add(x[i].r,mid[k].r,bass[k].r)};
    }
   }
  }
 }

 if(firstHit<n)sharedContact(lane,v,sources,matchedMask,center,width,force,modes);
 // Shape the settled part of each automated contact after the handoff.
 // Broad zero-phase differences preserve the stereo onset and leave
 // the ringing suppression and airborne layers independent.
 if(firstHit<n&&v[ADAPT]&&!v[SOLO]&&force>0&&n>=4096){
  for(int j:{5,6,7}){
   bool matched=(matchedMask&(1u<<j))!=0;
   if(!audible(v,j)||v[at(j,LOCK)]||!sources[j]||
      (!matched&&(sources[j]!=sources[1]||v[WHOLEHIT])))continue;
   auto& x=*lane[j];if(int(x.size())!=n)continue;
   int hit=center+int(n*(v[at(j,POS)]-50+v[IMPACTSHIFT])*.01);
   if(hit<0||hit>=n)continue;
   int start=max(0,hit-2880),end=min(n,hit+12960);
   Track part(x.begin()+start,x.begin()+end);
   auto sub=bandBase(part,34.),low=bandBase(part,95.);
   auto core=bandBase(part,205.),warm=bandBase(part,650.);
   for(int i=start;i<end;i++){
    int k=i-start;
    double t=(i-hit)/48.;
    double wet=force*sat(min(k,end-i-1)/1200.)*sat((t+12.)/26.);
    double weight=.21*exp(-pow((t-73.)/84.,2));
    double punch=.32*exp(-pow((t-48.)/64.,2));
    double body=(.29+.39*colour.metal)*exp(-pow((t-76.)/70.,2));
    auto fill=[&](double a,double b,double c,double d){
     return wet*(weight*(b-a)+punch*(c-b)+body*(d-c));
    };
    x[i].l+=fill(sub[k].l,low[k].l,core[k].l,warm[k].l);
    x[i].r+=fill(sub[k].r,low[k].r,core[k].r,warm[k].r);
   }
  }
 }
 if(firstHit<n&&v[ADAPT]&&!v[SOLO]&&force>0){
  for(int j:{0,2,3,4,5,6,7}){
   if(!audible(v,j)||v[at(j,LOCK)]||!sources[j]||int(lane[j]->size())!=n)continue;
   if(!(matchedMask&(1u<<j))&&(sources[j]!=sources[1]||(j>=4&&v[WHOLEHIT])))continue;
   int hit=j<4?firstHit:center+int(n*(v[at(j,POS)]-50+v[IMPACTSHIFT])*.01);
   passSpace(*lane[j],hit,width,force*(j==5?.46:1.),signature);
  }
 }
 if(impulse>=0&&firstHit<n){
  // Expand only the late impact sides. Keep the dry centre and sub onset.
  for(int j=4;j<8;j++)if(audible(v,j)){
   int hit=center+int(n*(v[at(j,POS)]-50+v[IMPACTSHIFT])*.01);
   double decay=115.+210.*impulse+65.*mass;
   auto& x=*lane[j];
   for(int i=max(0,hit-480);i<n;i++){
    double ms=(i-hit)/48.;
    double attack=exp(-pow((ms-(j==6?10.:4.))/(j==4?9.:25.),2));
    double release=sat(ms/87.)*exp(-max(0.,ms-118.)/decay);
    double gain=1.+(impulse-.5)*((j==6?1.16:.52)*attack+(j==5?.98:.63)*release);
    auto& f=x[i];scale(f,gain);
    double side=(f.l-f.r)*.5*abs(width)*release*(j==5?.06:.35);
    f.l+=side;f.r-=side;
   }
  }
 }
 if(v[ADAPT]&&!v[SOLO]&&!audible(v,4)&&!audible(v,5)&&!audible(v,6)&&!audible(v,7))
  broadPass(lane,v,center);
 // An independently chosen Punch uses this layered path. For a head-on
 // arrival let the wind settle at contact. Departure does the converse.
 // Only touch the four flight lanes, regardless of the selected hit bus.
 if(flight.axial()){
  double width=flight.width(v);
  for(int i=0;i<n;i++){
   double t=flight.travel((i-center)/48000.,width).position;
   double excess=max(0.,(flight.direction==2?t:-t)/(.4*width));
   double gain=exp(-.5*excess*excess)*sat(min(i,n-1-i)/min(720.,.04*n));
   for(int j=0;j<4;j++)scale((*lane[j])[i],gain);
  }
 }
}
// Quick mode: a dedicated Punch carries its own transient and sustain.
// Read once at constant pitch. Never gate the passing air with this layer.
Track naturalPunch(const Sample&w,const Params&v,int n){
 int count=int(w.v.size());
 if(count<16||w.hz<1||n<64)return {};
 auto c=probeContact(w,0,count,false,6);
 if(c.score<0)return {};
 int hit=clamp(int(n*(v[PASSAT]+v[IMPACTSHIFT]+v[at(6,POS)]-50.)*.01),0,n-1);
 double rate=w.hz/48000.*exp2(v[at(6,KEY)]/12.);
 Track x(n);
 for(int i=max(0,hit-4320);i<n;i++){
  double pos=c.onset+(i-hit)*rate;
  if(pos<0)continue;
  if(pos>=count)break;
  double side=0,mid=sampleAt(w,pos,rate,0,count,&side);
  double fade=sat((i-hit+4320)/1440.)*sat((count-pos)/(rate*240.));
  x[i]={(mid-side)*fade,(mid+side)*fade};
 }
 if(peakOf(x)<1.e-7)return {};
 auto top=bandBase(x,4000.),low=bandBase(x,300.);
 for(int i=0;i<n;i++){
  x[i].l+=.12*(top[i].l-low[i].l);
  x[i].r+=.12*(top[i].r-low[i].r);
 }
 return x;
}
// Rebuild a smooth fly-by from a ringing decay. Measure the stereo energy
// on both sides of contact without introducing delayed copies of the source.
void flightContour(Track& x,int center,double width,const QuickFlight& flight){
 // Preserve the recorded waveform. The midrange carries the full pass,
 // while the source's upper detail is exposed only near closest approach.
 auto bass=bandBase(x,96.),body=bandBase(x,1150.);
 for(size_t i=0;i<x.size();i++){
  x[i].l-=body[i].l;x[i].r-=body[i].r;
  body[i].l-=bass[i].l;body[i].r-=bass[i].r;
 }
 // Reject leakage from the sub-bass resonance in the motion band.
 auto residual=bandBase(body,115.);
 for(size_t i=0;i<body.size();i++){
  body[i].l-=residual[i].l;body[i].r-=residual[i].r;
 }
 auto contour=[&](Track& band,double target,double spread){
  int n=int(band.size());
  vector<double> power(n);
  for(int i=0;i<n;i++)power[i]=band[i].l*band[i].l+band[i].r*band[i].r;
  auto level=smooth(power,1440);
  double floorPower=*max_element(level.begin(),level.end())*.001;
  for(int i=0;i<n;i++){
   double t=flight.envelopeTime(flight.travel((i-center)/48000.,width).position);
   double u=t/(width*spread*(t<0?.89:1.06));
   double gain=exp(-.5*u*u)*sat(min(i,n-1-i)/960.);
   double rms=sqrt(max(0.,level[i])+floorPower+1.e-16);
   scale(band[i],gain*min(18.,target/rms));
  }
 };
 contour(bass,.036,.69);
 contour(body,.175,1.);
 contour(x,.058,.37);
 for(size_t i=0;i<x.size();i++){
  x[i].l+=body[i].l+bass[i].l;x[i].r+=body[i].r+bass[i].r;
 }
}
// One straight-line pass. Solve listener time = emission time + excess
// propagation delay. The derivative is the resampling ratio at the ear.
struct PassPoint { double time,rate,pan,proximity; };
PassPoint passPoint(double t,double nearTime,double beta){
 double y=t+beta*nearTime;
 double a=1.-beta*beta;
 double emitted=(y-beta*sqrt(y*y+a*nearTime*nearTime))/a;
 double range=sqrt(nearTime*nearTime+emitted*emitted);
 double radial=emitted/range;
 return {emitted,1./(1.+beta*radial),radial,nearTime/range};
}
// Apply the propagation delay only. With Doppler at zero, moving the
// spatial envelope must not varispeed the recording or distort its pitch.
PassPoint readFlight(double t,QuickFlight::Travel path,const QuickFlight& flight,
                     bool ring,double width,double turn,double bend,double nearTime,double beta){
 double z=path.position;
 PassPoint p;
 if(flight.axial()){
  // Approach comes to rest at the listener. Departure accelerates away.
  double sign=flight.direction==2?1.:-1.;
  double amount=.5*(ring?beta:bend);
  p={z+amount*(sign*z-turn*log(cosh(z/turn))),1.+amount*(sign-tanh(z/turn)),0.,1.};
 }else if(ring)p=passPoint(z,nearTime,beta);
 else p={z-bend*turn*log(cosh(z/turn)),1.-bend*tanh(z/turn),.72*tanh(2.*z/width),1.};
 if(flight.curve){
  p.time=t+(p.time-z);
  p.rate=1.+(p.rate-1.)*path.speed;
 }
 return p;
}
// Extract recorded stereo detail before panning. A channel level imbalance
// is not ambience: subtract the part of Side explained by Mid in each band.
// Keep the bass on its original path and bound the lift of faint differences.
vector<double> flightSide(const Track& x){
 const int n=int(x.size());
 vector<double> detail(n);
 auto upper=bandBase(x,150.);
 for(int i=0;i<n;i++){
  upper[i].l=x[i].l-upper[i].l;
  upper[i].r=x[i].r-upper[i].r;
 }
 auto body=bandBase(upper,1500.);
 for(int i=0;i<n;i++){
  upper[i].l-=body[i].l;upper[i].r-=body[i].r;
 }
 auto capture=[&](const Track& band,double ratio,double limit){
  double mm=0.,ms=0.,ss=0.;
  for(auto f:band){
   double m=.5*(f.r+f.l),s=.5*(f.r-f.l);
   mm+=m*m;ms+=m*s;ss+=s*s;
  }
  if(mm<1.e-14||ss<1.e-14)return;
  double projection=ms/mm;
  double residual=ss-projection*ms;
  if(residual<=mm*1.e-7)return;
  // .56 is already present in the original motion panner.
  double gain=clamp(ratio*sqrt(mm/residual)-.56,0.,limit);
  for(int i=0;i<n;i++){
   auto f=band[i];
   detail[i]+=.5*gain*((f.r-f.l)-projection*(f.r+f.l));
  }
 };
 capture(body,.74,13.);
 capture(upper,.55,2.1);
 // A brief noisy channel or a dropout must not dominate a quiet crossing.
 vector<double> midPower(n),sidePower(n);
 for(int i=0;i<n;i++){
  double m=.5*(x[i].l+x[i].r);
  midPower[i]=m*m;sidePower[i]=detail[i]*detail[i];
 }
 midPower=smooth(midPower,1920);sidePower=smooth(sidePower,1920);
 for(int i=0;i<n;i++){
  double bound=.63*sqrt(midPower[i]/(sidePower[i]+1.e-18));
  detail[i]*=min(1.,bound)*sat(min(i,n-1-i)/480.);
 }
 return detail;
}
// Keep the recorded width without letting a short, one-sided resonance
// steer the fly-by. Compare the stereo balance before and after adding Side.
void addStableSpace(Track& path,const vector<double>& space){
 const int n=int(path.size());
 if(space.empty()||n==0)return;
 vector<double> left(n),right(n),wideLeft(n),wideRight(n);
 for(int i=0;i<n;i++){
  auto [l,r]=path[i];
  double a=l-space[i],b=r+space[i];
  left[i]=l*l;right[i]=r*r;
  wideLeft[i]=a*a;wideRight[i]=b*b;
 }
 // Centered windows keep the original crossing time, even on fast passes.
 constexpr int radius=9*48;
 for(auto p:{&left,&right,&wideLeft,&wideRight})*p=smooth(*p,radius);
 double peak=0.;
 for(int i=0;i<n;i++)peak=max(peak,wideLeft[i]+wideRight[i]);
 double floorPower=peak*.000075+1.e-18;
 vector<double> shift(n);
 for(int i=0;i<n;i++){
  double l=(wideLeft[i]+floorPower)/(left[i]+floorPower);
  double r=(wideRight[i]+floorPower)/(right[i]+floorPower);
  shift[i]=.25*log(l/r);
 }
 auto trend=smooth(shift,70*48,true);
 for(int i=0;i<n;i++){
  double power=wideLeft[i]+wideRight[i];
  double correction=clamp(shift[i]-trend[i],-.22,.22)*power/(power+4.*floorPower);
  // Correct Side only. The sum, pitch and intended pan trajectory are retained.
  double s=space[i]+.5*(path[i].l+path[i].r)*correction;
  path[i].l-=s;path[i].r+=s;
 }
}
// A ringing recording can include multiple small strikes under a single
// flight. Preserve its waveform and local spectral balance, but derive a
// slower energy contour so those strikes do not retrigger the crossing.
// Centered complementary crossovers: identical phase and no delay between
// adjacent bands. A smoothstep response rejects bleed from both neighbors.
Track flightLow(const Track& x,double hz){
 auto first=bandBase(x,hz);
 auto second=bandBase(first,hz);
 auto third=bandBase(second,hz);
 for(size_t i=0;i<x.size();i++){
  second[i].l=3.*second[i].l-2.*third[i].l;
  second[i].r=3.*second[i].r-2.*third[i].r;
 }
 return second;
}
// Preserve Mid. Keep bass on the actual fly-by path instead of allowing a
// short vibration in one microphone to swing the low end across the listener.
void alignFlightBass(Track& x,int center,double nearTime,double beta,double breadth,
                     const QuickFlight& flight={},double width=.197){
 Track offset(x.size());
 for(int i=0;i<int(x.size());i++){
  auto f=x[i];
  double pan=breadth*passPoint(flight.travel((i-center)/48000.,width).position,nearTime,beta).pan;
  double slope=pan/(1.+sqrt(max(0.,1.-pan*pan)));
  offset[i].l=.5*((f.r-f.l)-slope*(f.l+f.r));
 }
 auto bass=flightLow(offset,350.);
 for(size_t i=0;i<x.size();i++){
  double correction=.94*bass[i].l-.12*(offset[i].l-bass[i].l);
  x[i].l+=correction;x[i].r-=correction;
 }
}
void continuousFlight(Track& x,int center,double width){
 const int n=int(x.size());
 if(n<64)return;
 // Use the same envelope for both ears. Keep the original relative timing,
 // ignore the noise floor and limit the amount a trough can be lifted.
 auto contour=[&](Track& band,int radius,double span,double amount,double blend,double lift=1.75){
  vector<double> energy(n);
  double original=0.;
  for(int i=0;i<n;i++){
   auto f=band[i];
   energy[i]=f.l*f.l+f.r*f.r;
   original+=energy[i];
  }
  if(original<1.e-14)return;
  auto local=smooth(energy,radius);
  double floorPower=*max_element(local.begin(),local.end())*.000025+1.e-18;
  for(int i=0;i<n;i++)energy[i]=log1p(local[i]/floorPower);
  auto trend=smooth(energy,int(48000.*span*clamp(width/.197,.78,1.28)));
  double shaped=0.;
  for(int i=0;i<n;i++){
   double change=.5*amount*(trend[i]-energy[i]);
   double g=exp(clamp(change,-2.8,lift)*local[i]/(local[i]+8.*floorPower));
   scale(band[i],g);
   shaped+=band[i].l*band[i].l+band[i].r*band[i].r;
  }
  double match=min(2.4,blend*sqrt(original/max(shaped,1.e-18)));
  for(auto& f:band)scale(f,match);
 };
 auto sub=flightLow(x,62.),bass=flightLow(x,270.);
 auto body=flightLow(x,850.),detail=flightLow(x,2900.);
 for(int i=0;i<n;i++){
  x[i].l-=detail[i].l;x[i].r-=detail[i].r;
  detail[i].l-=body[i].l;detail[i].r-=body[i].r;
  body[i].l-=bass[i].l;body[i].r-=bass[i].r;
  bass[i].l-=sub[i].l;bass[i].r-=sub[i].r;
 }
 // Long integration for bass, short for metal ticks. Leave the sub band
 // unmodulated, and never follow the individual cycles of a low tone.
 contour(bass,576,.082,1.03,1.,.58);
 contour(body,336,.080,1.04,.96);
 contour(detail,144,.095,1.15,.85);
 contour(x,96,.110,1.15,.86);
 for(int i=0;i<n;i++){
  x[i].l+=.91*sub[i].l+bass[i].l+body[i].l+detail[i].l;
  x[i].r+=.91*sub[i].r+bass[i].r+body[i].r+detail[i].r;
 }
 // Define one shared crest for the entire flight, keeping its approach
 // and trailing edge audible even when source attacks were very pronounced.
 contour(x,480,.067,.90,1.,.42);
 for(int i=0;i<n;i++){
  double u=(i-center)/(48000.*width);
  double d=u/(u<0?.40:.26);
  scale(x[i],.85+.23*exp(-.5*d*d));
 }
}
// Quick Whoosh uses a single continuous read per distinct recording.
bool cleanSweep(Track&body,Accents&out,const Params&v,const array<Audio,8>&src,unsigned mask,const QuickFlight& flight={}){
 int n=int(body.size()),center=int(n*v[PASSAT]*.01);
 if(n<64||!src[1])return false;
 for(auto&layer:out)layer.assign(n,{});
 // Distance broadens the pass and reduces its angular speed. 1.65 m and
 // 100% Doppler reproduce the calibrated quick preset at its original rate.
 double depth=pow(v[CLOSEST]/1.65,.42);
 double width=flight.width(v)*pow(depth,.36);
 double breadth=flight.axial()?0.:clamp(v[PAN]*.01/sqrt(depth),0.,.97);
 double dop=clamp(v[DOP]*.01,0.,1.38);
 for(int j:{1,0,2,3}){
  if(!audible(v,j)||!src[j]||(j!=1&&!(mask&(1u<<j))))continue;
  if(j!=1&&src[j]==src[1])continue;
  const auto&w=*src[j];int count=int(w.v.size());
  if(count<16||w.hz<1)continue;
  double step=w.hz/48000.*exp2((v[at(j,KEY)]-(j==0?3.:j==3?-4.:0.))/12.);
  int span=min(count,max(1,int(.060*w.hz))),anchor=0;
  double e=0,best=0;
  for(int i=0;i<count;i++){
   e+=w.energyAt(i);if(i>=span)e-=w.energyAt(i-span);
   if(i<span-1)continue;
   double score=e*(1.-.38*abs((i-.5*span)/count-w.focus));
   if(score>best){best=score;anchor=i-span/2;}
  }
  // Skip the attack only if the following resonance can sustain a pass.
  // Otherwise preserve the strongest region, including short or quiet clips.
  double bend=.32*dop,turn=.40*width*depth;
  auto clockAt=[&](double t){return t-bend*turn*log(cosh(t/turn));};
  int start=anchor+span,tail=start+int(step*48000.*(clockAt(1.32*width)-clockAt(-2.22*width)));
  bool ring=false;
  if(j==1&&tail<count&&best>1.e-12){
   double before=0,after=0;
   for(int k=0;k<span;k++){
    if(anchor-3*span-k>=0)before+=w.energyAt(anchor-3*span-k);
    after+=w.energyAt(tail-k);
   }
   ring=anchor>=3*span&&before<.10*best&&after>.002*best;
  }
  if(ring){bend=.47*dop;turn=.32*width*depth;}
  double pivot=ring?start-step*48000.*clockAt(-2.22*width):anchor;
  const double nearTime=.26*width*depth,beta=.335*dop;
  Track x(n);
  for(int i=0;i<n;i++){
   double t=(i-center)/48000.-(j==3?.58*width:0.);
   auto path=flight.travel(t,width);
   auto point=readFlight(t,path,flight,ring,width,turn,bend,nearTime,beta);
   double pos=pivot+point.time*48000.*step;
   if(pos<0||pos>=count)continue;
   double side=0,rate=step*point.rate;
   // Use a longer anti-alias kernel for a direct high-rate source sweep.
   double mid=ring?sampleAt<56>(w,pos,rate,0,count,&side):sampleAt(w,pos,rate,0,count,&side);
   double fade=sat(min(pos,count-pos)/min(.025*w.hz,.12*count));
   double u=flight.envelopeTime(path.position)/(width*(t<0?.88:1.48));
   double gain=fade*(ring?sat((pos-start)/(.055*w.hz)):exp(-.5*u*u));
   x[i]={(mid-side)*gain,(mid+side)*gain};
  }
  if(ring)flightContour(x,center,width,flight);
  vector<double> space;
  if(ring&&!w.side.empty()&&v[PAN]>0.)space=flightSide(x);
  auto low=bandBase(x,j==0?410.:220.);
  double lr=0,power=0;
  for(auto f:low){lr+=2*f.l*f.r;power+=f.l*f.l+f.r*f.r;}
  double bias=.72*sat(-lr/max(power,1.e-14));
  for(int i=0;i<n;i++){
   auto f=x[i],b=low[i];
   double m=.5*(f.l+f.r)+bias*.5*(b.l-b.r);
   double s=.28*(f.r-f.l-b.r+b.l);
   double t=flight.travel((i-center)/48000.,width).position;
   double u=flight.curve?t/(width*depth):(i-center)/(48000.*width*depth);
   auto point=ring?passPoint(t,nearTime,beta):PassPoint{0.,1.,.72*tanh(2.*u),1.};
   double pan=breadth*point.pan;
   // A gentle distance law complements the existing source envelope.
   double level=.40+.60*point.proximity;
   m*=level;s*=level;
   x[i]={(m-s)*sqrt(1.-pan),(m+s)*sqrt(1.+pan)};
   if(!space.empty())space[i]*=level*(.65+.35*point.proximity)*sat(v[PAN]/82.);
  }
  addStableSpace(x,space);
  if(ring){
   if(!space.empty())alignFlightBass(x,center,nearTime,beta,breadth,flight,width);
   continuousFlight(x,center,width);
  }
  if(flight.fixed||flight.curve||flight.axial()||v[CLOSEST]!=1.65||v[DOP]!=92.){
   // A fixed, short time window can cut through a sustained recording.
   for(int i=0;i<n;i++)scale(x[i],sat(min(i,n-1-i)/min(720.,.04*n)));
  }
  double g=min(36.,sqrt((j==1?.027:j==0?.014:.004)/max(1.e-15,maxEnergy(x))));
  for(auto&f:x)scale(f,g);
  if(j==1)body=std::move(x);else out[j==0?0:j]=std::move(x);
 }
 return peakOf(body)>1.e-8;
}
// Shape only the isolated Impact, before the common stem/peak gain.
// Time-aligned bands preserve polarity. No oscillator or new noise source.
void shapeImpact(Track& x,int hit,double amount,double size){
 auto bass=bandBase(x,180.),sub=bandBase(x,36.),body=bandBase(x,2100.);
 for(int i=max(0,hit-1200);i<int(x.size());i++){
  double t=(i-hit)/48000.;
  double attack=exp(-abs(t)/(t<0?.0018:.013));
  double weight=exp(-abs(t)/(t<0?.003:.076));
  double pre=t<0?.36*sat(-t/.004):0.;
  double tail=t>0?.32*(1.-exp(-t/.045)):0.;
  auto shape=[&](double a,double b,double c,double d){
   double y=a*(1.-pre-tail)+amount*(attack*(.96*a+.32*(a-d))
             +weight*(.84+.92*size)*(b-c));
   return y*sat(i/48.)*sat((x.size()-1-i)/96.);
  };
  x[i]={shape(x[i].l,bass[i].l,sub[i].l,body[i].l),
        shape(x[i].r,bass[i].r,sub[i].r,body[i].r)};
 }
}
Track motionStrike(const array<Audio,8>&src,const Params&v,unsigned mask,int n,double amount,bool steady){
 Track sum(n);
 double speed=clamp(v[SPEEDP]*.01,.5,2.);
 double size=sat(v[MASS]*.01);
 int hit=clamp(int(n*(v[PASSAT]+v[IMPACTSHIFT])*.01),0,n-1);
 double sustain=(.155+.19*size)*pow(speed,-.88);
 int start=max(0,hit-int(4800/speed)),stop=min(n,hit+int(48000*5*sustain));
 double weights[]={.64,1.,.59,.48};
 for(int j:{1,0,2,3}){
  if(!src[j]||(j!=1&&(!(mask&(1u<<j))||src[j]==src[1])))continue;
  const auto&w=*src[j];int count=int(w.v.size());
  if(count<16||w.hz<1)continue;
  double step=(w.hz/48000.)*exp2(v[at(j,KEY)]/12.);
  // Find a full-bodied region, retaining enough material on both sides.
  int hop=max(1,w.hz/100),span=min(count,max(8,int(.11*48000*step)));
  int pivot=0;double best=0,energy=0;
  for(int i=0;i<count;i++){
   energy+=w.energyAt(i);
   if(i>=span)energy-=w.energyAt(i-span);
   if(i+1<span||((i+1-span)%hop&&i!=count-1))continue;
   double score=energy*(1.-.22*abs((i-.5*span)/count-w.focus));
   if(score>best){best=score;pivot=i+1-span+span/5;}
  }
  if(best<1.e-12)continue;
  Track lane(n);
  double fall=(.035+.026*size)/speed;
  double excursion=steady?0.:.18+.47*amount;
  auto clock=[&](double t){
   double k=t<0?.012/speed:fall;
   return (.91*t+excursion*k*(t<0?expm1(t/k):-expm1(-t/k)))*48000*step;
  };
  double pos=pivot+clock((start-hit)/48000.);
  for(int i=start;i<stop;i++){
   double t=(i-hit)/48000.,next=pivot+clock(t+1./48000.);
   if(pos>=0&&pos<count){
    double side=0,mid=sampleAt(w,pos,next-pos,0,count,&side);
    double edge=sat(min(pos,count-pos)/(min(.004*step*48000.,count*.09)));
    double env=t<0?exp(t*speed/(.005+.006*(1.-amount))):
     exp(-max(0.,t-.042/speed)/sustain);
    double blend=steady?1.:1.+.21*sin(j*1.86+t*speed*9.);
    double gain=env*edge*blend*sat(min(i-start,stop-1-i)/128.);
    lane[i]={(mid-side)*gain,(mid+side)*gain};
   }
   pos=next;
  }
  double g=min(24.,weights[j]*sqrt(.012/max(1.e-12,maxEnergy(lane))));
  for(int i=start;i<stop;i++){sum[i].l+=lane[i].l*g;sum[i].r+=lane[i].r*g;}
 }
 // Mild mid scoop, linked soft saturation and slow-attack compression.
 auto lo=bandBase(sum,280.),hi=bandBase(sum,3000.);
 double envelope=0,drive=1.25+1.65*amount;
 for(int i=start;i<stop;i++){
  Frame&f=sum[i];f.l-=.13*(hi[i].l-lo[i].l);f.r-=.13*(hi[i].r-lo[i].r);
  double pk=max(abs(f.l),abs(f.r));
  envelope+=(pk-envelope)*(pk>envelope?.0011:.00021);
  double comp=pow(.12/max(.12,envelope),.53);
  double z=pk*drive;
  scale(f,comp*(z>1.e-9?tanh(z)/z:1.));
 }
 return sum;
}
// Prefer a swell with both a body and a sustained texture. A very short,
// bright edge is a useful fallback, but often picks a whistle in a roar.
int textureOnset(const Sample& w){
 const int hop=max(1,w.hz/1000),blocks=int(w.v.size())/hop;
 if(w.hz<8000||blocks<160)return -1;
 vector<double> bright(blocks+1),body(blocks+1),bass(blocks+1);
 double fast=1.-exp(-tau*1250./w.hz),slow=1.-exp(-tau*360./w.hz);
 double dc=1.-exp(-tau*85./w.hz),low[2]{},base[2]{},top[2]{};
 for(int i=0;i<blocks;i++){
  double hi=0.,mid=0.,sub=0.;
  for(int k=i*hop;k<(i+1)*hop;k++){
   for(int c=0;c<(w.side.empty()?1:2);c++){
    double x=c?w.side[k]:w.v[k];
    top[c]+=fast*(x-top[c]);base[c]+=slow*(x-base[c]);low[c]+=dc*(x-low[c]);
    hi+=(x-top[c])*(x-top[c]);
    mid+=(base[c]-low[c])*(base[c]-low[c]);
    sub+=low[c]*low[c];
   }
  }
  bright[i+1]=bright[i]+hi/hop;
  body[i+1]=body[i]+mid/hop;
  bass[i+1]=bass[i]+sub/hop;
 }
 double best=0.,bestEdge=0.;
 int pos=-1,edge=-1;
 for(int i=16;i<=blocks-135;i++){
  auto mean=[&](const vector<double>& e,int a,int b){return (e[i+b]-e[i+a])/(b-a);};
  double attack=mean(bright,0,6),prior=mean(bright,-14,0);
  if(attack<1.e-11)continue;
  double head=mean(body,0,28),tail=mean(body,28,100);
  if(attack>=1.35*prior&&head>1.e-11){
   double score=attack*pow(head,.16)/pow(prior+.10*attack,.45);
   if(score>bestEdge){bestEdge=score;edge=(i+3)*hop;}
  }
  if(i<32||head<1.e-11||tail<.10*head)continue;
  double rise=head/(mean(body,-32,0)+1.e-14);
  double air=mean(bright,0,24),after=mean(bright,24,100);
  if(rise<1.45||after<.12*air||air<.75*mean(bright,-24,0))continue;
  double rumble=mean(bass,0,28)/(mean(bass,-32,0)+1.e-14);
  // A big crest that collapses immediately tends to read as a drum hit.
  double sustain=min(1.,tail/head);
  double score=sqrt(sqrt(head*tail*air*after))*min(3.,rise)*sustain/max(1.,rumble);
  if(score>best){best=score;pos=i*hop;}
 }
 return pos>=0?pos:edge;
}

// Find stationary narrow peaks in the contact, relative to their neighbors.
// Use a single stereo-linked curve for the whole event so the flame's moving
// detail is left intact and the residual tones never pulse between frames.
void softenContactRinging(Track& x,int first,int last){
 constexpr int size=2048,hop=size/2;
 if(last-first<size)return;
 vector<Bin> bins(size);
 vector<double> power(hop+1),gain(hop+1,1.);
 for(int off=first;off+size<=min(last,first+14400);off+=hop){
  for(int k=0;k<size;k++){
   auto f=x[off+k];
   bins[k]=Bin(f.l,f.r)*(.5-.5*cos(tau*k/size));
  }
  pass_detail::fft(bins,false);
  for(int k=1;k<hop;k++)power[k]+=norm(bins[k])+norm(bins[size-k]);
 }
 // A median is insensitive to several adjacent partials or a stereo pair.
 for(int k=32;k<=480;k++){
  array<double,33> nearby;
  copy_n(power.begin()+k-16,nearby.size(),nearby.begin());
  auto mid=nearby.begin()+16;
  nth_element(nearby.begin(),mid,nearby.end());
  double reference=6.*(*mid)+1.e-14;
  if(power[k]<=reference)continue;
  double g=max(.055,sqrt(reference/power[k]));
  for(int j=-3;j<=3;j++)
   gain[k+j]=min(gain[k+j],g+(1.-g)*(.5-.5*cos(tau*j/8.)));
 }
 // Symmetric gains on a zero-padded stereo FFT keep both channels in time.
 int n=1;while(n<last-first+size)n*=2;
 bins.assign(n,Bin{});
 for(int i=first;i<last;i++)bins[i-first]=Bin(x[i].l,x[i].r);
 pass_detail::fft(bins,false);
 for(int i=1;i<n/2;i++){
  double bin=double(i)*size/n;
  int k=int(bin);
  double g=gain[k]+(bin-k)*(gain[k+1]-gain[k]);
  bins[i]*=g;bins[n-i]*=g;
 }
 pass_detail::fft(bins,true);
 for(int i=first;i<last;i++)x[i]={bins[i-first].real(),bins[i-first].imag()};
}
// Detect a tick which dominates an otherwise sustained recorded contact.
// Compare a sliding 1 ms window with the first 160 ms of the event.
bool isolatedContactPeak(const Track& x,int center,int last){
 if(last-center<4800)return false;
 double total=0.,local=0.,peak=0.;
 auto power=[](Frame f){return f.l*f.l+f.r*f.r;};
 for(int i=center;i<min(last,center+7680);i++){
  double e=power(x[i]);total+=e;local+=e;
  if(i>=center+48)local-=power(x[i-48]);
  peak=max(peak,local);
 }
 return total>1.e-12&&peak>.14*total;
}

// Rebuild only a spike-dominated automatic hit from the continuous sound
// under it. Keep the original timing, polarity and interchannel phase.
bool sustainedContact(Track& hit,const Track& source,const Track& sub,int first,
                      int center,int last,double decay,double amount){
 int end=min(last,center+12480),span=end-center;
 if(span<4800)return false;
 Track texture(source.size());
 for(int i=first;i<last;i++){
  texture[i]={source[i].l-sub[i].l,source[i].r-sub[i].r};
 }
 // Suppress subsonic mic movement before measuring the flame's body.
 auto rumble=flightLow(texture,62.);
 for(int i=first;i<last;i++){
  texture[i].l-=rumble[i].l;texture[i].r-=rumble[i].r;
 }
 // Recover the turbulent low end from the same recording. Two gentle
 // high-passes reject microphone movement below the useful pressure band.
 auto pressure=flightLow(sub,65.);
 for(int i=first;i<last;i++)pressure[i]={sub[i].l-pressure[i].l,sub[i].r-pressure[i].r};
 auto drift=flightLow(pressure,43.);
 for(int i=first;i<last;i++){
  pressure[i].l-=drift[i].l;pressure[i].r-=drift[i].r;
 }
 auto body=flightLow(texture,300.),mid=flightLow(texture,1300.);
 for(int i=first;i<last;i++){
  texture[i].l-=mid[i].l;texture[i].r-=mid[i].r;
  mid[i].l-=body[i].l;mid[i].r-=body[i].r;
 }
 // Reference each band to its median rather than the crack's peak. The
 // longer bass window follows the swell without tracking individual cycles.
 auto contour=[&](Track& band,int radius,double strength,double knee){
  vector<double> power(band.size());
  for(int i=first;i<last;i++)power[i]=.5*(band[i].l*band[i].l+band[i].r*band[i].r);
  auto env=smooth(power,radius);
  vector<double> levels(env.begin()+center,env.begin()+end);
  auto median=levels.begin()+span/2;
  nth_element(levels.begin(),median,levels.end());
  double ref=*median;
  if(ref<1.e-13)return 0.;
  double sum=0.;
  for(int i=first;i<last;i++){
   double ratio=env[i]/ref;
   double g=min(1.9,pow(ratio+.02,-.5*strength)*pow(1.+ratio/16.,-knee));
   scale(band[i],g);
   if(i>=center&&i<min(end,center+9000))sum+=power[i]*g*g;
  }
  return sqrt(sum/min(span,9000));
 };
 double bass=contour(body,1224,.77,.25);
 double heat=contour(mid,240,.87,.34);
 double fizz=contour(texture,60,.82,.21);
 // A lone click with no underlying recording has no usable bed.
 if(bass<1.e-6||heat<.002*bass||fizz<.0005*bass)return false;
 double weight=contour(pressure,1600,.78,.26);
 double gp=weight>1.e-8?min(3.,(.28+.24*amount)*bass/weight):0.;
 double gm=min(14.,.58*bass/heat),gh=min(18.,(.34+.10*amount)*bass/fizz);
 for(int i=first;i<last;i++){
  double t=(i-center)/48000.,u=max(0.,t);
  auto rise=[&](double lead,double time){
   double a=sat((t+lead)/(lead+time));
   return a*a*(3.-2.*a);
  };
  // A short, broad crest leads into a longer burn. All bands retain the
  // irregular motion of the recording, with no tuned kick or pitch sweep.
  double crest=(.40+.36*amount)*exp(-.5*pow(u/(.27*decay),2));
  auto hold=[&](double onset,double release){
   return exp(-max(0.,u/decay-onset)/release);
  };
  double low=gp*rise(.009,.098*decay)*(1.+.74*crest)*hold(.43,.72);
  double p=.94*rise(.011,.108*decay)*(1.+crest)*hold(.68,.88);
  double m=gm*rise(.007,.082*decay)*(1.+.85*crest)*hold(.47,.97);
  double h=gh*rise(.010,.065*decay)*(.55*hold(0.,.65)+.45*hold(0.,1.48));
  // Fire take: a single broad ignition opens into the existing flame bed.
  // Keep upper crackle behind the turbulent mids as the front blooms.
  double q=sat((u/decay-.245)/.86);
  double front=1.-q*q*(3.-2.*q);
  double bloom=.53+.47*front;
  low*=bloom*.92;
  p*=bloom;
  m*=(.55+.69*front);
  h*=(.51+.25*front);
  double fade=sat(i/48.)*sat((last-1-i)/1440.);
  hit[i]={fade*(low*pressure[i].l+p*body[i].l+m*mid[i].l+h*texture[i].l),
          fade*(low*pressure[i].r+p*body[i].r+m*mid[i].r+h*texture[i].r)};
 }
 return true;
}
// Read a single unbroken piece of the locked source at its original pitch
// (plus the user's pitch setting). No swept oscillators or generated noise.
bool recordedContact(Track& hit,const Sample& w,const Params& v,double amount,bool* ignition=nullptr){
 if(ignition)*ignition=false;
 int pos=textureOnset(w),n=int(hit.size());
 if(pos<0||n<64)return false;
 int center=clamp(int(n*(v[PASSAT]+v[IMPACTSHIFT])*.01),0,n-1);
 double step=w.hz/48000.*exp2(v[at(1,KEY)]/12.);
 double decay=(.122+.074*sat(v[MASS]*.01))/sqrt(clamp(v[SPEEDP]*.01,.5,2.));
 int first=max(0,center-864),last=min(n,center+int(5*decay*48000));
 Track x(n);
 for(int i=first;i<last;i++){
  double cursor=pos+(i-center)*step;
  double side=0.,mid=sampleAt<56>(w,cursor,step,0,int(w.v.size()),&side);
  x[i]={mid-side,mid+side};
 }
 softenContactRinging(x,first,last);
 auto sub=flightLow(x,100.),lo=flightLow(x,340.),edge=flightLow(x,840.);
 // Isolate the wide, high-frequency crackle after suppressing the
 // recording's whistles. The steep transition keeps the upper midrange
 // out of this layer. Both channels share a common level and envelope.
 auto crackle=flightLow(x,4400.);
 for(int i=first;i<last;i++)crackle[i]={x[i].l-crackle[i].l,x[i].r-crackle[i].r};
 auto spill=flightLow(crackle,4000.);
 for(int i=first;i<last;i++){
  crackle[i].l-=spill[i].l;crackle[i].r-=spill[i].r;
 }
 double ll=0.,rr=0.,lr=0.,air=0.,top=0.;
 for(int i=center;i<min(last,center+4800);i++){
  double l=lo[i].l-sub[i].l,r=lo[i].r-sub[i].r;
  ll+=l*l;rr+=r*r;lr+=l*r;
  air+=pow(x[i].l-edge[i].l,2)+pow(x[i].r-edge[i].r,2);
  top+=pow(crackle[i].l,2)+pow(crackle[i].r,2);
 }
 if(ll+rr<1.e-12||air<.0008*(ll+rr))return false;
 // Limit the brightness relative to the body. Let the middle of the roar
 // carry the attack, with the recorded crackle continuing into the tail.
 double high=clamp(.30*sqrt((ll+rr)/air),.58,1.7);
 // No extra lift on already bright recordings, or on the noise floor.
 double sparkle=clamp(.180*sqrt((ll+rr)/(top+1.e-15))-.9*high,0.,6.);
 sparkle*=sat(top/(.00015*(ll+rr)));
 Track shaped(n);
 for(int i=first;i<last;i++){
  double t=(i-center)/48000.;
  double lead=sat((t+.018)/.018),rise=lead*lead*(3.-2.*lead);
  double time=max(0.,t);
  double bed=exp(-time/decay),flare=exp(-time/.050);
  double l=lo[i].l-.96*sub[i].l,r=lo[i].r-.96*sub[i].r;
  double core=lr<0.?(ll>rr?l:r):.5*(l+r);
  double body=.60*(.64*bed+.36*exp(-time/.084))*core;
  double detail=1.80*bed+(.58+.60*amount)*flare;
  double lift=high*(.91*bed+(.24+.28*amount)*flare);
  double env=rise*rise*sat((last-1-i)/480.)*sat(i/48.);
  double bright=sparkle*(bed+(.4+.4*amount)*flare);
  auto channel=[&](double f,double b,double e,double c){
   return env*(body+detail*(e-b)+lift*(f-e)+bright*c);
  };
  shaped[i]={channel(x[i].l,lo[i].l,edge[i].l,crackle[i].l),
             channel(x[i].r,lo[i].r,edge[i].r,crackle[i].r)};
 }
 const bool sustained=isolatedContactPeak(shaped,center,last)&&
  sustainedContact(shaped,x,sub,first,center,last,decay,amount);
 if(maxEnergy(shaped)<1.e-14)return false;
 if(ignition)*ignition=sustained;
 hit=std::move(shaped);
 return true;
}
#include "impact_body.hpp"
#include "impact_burst.hpp"
// Keep the contact near center. Measure the wind from 16 ms before to
// 32 ms after the marker and let the release follow a little of its pan.
// Return the local wind/hit energy ratio before the common mix gain.
double placeContact(Track& hit,const Track& wind,int center,double motion){
 int n=int(hit.size());
 if(motion<=0.||center<0||center>=n||wind.size()!=hit.size())return 0.;
 double left=0.,right=0.;
 for(int i=max(0,center-768);i<min(n,center+1536);i++){
  left+=wind[i].l*wind[i].l;right+=wind[i].r*wind[i].r;
 }
 if(left+right<1.e-12)return 0.;
 double pan=motion*clamp((right-left)/(right+left),-.74,.74);
 // Balance the entire attack once, including any low-frequency mic bias.
 // Use only positive gains: preserve the recording's interchannel timing
 // and width, and keep the balance steady across individual crackles.
 double l=0.,r=0.;
 for(int i=center;i<min(n,center+3600);i++){
  l+=hit[i].l*hit[i].l;r+=hit[i].r*hit[i].r;
 }
 double trim=motion*clamp(.25*log((r+1.e-15)/(l+1.e-15)),-.32,.32);
 double gl=exp(trim),gr=exp(-trim);
 for(int i=0;i<n;i++){
  auto& f=hit[i];
  if(f.l==0.&&f.r==0.)continue;
  double v=sat((i-center-1680)/7200.);
  double p=pan*(.025+.245*v*v*(3.-2.*v));
  f.l*=gl*sqrt(1.-p);
  f.r*=gr*sqrt(1.+p);
 }
 double bed=0.,strike=0.;
 for(int i=center;i<min(n,center+2880);i++){
  bed+=wind[i].l*wind[i].l+wind[i].r*wind[i].r;
  strike+=hit[i].l*hit[i].l+hit[i].r*hit[i].r;
 }
 return strike>1.e-12?bed/strike:0.;
}
// Fall back to a designed contact only if the recording has no usable edge.
// Retain its upper detail and excite a short centered, falling resonance.
// Never add this to a user-supplied Impact recording.
void defineContact(Track& hit,const Params& v,double amount){
 const int n=int(hit.size());
 if(!n||amount<=0.)return;
 const int atHit=clamp(int(n*(v[PASSAT]+v[IMPACTSHIFT])*.01),0,n-1);
 const double speed=clamp(v[SPEEDP]*.01,.5,2.),mass=sat(v[MASS]*.01);
 auto low=bandBase(hit,145.),edge=bandBase(hit,1450.);
 double power=0.,detail=0.;
 int end=min(n,atHit+1920);
 for(int i=atHit;i<end;i++){
  auto f=hit[i],b=edge[i];
  power+=f.l*f.l+f.r*f.r;
  detail+=(f.l-b.l)*(f.l-b.l)+(f.r-b.r)*(f.r-b.r);
 }
 if(power<1.e-12)return;
 const double rms=sqrt(power/(2.*(end-atHit)));
 const double high=min(10.,.52*sqrt(power/max(1.e-12,detail)));
 const double pitch=exp2((.5-mass)*.72);
 for(int i=0;i<n;i++){
  double t=(i-atHit)/48000.;
  if(t<0.){hit[i]={};continue;}
  auto mode=[&](double hz,double sweep,double drop,double decay){
   double cycles=hz*t-sweep*drop*expm1(-t/drop);
   return sin(tau*pitch*cycles)*exp(-t/decay);
  };
  double onset=-expm1(-t/.00045);
  double weight=mode(64.,157.,.014,.069+.037*mass);
  double knock=mode(161.,296.,.011,.036)+.57*mode(319.,205.,.006,.019);
  double snap=.39*mode(875.,620.,.002,.007)+.29*mode(1630.,600.,.0018,.004);
  double core=rms*((.87+.43*amount)*weight+.82*knock+snap);
  auto f=hit[i],lo=low[i],hi=edge[i];
  double attack=high*(.61+amount)*exp(-t/.017);
  double decay=exp(-t*sqrt(speed)/.12);
  double mid=(.5*(f.l+f.r)-.43*(lo.l+lo.r))*decay;
  double side=.24*(f.r-f.l-lo.r+lo.l)*decay;
  double gain=onset*sat((n-1-i)/144.);
  hit[i]={gain*(core+mid-side+attack*(f.l-hi.l)),
          gain*(core+mid+side+attack*(f.r-hi.r))};
 }
}
// Keep the excitation for a synthesized hit independent of subsequent Body picks.
struct QuickMix {
 array<Audio,8> strike{};
 unsigned mask=0;
 int duckDb=4;
 QuickFlight flight{};
};

Track soloBus(const Track& body,const Accents& parts,const Params& v,bool hits){
 Track bus(body.size());
 if(!hits&&audible(v,1))bus=body;
 for(int k=0;k<7;k++){
  int j=layerIds[k];
  if((j>=4)!=hits||!audible(v,j))continue;
  for(size_t i=0;i<parts[k].size();i++){
   bus[i].l+=parts[k][i].l;
   bus[i].r+=parts[k][i].r;
  }
 }
 return bus;
}

// Offline 48 kHz sidechain. Follow the rendered hit bus (including Punch),
// using an 8 ms sliding peak, 2 ms attack and 85 ms release.
using DuckCurve=vector<pair<double,double>>;
DuckCurve reaperDuck(const Track& body,const Accents& parts,const Params& v,int db){
 DuckCurve curve;
 if(db<=0)return {};
 auto key=soloBus(body,parts,v,true);
 double peak=peakOf(key);
 if(peak<1.e-7)return {};
 const double attack=1.-exp(-1./96.),release=1.-exp(-1./4080.);
 double env=0.;
 deque<int> window;
 auto level=[&](int i){return max(abs(key[i].l),abs(key[i].r));};
 for(int i=0,right=0;i<int(body.size());i++){
  while(!window.empty()&&window.front()<i)window.pop_front();
  for(;right<=i+384&&right<int(key.size());right++){
   while(!window.empty()&&level(window.back())<=level(right))window.pop_back();
   window.push_back(right);
  }
  double target=level(window.front())/peak;
  env+=(target-env)*(target>env?attack:release);
  double gain=pow(10.,-.05*clamp(db,0,12)*env);
  // RPP linear track volume, sampled at 1 ms. Keep the generated WAVs dry.
  if(i%48==0||i==int(body.size())-1){
   if(curve.size()>=2&&curve.back().second==gain&&curve[curve.size()-2].second==gain)
    curve.pop_back();
   curve.emplace_back(i/48000.,gain);
  }
 }
 // Keep the RPP editable. Limit interpolation error to 0.001 linear gain
 // at every sampled point, splitting before a slope exits the valid range.
 if(curve.size()<3)return curve;
 DuckCurve points{curve.front()};
 double low=-1e9,high=1e9;
 for(size_t i=1;i<curve.size();i++){
  auto [t,g]=curve[i];
  auto slope=(g-points.back().second)/(t-points.back().first);
  if(slope<low||slope>high){
   points.push_back(curve[i-1]);
   low=-1e9;high=1e9;
  }
  double dt=t-points.back().first,dg=g-points.back().second;
  low=max(low,(dg-.001)/dt);
  high=min(high,(dg+.001)/dt);
 }
 points.push_back(curve.back());
 return points;
}

void writeQuickRpp(FILE* r,const Params& v,int mode,const DuckCurve& curve,int frames){
 double duration=frames/48000.;
 auto marker=[&](int id,double percent,const char* name){
  fprintf(r," MARKER %d %.9f \"%s\" 0 0 1\n",id,duration*sat(.01*percent),name);
 };
 if(mode!=1)marker(1,v[PASSAT],"Whoosh");
 if(mode!=0)marker(2,v[PASSAT]+v[IMPACTSHIFT],"Impact");
 static const char* files[]={"AirRip","Body","Texture","Wake","Crack","Weight","Punch","Resonance"};
 for(int j=0;j<8;j++){
  if(!audible(v,j))continue;
  fprintf(r," <TRACK\n  NAME \"%s - %s\"\n",j<4?"Whoosh":"Impact",files[j]);
  if(j<4&&!curve.empty()){
   fprintf(r,"  <VOLENV2\n   ACT 1 -1\n   VIS 1 1 1\n   ARM 0\n   VOLTYPE 0\n   DEFSHAPE 0 -1 -1\n");
   for(auto [t,g]:curve)fprintf(r,"   PT %.9f %.9f 0\n",t,g);
   fprintf(r,"  >\n");
  }
  fprintf(r,"  <ITEM\n   POSITION 0\n   LENGTH %.9f\n   LOOP 0\n   FADEIN 1 0 0 1 0 0 0\n   FADEOUT 1 0 0 1 0 0 0\n   NAME \"01 %s\"\n   <SOURCE WAVE\n    FILE \"01_%s.wav\"\n   >\n  >\n >\n",duration,files[j],files[j]);
 }
}
void finish(array<Track,9>&tracks,const Params&v,Accents* extra=nullptr,Guide guide={},const Sample*src=nullptr,const array<Audio,8>*sources=nullptr,unsigned matchedMask=0,double balance=0.,double impulse=-1.,int mode=-1,double movement=1.,const QuickMix* quick=nullptr){
 auto&mix=tracks[8];
 const QuickFlight flight=quick?quick->flight:QuickFlight{};
 bool directPunch=false,clean=false;
 Audio textureSource;int trigger=0;
 double gain=1.,ceiling=min(.87,pow(10.,v[CEILING]/20.));
 for(int j=0;j<8;j++){
  auto&stem=tracks[j];if(stem.empty())continue;
  if(v[at(j,TYPE)]==8&&v[CHARACTER]<100){
   double dry=max(0.,(v[CHARACTER]-50)*.02);
   Track unprocessed;if(dry>0)unprocessed=stem;
   dynamicClean(stem,v[PASSAT]*.01);
   if(dry>0)for(size_t k=0;k<stem.size();k++){
    stem[k].l+=(unprocessed[k].l-stem[k].l)*dry;
    stem[k].r+=(unprocessed[k].r-stem[k].r)*dry;
   }
  }
  if(j==1&&extra&&accentsEnabled(v)){
   passWidth(stem,v);
   if(guide)matchMotion(stem,*guide,v[CENTERED]!=0,sat((100.-v[CHARACTER])*.02));
   if(layered(v)&&sources){double level=pow(10.,v[at(1,VOL)]/20.);for(auto&f:stem)scale(f,level);
    const bool stored=quick&&quick->strike[1];
    const auto& hitSrc=stored?quick->strike:*sources;
    unsigned hitMask=stored?quick->mask:matchedMask;
    Track punch;
    if(mode!=1&&impulse>0&&(matchedMask&64u)&&audible(v,6)&&!v[at(6,LOCK)]&&
       (*sources)[6]&&(*sources)[6]!=(*sources)[1])
     punch=naturalPunch(*(*sources)[6],v,int(stem.size()));
    // The wind's rate excursion must not change which hit passes the
    // low-frequency check. Analyse the same frozen strike as Impact-only.
    const bool automatic=quick&&(mode==1||mode==2)&&impulse>0&&!(matchedMask&0xf0u);
    bool rebuilt=false;
    if(mode==1||(mode==2&&impulse>0)){
     auto strike=motionStrike(hitSrc,v,hitMask,int(stem.size()),impulse,automatic||mode==1);
     if(mode==1||automatic){
      int contact=clamp(int(strike.size()*(v[PASSAT]+v[IMPACTSHIFT])*.01),0,int(strike.size())-1);
      double size=sat(v[MASS]*.01);
      shapeImpact(strike,contact,impulse,size);
      rebuilt=automatic&&impact_body::process(strike,contact,impulse,size,v[SPEEDP]*.01);
      if(rebuilt&&hitSrc[1]&&audible(v,6)){
       textureSource=hitSrc[1];trigger=contact;
      }
      if(!rebuilt&&mode==2)
       strike=motionStrike(hitSrc,v,hitMask,int(stem.size()),impulse,false);
     }
     double energy=maxEnergy(strike);
     if(energy>1.e-14){
      if(punch.empty())punch=std::move(strike);
      else{
       double blend=.24*sqrt(maxEnergy(punch)/energy);
       for(size_t i=0;i<punch.size();i++){
        punch[i].l+=strike[i].l*blend;punch[i].r+=strike[i].r*blend;
       }
      }
     }
    }
    // Blend from the stable source attack as Motion leaves zero.
    double mixMotion=sat(movement*2.);
    mixMotion*=mixMotion*(3.-2.*mixMotion);
    if(!rebuilt&&mode==2&&mixMotion<1.&&!punch.empty()){
     auto dryHit=motionStrike(hitSrc,v,hitMask,int(stem.size()),impulse,true);
     double e=maxEnergy(dryHit);
     if(e>1.e-14){
      double match=sqrt(maxEnergy(punch)/e);
      for(size_t i=0;i<punch.size();i++){
       punch[i].l=punch[i].l*mixMotion+dryHit[i].l*match*(1.-mixMotion);
       punch[i].r=punch[i].r*mixMotion+dryHit[i].r*match*(1.-mixMotion);
      }
     }
    }
    const bool generatedHit=quick&&mode==2&&!(matchedMask&0xf0u)&&!punch.empty();
    bool ignition=false;
    const bool fromRecording=generatedHit&&!rebuilt&&hitSrc[1]&&recordedContact(punch,*hitSrc[1],v,impulse,&ignition);
    if(generatedHit&&!rebuilt&&!fromRecording)
     defineContact(punch,v,impulse);
    if(mode==0)clean=cleanSweep(stem,*extra,v,*sources,matchedMask,flight);
    if(clean){
     auto strength=[&](Track&x){
      if(movement>=1.)return;
      for(size_t i=0;i<x.size();i++){
       double u=(double(i)/x.size()-v[PASSAT]*.01)*16.;
       double crest=exp(-u*u);
       double mid=.5*(x[i].l+x[i].r);
       double side=.5*(x[i].r-x[i].l)*(.45+.55*movement);
       double g=movement*(1.-.45*(1.-movement)*crest);
       x[i]={(mid-side)*g,(mid+side)*g};
      }
     };
     strength(stem);for(auto&layer:*extra)strength(layer);
     directPunch=true;
    }
    else if(punch.empty()){
     Params fallback=v;
     if(quick&&mode==2)fallback[DUCK]=0;
     independent(stem,*extra,fallback,*sources,matchedMask,impulse,flight);
    }
    else{
     Params motion=v;
     motion[at(6,MUTE)]=1;
     if(quick&&mode==2)motion[DUCK]=0; // transfer ducking to the RPP only
     if(mode==1){
      for(auto&layer:*extra)layer.assign(stem.size(),{});
      fill(stem.begin(),stem.end(),Frame{});
     }else if(generatedHit&&cleanSweep(stem,*extra,v,*sources,matchedMask,flight)){
      // Keep the chosen pure motion take when an auto hit is switched on.
      clean=true;
     }else independent(stem,*extra,motion,*sources,matchedMask&~64u,impulse,flight);
     // Fade in the existing Hybrid motion path progressively. At zero
     // impact the motion output must meet the clean preset continuously.
     double wet=sat(impulse*2.);
     wet=wet*wet*(3.-2.*wet);
     if(!clean&&mode==2&&wet<1.){
      Track dry(stem.size());Accents parts;
      if(cleanSweep(dry,parts,v,*sources,matchedMask,flight)){
       auto blend=[&](Track&x,const Track&y){
        for(size_t i=0;i<x.size();i++){
         x[i].l=x[i].l*wet+y[i].l*(1.-wet);
         x[i].r=x[i].r*wet+y[i].r*(1.-wet);
        }
       };
       blend(stem,dry);
       for(int k=0;k<7;k++)if(layerIds[k]<4)blend((*extra)[k],parts[k]);
      }
     }
     Track wind(stem.size());
     if(audible(v,1))wind=stem;
     for(int k=0;k<7;k++)if(layerIds[k]<4&&audible(v,layerIds[k])){
      auto&layer=(*extra)[k];
      for(size_t i=0;i<layer.size();i++){wind[i].l+=layer[i].l;wind[i].r+=layer[i].r;}
     }
     double localRatio=0.;
     if(fromRecording&&v[PAN]>0.){
      int center=clamp(int(wind.size()*(v[PASSAT]+v[IMPACTSHIFT])*.01),0,int(wind.size())-1);
      localRatio=placeContact(punch,wind,center,mixMotion);
     }
     // Only the sustained automatic contact gets the extra 3 dB. Keep
     // externally chosen strikes and isolated contact recordings at user gain.
     const double punchDb=v[at(6,VOL)]+(ignition?3.:0.);
     double e=maxEnergy(wind);
     double target=(e>1.e-10?e:.01)*pow(10.,(2.2+punchDb)/10.);
     if(mode==1)target=(.018+.058*impulse)*pow(min(1.,impulse*2.),2.);
     if(mode==2){
      // Keep independent gain controls ahead of shared peak protection.
      target=target*mixMotion+(.018+.058*impulse)*(1.-mixMotion)*pow(min(1.,impulse*2.),2.);
      for(auto&f:stem)scale(f,movement);
      for(int k=0;k<7;k++){
       double level=layerIds[k]<4?movement:mixMotion*min(1.,impulse*2.);
       if(level!=1.)for(auto&f:(*extra)[k])scale(f,level);
      }
     }
     double g=min(64.,sqrt(target/max(1.e-16,maxEnergy(punch))));
     // A late contact can dominate the receding pass. Limit the extra
     // contrast to 8 dB plus the user's Punch gain, trimming at most 3.5 dB.
     if(localRatio>0.){
      double localGain=sqrt(localRatio)*pow(10.,(8.+punchDb)/20.);
      g+=mixMotion*(clamp(localGain,.67*g,g)-g);
     }
     for(auto&f:punch)scale(f,g);
     (*extra)[1]=std::move(punch);
     directPunch=true;
    }
    // Mirror the flight buses before summing, keeping the hit placement,
    // timbre, playback order and the alignment of all stems intact.
    if(flight.direction==1){
     auto mirror=[](Track& x){for(auto& f:x)swap(f.l,f.r);};
     mirror(stem);
     for(int k=0;k<7;k++)if(layerIds[k]<4)mirror((*extra)[k]);
    }
   }
   else makeAccents(stem,*extra,v[PASSAT]*.01,sat((100.-v[CHARACTER])*.02),src,&v);
   if(layered(v)&&sources&&!v[FXOFF]&&(v[DLYMIX]||v[BASS]||v[TREBLE]||v[TREMDEPTH])){
    auto postLane=[&](Track&x){
     PostChannel fx;if(v[DLYMIX]>0)fx.ring.resize(16804);
     double lo=pow(10.,v[BASS]/20)-1,hi=pow(10.,v[TREBLE]/20)-1;
     for(int i=0;i<int(x.size());i++){
      double delay=clamp(v[DLYTIME]+v[MODULATION]*modWave(v,0,i/48000.,false),1.,340.)*48.;
      double trem=1-v[TREMDEPTH]*.005*(1-cos(tau*v[TREMRATE]*i/48000.));
      x[i]=fx.process(x[i],v,i,48000.,delay,trem,lo,hi);
      if(v[DLYMIX]||v[BASS]||v[TREBLE])scale(x[i],sat((x.size()-1-i)/192.));
     }
    };
    if(audible(v,1))postLane(stem);
    for(auto& x:*extra)postLane(x);
   }
   for(auto&layer:*extra){
    if(layer.empty())continue;
    if(!layered(v))gain=min(gain,gainFor(layer,ceiling));
    for(size_t i=0;i<mix.size();i++){mix[i].l+=layer[i].l;mix[i].r+=layer[i].r;}
   }
  }
  if(j==1&&extra&&!audible(v,1))continue;
  if(!layered(v))gain=min(gain,gainFor(stem,ceiling));
  for(size_t i=0;i<mix.size();i++){mix[i].l+=stem[i].l;mix[i].r+=stem[i].r;}
 }
 // Apply quick balance to the mix and every stem before linked limiting.
 if(balance!=0.){
  double l=cos(max(0.,balance)*tau*.25),r=cos(max(0.,-balance)*tau*.25);
  auto pan=[&](Track& x){for(auto& f:x){f.l*=l;f.r*=r;}};
  for(auto& x:tracks)pan(x);
  if(extra)for(auto& x:*extra)pan(x);
 }
 // Linked peak reduction leaves the sum of the exported stems intact.
 if(extra&&layered(v)&&!tracks[1].empty()){
  if(!directPunch&&!v[FXOFF]&&(v[DRIVEAMT]||v[COMPAMT])){
   double env=0,drive=pow(10.,v[DRIVEAMT]/20.);
   for(size_t i=0;i<mix.size();i++){
    double pk=max(abs(mix[i].l),abs(mix[i].r));
    double g=drive>1&&pk>1.e-10?tanh(pk*drive)/pk:1.;
    env=max(pk*g,env*.9997);
    if(env>.125)g*=pow(.125/env,v[COMPAMT]*.008);
    scale(mix[i],g);scale(tracks[1][i],g);
    for(auto& x:*extra)scale(x[i],g);
   }
  }
  // Preserve the fly-by crest through the shared dynamics stage.
  if(!clean&&v[ADAPT]&&!v[SOLO]&&mix.size()>=4096&&!v[at(1,LOCK)]&&!audible(v,4)&&!audible(v,5)&&!audible(v,6)&&!audible(v,7)){
   double strength=sat((1.35-mix.size()/48000.)/.63);
   for(int i=0;i<int(mix.size());i++){
    double t=(i-v[PASSAT]*.01*mix.size())/48000.;
    double peak=exp(-pow((t+.014)/.028,2));
    double flanks=exp(-pow(t/.107,2));
    double gain=exp(.11512925*(strength*(3.95*peak-1.15*flanks)+(1.-strength)*1.2*peak));
    scale(mix[i],gain);scale(tracks[1][i],gain);
    for(auto&x:*extra)if(!x.empty())scale(x[i],gain);
   }
  }
  // Suppress late re-attacks without retriggering or lifting quiet gaps.
  if(!clean&&v[ADAPT]&&!v[SOLO]&&!v[at(1,LOCK)]&&mix.size()>=4096&&
     !audible(v,4)&&!audible(v,5)&&!audible(v,6)&&!audible(v,7)){
   const int n=int(mix.size()),hit=clamp(int(v[PASSAT]*.01*n),0,n-1);
   vector<double> level(n),gainCurve(n,1.);
   auto smooth=[](vector<double>&x,double ms){
    double a=1.-exp(-1./(48.*ms)),z=x.front();
    for(auto&f:x){z+=a*(f-z);f=z;}
    for(auto it=x.rbegin();it!=x.rend();++it){z+=a*(*it-z);*it=z;}
   };
   for(int i=0;i<n;i++)level[i]=mix[i].l*mix[i].l+mix[i].r*mix[i].r;
   auto trend=level;
   smooth(trend,26.);
   smooth(level,4.);
   double peak=0;
   for(int i=max(0,hit-3000);i<min(n,hit+2500);i++)peak=max(peak,level[i]);
   if(peak>1.e-16){
    for(int i=0;i<n;i++){
     double t=(i-hit)/48000.;
     double f=peak*.001;double strengthShort=sat((1.35-n/48000.)/.63);
     double relief=clamp(pow((trend[i]+f)/(level[i]+f),.37-.19*strengthShort),.64,1.22);
     gainCurve[i]=1.+(relief-1.)*(1.-.78*exp(-pow(t/.032,2)))*sat(trend[i]/f);
     if(i<hit)continue;
     double bound=peak*exp(-max(0.,t-.018)/(.034+.009*sat(n/64000.)));
     gainCurve[i]=min(gainCurve[i],clamp(sqrt(bound/(level[i]+1.e-16)),.30,1.18));
    }
    smooth(gainCurve,4.5);
    for(int i=0;i<n;i++){
     scale(mix[i],gainCurve[i]);scale(tracks[1][i],gainCurve[i]);
     for(auto&x:*extra)if(!x.empty())scale(x[i],gainCurve[i]);
    }
   }
  }
  // Compensate post-dynamics flutter in the air band only. Zero-phase
  // analysis and shared gain keep L/R and the exported stems coherent.
  if(!clean&&v[ADAPT]&&!v[SOLO]&&mix.size()>=4096&&!v[at(1,LOCK)]&&
     !audible(v,4)&&!audible(v,5)&&!audible(v,6)&&!audible(v,7)){
   auto high=[](const Track&x){
    auto z=x;
    for(int k=0;k<3;k++){
     auto low=bandBase(z,2650.);
     for(size_t i=0;i<z.size();i++){
      z[i].l-=low[i].l;z[i].r-=low[i].r;
     }
    }
    return z;
   };
   auto filter=[](vector<double>&x,double ms){
    double a=1.-exp(-1./(48.*ms)),z=x.front();
    for(double&y:x){z+=a*(y-z);y=z;}
    for(auto it=x.rbegin();it!=x.rend();++it){z+=a*(*it-z);*it=z;}
   };
   auto band=high(mix);int n=int(mix.size());
   vector<double> path(n),avg(n);
   double mx=0;
   for(int i=0;i<n;i++){
    path[i]=avg[i]=band[i].l*band[i].l+band[i].r*band[i].r;mx=max(mx,path[i]);
   }
   filter(path,2.1);filter(avg,11.);
   double floor=max(1.e-15,mx*.000025);
   for(int i=0;i<n;i++){
    double g=pow((avg[i]+floor)/(path[i]+floor),.57);
    path[i]=(clamp(g,.52,1.53)-1.)*sat(avg[i]/floor);
   }
   filter(path,1.1);
   auto adjust=[&](Track&x){
    if(x.empty())return;
    auto h=high(x);
    for(int i=0;i<n;i++){
     double g=path[i]*sat(min(i,n-1-i)/360.);
     x[i].l+=h[i].l*g;x[i].r+=h[i].r*g;
    }
   };
   // Apply the same linear correction to the audible mix and its parts.
   if(audible(v,1))adjust(tracks[1]);
   for(int k=0;k<7;k++)if(audible(v,layerIds[k]))adjust((*extra)[k]);
   for(int i=0;i<n;i++){
    double g=path[i]*sat(min(i,n-1-i)/360.);
    mix[i].l+=band[i].l*g;mix[i].r+=band[i].r*g;
   }
  }
  Track key(mix.size());
  auto addKey=[&](const Track&x){
   for(size_t i=0;i<x.size();i++)
    key[i].l=max({key[i].l,abs(x[i].l),abs(x[i].r)});
  };
  addKey(mix);if(audible(v,1))addKey(tracks[1]);
  for(auto&x:*extra)addKey(x);
  // One stereo-linked envelope for the mix and every stem. Bound the
  // makeup gain so gaps, ambience and tails stay quiet.
  bool dense=sources&&v[ADAPT]&&!v[SOLO]&&v[FORCE]>0&&
   ((audible(v,5)&&!v[at(5,LOCK)]&&(*sources)[5]&&((*sources)[5]==(*sources)[1]||(matchedMask&32u)))||
    (audible(v,6)&&!v[at(6,LOCK)]&&(*sources)[6]&&((*sources)[6]==(*sources)[1]||(matchedMask&64u))));
  double drive=dense?sat(v[FORCE]*.02):0.;
  double threshold=max(peakOf(key)*(.60-.32*drive),ceiling*(.68-.31*drive));
  Track controlled=key;control(controlled,132,120,threshold);
  for(size_t i=0;i<key.size();i++){
   double t=(double(i)-v[PASSAT]*.01*key.size())/48000.;
   double g=(1.55+1.10*drive)*(key[i].l<1.e-12?1.:clamp(controlled[i].l/key[i].l,0.,1.));
   if(audible(v,1)&&audible(v,6)&&key.size()&&abs(v[IMPACTSHIFT])<.01)g*=.91+.09*exp(-t*t/.00055);
   if(directPunch)g=1.; // Static linked peak and loudness bounds below.
   scale(mix[i],g);scale(tracks[1][i],g);
   for(auto&x:*extra)if(!x.empty())scale(x[i],g);
  }
  if(audible(v,1))gain=min(gain,gainFor(tracks[1],ceiling));
  for(auto&x:*extra)gain=min(gain,gainFor(x,ceiling));
 }
 if(quick&&mode==2&&extra){
  // Preserve relative levels even when two loud buses cancel in the mix.
  for(bool hits:{false,true}){
   auto bus=soloBus(tracks[1],*extra,v,hits);
   gain=min(gain,ceiling/max(1.e-10,peakOf(bus)));
  }
 }
 gain=min(gain,gainFor(mix,ceiling));
 if(extra)for(auto&layer:*extra)for(auto&f:layer)scale(f,gain);
 for(auto&track:tracks)for(auto&f:track)scale(f,gain);
 // Keep the flight bus at its protected level when adding the release.
 if(textureSource&&extra)
  impact_burst::render(mix,(*extra)[1],*textureSource,trigger,impulse,v[SPEEDP]*.01,
                       sat(v[MASS]*.01),exp2(v[at(1,KEY)]/12.),balance,ceiling);
}
}

