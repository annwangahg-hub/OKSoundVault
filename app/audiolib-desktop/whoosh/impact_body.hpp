#pragma once
// Included in whoosh_print after motionStrike, before the linked stem master.
// All internal time/frequency values are seconds/Hz in the 48 kHz render domain.
namespace impact_body {
constexpr double rate=48000.;
inline double ramp(double a,double b,double t){
 double f=sat((t-a)/(b-a));return f*f*(3.-2.*f);
}
inline double dbgain(double d){return exp(d*.11512925464970229);}
inline double level(const Track& x,int a,int b){
 a=max(0,a);b=min(int(x.size()),b);
 double p=0;for(int i=a;i<b;i++)p+=x[i].l*x[i].l+x[i].r*x[i].r;
 return sqrt(p/(2.*max(1,b-a)));
}
inline vector<double> follower(const Track& x,int r){
 vector<double> e(x.size());
 for(size_t i=0;i<x.size();i++)e[i]=.5*(x[i].l*x[i].l+x[i].r*x[i].r);
 e=smooth(e,r);
 for(double& a:e)a=sqrt(max(0.,a));
 return e;
}
// Fixed, event-wide spectral cuts. A moving whistle must not gate an attack.
// Analyse successive overlapping windows. Only a frequency which is strong
// both locally and repeatedly in the decay is eligible for a narrow cut.
inline void deRing(Track& x,int p){
 constexpr int N=8192,hop=1536,lo=19,hi=1270;
 const int n=int(x.size()),end=min(n,p+21200);
 vector<Bin> z(N);
 vector<double> strength(hi),count(hi);
 double peak=0;
 for(int i=p;i<end;i++)peak=max(peak,x[i].l*x[i].l+x[i].r*x[i].r);
 if(peak<=1.e-14)return;
 int frames=0;
 for(int i=p+240;i+N<=end;i+=hop){
  double mass=0.;
  for(int k=0;k<N;k++){
   auto f=x[i+k];z[k]=Bin(f.l,f.r)*(.5-.5*cos(tau*k/N));mass+=norm(z[k]);
  }
  if(mass<N*peak*1.e-6)continue;
  pass_detail::fft(z,false);++frames;
  vector<double> power(hi+30),strongest(hi);
  for(int j=1;j<hi+30;j++)power[j]=norm(z[j])+norm(z[N-j]);
  for(int j=lo;j<hi;j++){
   int r=j<80?9:22;
   if(power[j]<power[j-1]||power[j]<power[j+1])continue;
   double bed=0;for(int k=3;k<=r;k++)bed+=power[j-k]+power[j+k];
   double ratio=power[j]*(2*r-4)/(bed+mass*1.e-6);
   if(ratio<5.)continue;
   for(int k=max(lo,j-1);k<=min(hi-1,j+1);k++)
    strongest[k]=max(strongest[k],ratio);
  }
  for(int j=lo;j<hi;j++)if(strongest[j]>0.){
   strength[j]+=log(strongest[j]);count[j]+=1.;
  }
 }
 if(frames<2)return;
 int m=1;while(m<n+N)m*=2;
 vector<double> cut(m/2+1,1.);
 bool any=false;
 for(int j=lo;j<hi;j++){
  double hits=count[j];
  if(hits<max(2.,frames*.41))continue;
  double g=clamp(sqrt(3./exp(strength[j]/hits)),.09,1.);
  double center=j*(double(m)/N),width=(j<100?2.4:4.1)*m/N;
  for(int k=int(center-width);k<=int(center+width);k++){
   double w=.5+.5*cos(.5*tau*(k-center)/width);
   cut[k]=min(cut[k],1.-(1.-g)*w);any=true;
  }
 }
 if(!any)return;
 z.assign(m,Bin{});
 for(int i=0;i<n;i++)z[i]=Bin(x[i].l,x[i].r);
 pass_detail::fft(z,false);
 for(int k=1;k<m/2;k++){z[k]*=cut[k];z[m-k]*=cut[k];}
 pass_detail::fft(z,true);
 for(int i=0;i<n;i++){
  double g=.53+.47*ramp(.002,.025,(i-p)/rate);
  x[i].l+=g*(z[i].real()-x[i].l);x[i].r+=g*(z[i].imag()-x[i].r);
 }
}
// Two-pole Butterworth in each direction. Complementary differences realign
// at the contact and do not move the original stereo transient.
inline Track lowpass(Track x,double f){
 double k=tan(.5*tau*f/rate),q0=1./(1.+sqrt(2.)*k+k*k),b=k*k*q0;
 double a1=2.*(k*k-1.)*q0,a2=(1.-sqrt(2.)*k+k*k)*q0;
 for(int dir:{1,-1}){
  Frame z{},w{};
  auto filter=[&](double& value,double& u,double& v){
   double d=b*value,y=d+u;u=2*d-a1*y+v;v=d-a2*y;value=y;
  };
  for(int j=dir==1?0:int(x.size())-1;j>=0&&j<int(x.size());j+=dir){
   filter(x[j].l,z.l,w.l);filter(x[j].r,z.r,w.r);
  }
 }
 return x;
}
inline Track diff(Track x,const Track& y){
 for(size_t i=0;i<x.size();i++){x[i].l-=y[i].l;x[i].r-=y[i].r;}
 return x;
}
// Only a parallel copy is transposed. exact() compensates latency. Silence
// on both sides lets the pitch shifter settle without leaking pre-echo.
inline Track lower(const Track& x,int p){
 const int n=int(x.size()),pad=7200,k=n+2*pad;
 vector<float> in(k),out(k);
 double ll=0,rr=0,lr=0;
 for(int j=p;j<min(p+7200,n);j++){
  ll+=x[j].l*x[j].l;rr+=x[j].r*x[j].r;lr+=x[j].l*x[j].r;
 }
 Track y(n);if(ll+rr<1.e-12)return y;
 for(int j=0;j<n;j++)in[j+pad]=float(lr<0?(ll>=rr?x[j].l:x[j].r):.5*(x[j].l+x[j].r));
 signalsmith::stretch::SignalsmithStretch<float> sh(23);
 sh.presetDefault(1,48000);sh.setTransposeSemitones(-12.f);
 float *src=in.data(),*dst=out.data();
 if(sh.exact(&src,k,&dst,k))
  for(int i=0;i<n;i++)y[i]={out[i+pad],out[i+pad]};
 return diff(lowpass(y,155.),lowpass(y,42.));
}
inline double link(double s,double t,double mid){
 double a=s+t;
 return (.5*a)+(s-.5*a)*mid;
}
inline double normGain(double goal,double have,double maxGain,double floor){
 return min(maxGain,goal/sqrt(have*have+floor*floor));
}
// Calibrated pressure envelope. No sample data or separate kick track.
// The bump ends before the tail. No looping, fixed-note sustain or re-trigger.
inline double fall(double t){
 return dbgain(-10.*min(t,.2)-25.*max(0.,t-.10)-4.5*ramp(.18,.39,t)-17.*max(0.,t-.89));
}
inline bool process(Track& strike,int hit,double amount,double size,double speed){
 const int length=int(strike.size()),start=max(0,hit-1440),stop=min(length,hit+76000);
 if(amount<=0||hit<0||length-hit<2400)return false;
 const int n=stop-start,p=hit-start;
 Track x(strike.begin()+start,strike.begin()+stop);
 double ref=level(x,p,p+6000);
 if(!(ref>1.e-6))return false;
 // Measure the sustained portion, excluding a brief excursion on the attack.
 auto support=lowpass(diff(x,lowpass(x,53.)),110.);
 double ratio=(.72*level(support,p+1536,p+6240)+.28*level(support,p,p+6000))/ref;
 // Keep a naturally bass-rich strike, including its release, unmodified.
 if(ratio>=.415)return false;
 const double original=ramp(.357,.415,ratio);
 double missing=1.-.58*ramp(.21,.40,ratio);
 deRing(x,p);
 auto low=diff(lowpass(x,109.),lowpass(x,34.));
 auto core=lowpass(x,370.),floorBand=lowpass(x,116.);
 auto body=diff(core,floorBand),detail=diff(x,core);
 // Separate narrow upper-mid resonances from the initial air and low detail.
 auto top=diff(detail,lowpass(detail,4200.)),mid=lowpass(detail,1090.);
 auto presence=diff(diff(detail,top),mid);
 auto down=lower(body,p);
 auto fast=follower(top,96),slow=follower(top,864);
 auto midFast=follower(mid,240),midSlow=follower(mid,1344);
 auto bEnv=follower(body,1600),dEnv=follower(down,1700),lEnv=follower(low,1824);
 double base=level(body,p,p+7200),bass=level(low,p,p+7200);
 double shifted=level(down,p,p+7200),edge=level(top,p,p+2100),grain=level(mid,p,p+3600);
 // Use the source spectral tilt to vary the support between recordings.
 double color=clamp(log2((grain+.08*ref)/(base+.08*ref)),-1.5,1.5);
 double pitch=exp2((.55-size)*.62+.080*color);
 double rateScale=sqrt(clamp(speed,.5,2.))*exp2((.55-size)*.8);
 double hard=.68+.64*amount;
 double ph=0.;
 double polarity=1.;
 double crest=0;
 for(int i=p;i<min(n,p+1100);i++){
  double d=x[i].l+x[i].r;
  if(abs(d)>crest){crest=abs(d);polarity=d>=0?1.:-1.;}
 }
 Track y(length);
 for(int i=max(0,p-432);i<n;i++){
  double t=(i-p)/rate,u=max(t,0.)*rateScale;
  double gate=ramp(-.0004,.0032,t)*ramp(0.,.012,(n-1-i)/rate)*ramp(0.,.001,(start+i)/rate);
  if(gate<=0.)continue;
  double hf=clamp((fast[i]-slow[i])/(slow[i]+ref*.012),0.,1.);
  double mf=clamp((midFast[i]-midSlow[i])/(midSlow[i]+ref*.025),0.,1.);
  double texture=normGain(.19*ref,.21*grain+.79*midFast[i],1.8,ref*.014);
  double air=normGain(.105*ref,.25*edge+.75*fast[i],1.4,ref*.008);
  double gleam=air*(.65+.38*hf)*(hard*exp(-u/.010)+.16*exp(-u/.050));
  double wood=texture*(.8+.44*mf)*(hard*exp(-u/.021)+.22*exp(-u/.073));
  double b=normGain(.65*ref,.26*base+.74*bEnv[i],4.,.035*ref)*exp(-u/.111)*ramp(.014,.029,t);
  double d=normGain(.36*ref,.15*shifted+.85*dEnv[i],5.,.026*ref)*exp(-u/.165)*ramp(.009,.049,t);
  double b0=normGain(.60*ref,.20*bass+.8*lEnv[i],3.,.035*ref)*exp(-u/.21)*ramp(0.,.039,t);
  // Glide into a broad low-pressure wave. Leave upper transients to the source.
  double hz=42.+27.*exp(-u/.48)+249.*exp(-u/.019)+1470.*exp(-u/.0021);
  ph+=t<0?0.:tau*pitch*hz/rate;
  double dry=.5*(low[i].l+low[i].r)*b0;
  double fund=sin(ph)+(.22+.185*ramp(.023,.066,u))*exp(-u/.32)*sin(2.*ph-.82)+.11*exp(-u/.05)*sin(3.*ph+.37);
  double pressure=polarity*ref*1.54*hard*(.60+.40*ramp(.010,.022,t))*fall(u)*fund;
  double sub=dry*(1.-.70*missing)+missing*pressure+missing*d*down[i].l;
  auto ch=[&](double m,double a,double b1,double b2){
   return gate*(sub+b*link(b1,b2,.47)+wood*m+gleam*a+.019*exp(-u/.008)*(presence[i].l+presence[i].r));
  };
  y[start+i]={ch(link(mid[i].l,mid[i].r,.35),link(top[i].l,top[i].r,.44),body[i].l,body[i].r),
              ch(link(mid[i].r,mid[i].l,.35),link(top[i].r,top[i].l,.44),body[i].r,body[i].l)};
 }
 // Smooth low-frequency cancellations between the native and translated
 // bands. The first transient stays intact. Bound the adjustment in both directions.
 auto env=follower(y,1872);
 double reference=level(y,hit+960,hit+4200);
 if(reference>1.e-7){
  for(int i=hit;i<stop;i++){
   double t=(i-hit)/rate,u=t*rateScale;
   double wanted=reference*fall(u)*dbgain(.38-1.25*ramp(.056,.168,u));
   double tilt=clamp(wanted/max(env[i],1.e-10),.60,1.36);
   scale(y[i],1.+.88*ramp(.023,.069,t)*(tilt-1.));
  }
 }
 // Linked look-ahead gain reduction only on brief summation peaks.
 // Work on a short centred window so the crest does not hard-clip.
 if(reference>1.e-7){
  const int radius=345;
  vector<double> reduction(n);
  deque<int> peaks;
  auto peak=[&](int j){auto f=y[start+j];return max(abs(f.l),abs(f.r));};
  for(int j=0;j<n+radius;j++){
   if(j<n){
    while(!peaks.empty()&&peak(peaks.back())<=peak(j))peaks.pop_back();
    peaks.push_back(j);
   }
   while(!peaks.empty()&&peaks.front()<j-2*radius)peaks.pop_front();
   if(j>=radius&&!peaks.empty()){
    double r=peak(peaks.front())/(1.70*reference);
    reduction[j-radius]=1.-1./max(1.,r);
   }
  }
  reduction=smooth(reduction,300);
  for(int i=0;i<n;i++)scale(y[start+i],1.-.94*reduction[i]);
 }
 if(original>0.)for(int i=0;i<length;i++){
  y[i].l+=original*(strike[i].l-y[i].l);
  y[i].r+=original*(strike[i].r-y[i].r);
 }
 if(maxEnergy(y)<1.e-14)return false;
 strike.swap(y);
 return true;
}
} // namespace impact_body
