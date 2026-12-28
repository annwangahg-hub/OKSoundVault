#pragma once
#include <deque>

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
vector<double> smooth(const vector<double>&x,int r){
 int n=int(x.size());
 vector<double> y(n);
 double sum=0;Bin z=0,step=polar(1.,-tau/(2*r));
 for(int i=-r;i<n;i++){
  if(i>r){double old=x[i-r-1];sum-=old;z+=old;}
  z*=step;
  if(i+r<n){double next=x[i+r];sum+=next;z-=next;}
  if(i>=0)y[i]=max(0.,(sum+z.real())/(2*r));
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
 double bound=pow(10.,(-14.45+.691)/10.);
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
using Accents=array<Track,3>;
bool accentsEnabled(const Params&v){
 return v[at(1,TYPE)]==8 && !v[at(1,MUTE)] && (!v[SOLO]||v[SOLO]==2) && v[CHARACTER]<100;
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
void makeAccents(Track&body,Accents&out,double pass,double wet){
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
void finish(array<Track,9>&tracks,const Params&v,Accents* extra=nullptr,Guide guide={}){
 auto&mix=tracks[8];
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
   makeAccents(stem,*extra,v[PASSAT]*.01,sat((100.-v[CHARACTER])*.02));
   for(auto&layer:*extra){
    gain=min(gain,gainFor(layer,ceiling));
    for(size_t i=0;i<mix.size();i++){mix[i].l+=layer[i].l;mix[i].r+=layer[i].r;}
   }
  }
  gain=min(gain,gainFor(stem,ceiling));
  for(size_t i=0;i<mix.size();i++){mix[i].l+=stem[i].l;mix[i].r+=stem[i].r;}
 }
 gain=min(gain,gainFor(mix,ceiling));
 if(extra)for(auto&layer:*extra)for(auto&f:layer)scale(f,gain);
 for(auto&track:tracks)for(auto&f:track)scale(f,gain);
}
}
