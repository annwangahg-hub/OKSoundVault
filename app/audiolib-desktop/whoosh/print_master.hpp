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
void finish(array<Track,9>&tracks,const Params&v){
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
  gain=min(gain,gainFor(stem,ceiling));
  for(size_t i=0;i<mix.size();i++){mix[i].l+=stem[i].l;mix[i].r+=stem[i].r;}
 }
 gain=min(gain,gainFor(mix,ceiling));
 for(auto&track:tracks)for(auto&f:track)scale(f,gain);
}
}
