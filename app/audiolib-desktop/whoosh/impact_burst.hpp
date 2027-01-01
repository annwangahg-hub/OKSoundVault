#pragma once
// Included in whoosh_print. A parallel, source-derived release for Quick
// Impact. Analysis stays locked to the hit recording, never the flight.
namespace impact_burst {
using impact_body::level;
using impact_body::dbgain;
using Coords=pair<double,double>;
constexpr int textureSize=65536, bandSize=32768, pre=960;
constexpr double hz=48000.;
inline double fade(double t,double a,double b){
 return .5-.5*cos(.5*tau*sat((t-a)/(b-a)));
}
struct Shape{
 vector<Coords> knots;
 double operator()(double ms) const{
  for(size_t k=1;k<knots.size();k++){
   auto a=knots[k-1],b=knots[k];
   if(ms<=b.first){
    double r=sat((ms-a.first)/(b.first-a.first));
    return a.second+(b.second-a.second)*r*r*(3-2*r);
   }
  }
  return knots.back().second;
 }
};
// Score sustained detail across successive 10 ms intervals. A brief
// isolated click or a silence at the start must not be stretched into air.
inline pair<int,int> regions(const Sample& src){
 int hop=max(1,src.hz/100),n=int(src.v.size())/hop;
 if(n<12||src.hz<8000)return {-1,-1};
 vector<double> score(n+1);
 double lp[2]={},f=1-exp(-tau*310./src.hz);
 for(int j=0;j<n;j++){
  double energy=0.,detail=0.;
  for(int i=j*hop;i<(j+1)*hop;i++){
   for(int c=0;c<(src.side.empty()?1:2);c++){
    double d=c?src.side[i]:src.v[i];lp[c]+=f*(d-lp[c]);
    energy+=d*d;detail+=(d-lp[c])*(d-lp[c]);
   }
  }
  score[j+1]=score[j]+sqrt(sqrt((energy/hop)*(detail/hop)));
 }
 int width=min(n,34),p=-1,q=-1;
 double peak=1.e-6,second=0.;
 for(int j=0;j+width<=n;j++){
  double e=(score[j+width]-score[j])/width;
  if(e>peak){peak=e;p=j;}
 }
 if(p<0)return {-1,-1};
 for(int j=0;j+width<=n;j++){
  if(abs(p-j)<width)continue;
  double e=(score[j+width]-score[j])/width;
  if(e>second&&e>.23*peak){second=e;q=j;}
 }
 return {p*hop,q<0?-1:q*hop};
}
inline vector<double> mean(const vector<double>& v,int radius){
 vector<double> b(v.size()+1),r(v.size());
 for(size_t i=0;i<v.size();i++)b[i+1]=b[i]+v[i];
 for(int i=0;i<int(v.size());i++){
  int l=max(0,i-radius),h=min(int(v.size()),i+radius+1);
  r[i]=max(0.,(b[h]-b[l])/(h-l));
 }
 return r;
}
// Estimate the broad recording colour from robust spectral density, before
// levelling any of the five bands. Short whistles and strongly resonant
// bins do not get a vote proportional to their amplitude.
struct Colour {
 array<double,5> density{};
 double weight=0.;
 void observe(const vector<double>& power){
  constexpr double edges[]={195.,520.,1480.,3400.,7050.,15750.};
  array<double,5> profile{};
  double peak=0.;
  for(int i=0;i<5;++i){
   int first=int(edges[i]*textureSize/hz),last=int(edges[i+1]*textureSize/hz);
   vector<double> v(power.begin()+first,power.begin()+last);
   auto med=v.begin()+v.size()/2;
   nth_element(v.begin(),med,v.end());
   // Equal energy per octave is neutral. Correct for the density of bins.
   profile[i]=(*med)*sqrt(edges[i]*edges[i+1]);
   peak=max(peak,profile[i]);
  }
  if(peak<1.e-14)return;
  for(int i=0;i<5;++i)density[i]+=profile[i]/peak;
  weight+=1.;
 }
 array<double,5> gains(double rattle) const{
  array<double,5> gain{};
  if(weight==0.)return gain;
  double center=0.;
  constexpr double importance[]={.23,.25,.22,.18,.12};
  for(int i=0;i<5;++i){
   gain[i]=10.*log10(max(.001,density[i]/weight));
   center+=gain[i]*importance[i];
  }
  for(int i=0;i<5;++i){
   double db=.62*(gain[i]-center);
   // Preserve the low-mid body, and avoid a brittle 2-5 kHz edge.
   gain[i]=clamp(db,-5.,(i==2||i==3)?2.25:4.25);
  }
  gain[1]-=1.25*rattle;
  gain[3]-=1.75*rattle;
  gain[4]-=2.5*rattle;
  return gain;
 }
};

// Preserve FFT phase. Reduce narrow peaks against a local median and
// flatten only the reliable portion of the spectral floor. Never fill gaps.
inline bool disperse(vector<Bin>& z,Colour& colour){
 int m=int(z.size())/2;pass_detail::fft(z,false);
 vector<double> p(m+1);
 for(int k=0;k<=m;k++)p[k]=norm(z[k]);
 auto local=mean(p,2);
 double top=*max_element(local.begin()+200,local.begin()+min(m,20000));
 if(top<1.e-10)return false;
 int usable=0;
 for(int j=0;j<=m;j+=4){
  array<double,23> nearby{};
  for(int t=-11;t<=11;t++)nearby[t+11]=local[clamp(j+4*t,0,m)];
  nth_element(nearby.begin(),nearby.begin()+11,nearby.end());
  double floor=nearby[11];
  if(j>=300&&j<18000&&floor>top*1.e-6)++usable;
  for(int k=j;k<min(j+4,m+1);k++){
   double f=min(1.,1.3*sqrt(floor/(local[k]+1.e-24)));
   p[k]*=pow(f,2.5);
   z[k]*=pow(f,1.25);
  }
 }
 if(usable<40)return false;
 colour.observe(local);
 auto bed=mean(p,182);
 for(int k=1;k<m;k++){
  double roll=fade(double(k)*hz/(2*m),17100,14100);
  // Retain more broad spectral detail inside each band, with the original
  // narrow-bin attenuation still in place and a bounded change of slope.
  double floor=max(bed[k],top*1.e-6);
  double contour=pow(clamp(floor/(top*.001),.025,40.),.125);
  z[k]*=roll*pow(floor,-.425)*contour;
  z[2*m-k]=conj(z[k]);
 }
 z[0]=z[m]=0.;
 pass_detail::fft(z,true);
 return true;
}
// Slice positions are in the recording's timebase. Playback curves, spectral
// analysis and envelopes operate at the actual 48 kHz rendering rate.
inline bool accumulate(Track& out,const Sample& src,int start,int lane,double transpose,Colour& colour){
 if(start<0)return false;
 int n=int(src.v.size());
 double step=src.hz/hz*transpose;
 vector<Bin> a(textureSize),b(textureSize);
 const bool stereo=!src.side.empty();
 for(int j=0;j<textureSize;j++){
  double pos=start+(j-7680)*step,side=0;
  double mid=sampleAt(src,pos,step,0,n,&side);
  double f=fade(j,0,5400)*fade(j,textureSize-1,textureSize-5700);
  a[j]=f*(mid-side);b[j]=f*(mid+side);
 }
 bool left=disperse(a,colour),right=stereo&&disperse(b,colour);
 if(!left&&!right)return false;
 if(!left)a=b;
 if(!right)b=a;
 const double to=lane?.75:.625,from=lane?1.27:1.42,dt=lane?.128:.082;
 auto interp=[](const vector<Bin>& z,double pos){
  int j=int(pos);return z[j].real()+(pos-j)*(z[j+1].real()-z[j].real());
 };
 for(int j=0;j<int(out.size());j++){
  double t=(j-pre)/hz,base=7680.+hz*(t*to-(from-to)*dt*expm1(-t/dt));
  double x=interp(a,base),y=interp(b,base+(lane?511:207));
  if(lane)swap(x,y);
  out[j].l+=x*(lane?.53:.79);out[j].r+=y*(lane?.53:.79);
 }
 return true;
}
// Zero-phase equivalent of a third order Butterworth bandpass processed
// forwards and backwards. Pack both real channels into a single transform.
inline vector<Bin> spectrum(const Track& x){
 vector<Bin> b(bandSize);
 for(size_t j=0;j<x.size();j++)b[j]=Bin(x[j].l,x[j].r);
 pass_detail::fft(b,false);return b;
}
inline Track filter(vector<Bin> z,double low,double high){
 int n=int(z.size());double l=tan(.5*tau*low/hz),h=tan(.5*tau*high/hz);
 z[0]=z[n/2]=0.;
 for(int k=1;k<n/2;k++){
  double t=tan(.5*tau*k/n),x=(t*t-l*h)/(t*(h-l));
  double cube=x*x*x,g=1./(1.+cube*cube);
  z[k]*=g;z[n-k]*=g;
 }
 pass_detail::fft(z,true);
 Track out(31000);for(int i=0;i<int(out.size());i++)out[i]={z[i].real(),z[i].imag()};
 return out;
}
// A rattling spring can re-trigger the release repeatedly. Detect several
// abrupt rises, not a high spectral centroid. Steady air remains untouched.
inline double chatter(const Track& x){
 double last=0.,rises=0.;
 for(int j=pre+48*48;j+480<=pre+48*312;j+=480){
  double p=level(x,j,j+480);
  if(last>1.e-12)rises+=sat((p/last-1.62)/.64);
  last=p;
 }
 return impact_body::ramp(.6,2.4,rises);
}
// Diffuse only the unstable material, before the five release envelopes.
// The phase increments correspond to short delays distributed through
// +/- 39 ms. The conjugate pair keeps both channels phase-linked and the
// input power spectrum intact. No new noise or sample is mixed in.
inline void disperseRattle(vector<Bin>& z,double amount){
 if(amount<=0.)return;
 uint32_t state=4719;
 double phase=0.,step=0.;
 for(int k=1;k<bandSize/2;k++){
  if(k%17==1){
   state=1664525u*state+1013904223u;
   step=(double(state)/2147483648.-1.)*tau*.039*hz/bandSize;
  }
  double hzBin=k*hz/bandSize;
  phase+=step*amount*fade(hzBin,145.,690.);
  Bin c=polar(1.,phase);
  z[k]*=c;z[bandSize-k]*=conj(c);
 }
}
struct Band{double lo,hi,side,tilt;Shape contour;};
inline Track texture(const Sample& src,double transpose){
 Track raw(31000);
 auto pos=regions(src);
 Colour colour;
 bool first=accumulate(raw,src,pos.first,0,transpose,colour);
 bool second=accumulate(raw,src,pos.second,1,transpose,colour);
 if(!first&&!second)return {};
 const Band bands[]={
  {195,520,.32,.8,{{{0,-43},{28,-25},{54,-20},{92,-17.6},{132,-14.9},{195,-17.5},{277,-23.5},{337,-25.5},{390,-33},{450,-57}}}},
  {520,1480,.50,.5,{{{0,-44},{29,-31},{61,-21.9},{93,-16.5},{125,-16.9},{187,-19.4},{260,-25},{340,-29},{400,-39},{464,-58}}}},
  {1480,3400,.78,0.,{{{0,-40},{25,-29},{53,-21},{88,-17.3},{118,-17.7},{157,-19.8},{200,-23},{286,-30},{340,-33},{420,-58}}}},
  {3400,7050,.86,-.5,{{{0,-46},{21,-29},{54,-19},{84,-16.1},{116,-17.4},{149,-21.5},{179,-25},{260,-32.4},{333,-39},{412,-63}}}},
  {7050,15750,.92,-1.,{{{0,-54},{24,-31},{56,-20},{84,-18.2},{112,-19.7},{143,-23.4},{202,-32},{260,-38},{330,-49},{399,-74}}}}
 };
 auto z=spectrum(raw);
 auto detail=filter(z,2500.,14000.);
 double irregular=chatter(detail);
 const auto gains=colour.gains(irregular);
 // A single broad release trend, so individual source bumps cannot trigger
 // a second strike. Measure in the same window for solo and hybrid jobs.
 const double early=level(detail,pre+40*48,pre+130*48);
 const double late=level(detail,pre+150*48,pre+260*48);
 const double trend=clamp(7.*log10((late+1.e-12)/(early+1.e-12)),-2.5,1.75);
 const double tail=(1.-irregular)*trend-3.*irregular;
 disperseRattle(z,irregular);
 int n=int(raw.size());Track layer(n);
 double all=level(raw,0,n);
 if(all<1.e-8)return {};
 for(int band=0;band<5;band++){
  const auto& p=bands[band];
  auto x=filter(z,p.lo,p.hi);
  double m=0,s=0;
  for(auto f:x){double a=f.l+f.r,b=f.l-f.r;m+=a*a;s+=b*b;}
  double width=clamp(.87*p.side*sqrt(m/(s+1.e-20)),.08,2.);
  vector<double> e(n);
  for(int i=0;i<n;i++){
   auto& f=x[i];double mid=.5*(f.l+f.r),side=width*.5*(f.r-f.l);
   f={mid-side,mid+side};e[i]=mid*mid+side*side;
  }
  double rms=level(x,0,n);
  if(rms<.005*all)continue;
  e=mean(mean(e,1650),950);
  for(int i=0;i<n;i++){
   double t=(i-pre)/48.+4.;
   double tone=gains[band]+tail*fade(t,122,278);
   // Keep the early broadband edge in dark, continuous recordings. Reduce
   // only the negative tilt in the attack. Rattles keep their original caps.
   if(band>=2&&tone<0.){
    double onset=fade(t,180,84)*(1.-irregular);
    tone+=onset*min(-tone,band==2?1.25:3.25);
   }
   double k=dbgain(p.contour(t)+.9*p.tilt+tone)*fade(t,5,32)*fade(t,455,369);
   k/=pow(max(e[i],.0324*rms*rms),.355)*pow(max(rms,.06*all),.29);
   layer[i].l+=k*x[i].l;layer[i].r+=k*x[i].r;
  }
 }
 // One linked energy reference for the burst. Do not normalize its bands
 // a second time. The dry attack and the low pressure wave bypass this.
 double burstRms=level(layer,pre+45*48,pre+235*48);
 double trim=clamp(.258/max(1.e-10,burstRms),.68,1.36);
 for(auto& frame:layer)scale(frame,trim);
 const Shape curve{{{0,1.},{74,1.},{104,.75},{148,.2},{211,-1.},{352,-.25}}};
 const Shape release{{{0,-5.},{32,-4.},{50,-2.},{69,.55},{96,2.4},{143,2.1},{175,1.5},{212,.15},{285,0.}}};
 for(int i=0;i<n;i++){
  double t=(i-pre)/48.;scale(layer[i],fade(t,21,61)*dbgain(curve(t)));
 }
 auto core=filter(spectrum(layer),300.,2250.);
 for(int i=0;i<n;i++){
  double t=(i-pre)/48.,g=dbgain(release(t))-1.;
  layer[i].l+=g*core[i].l;layer[i].r+=g*core[i].r;
  scale(layer[i],fade(t,18,44)*fade(t,460,406));
 }
 return layer;
}
// Solve the same 400 ms K-weighted constraint as gainFor, holding the
// existing wind fixed. Bound both the isolated punch and the mixed output.
inline double safeGain(const Track& wind,const Track& x,double ceiling){
 const double bound=pow(10.,(-12.15+.691)/10.)*19200.;
 struct Energy{double w=0.,cross=0.,p=0.;};
 vector<Energy> ring(19200);
 KFilter wl,wr,pl,pr;
 Energy acc;double gain=1.;
 auto peak=[&](double w,double v){
  if(abs(v)>1.e-14){
   double room=min(ceiling,ceiling-copysign(1.,v)*w);
   gain=min(gain,max(0.,room)/abs(v));
  }
 };
 for(size_t j=0;j<x.size()+ring.size();j++){
  Frame f=j<x.size()?x[j]:Frame{},g=j<wind.size()?wind[j]:Frame{};
  peak(g.l,f.l);peak(g.r,f.r);
  double l=wl.run(g.l),r=wr.run(g.r),a=pl.run(f.l),b=pr.run(f.r);
  Energy add{l*l+r*r,l*a+r*b,a*a+b*b};
  auto& old=ring[j%ring.size()];
  acc.w+=add.w-old.w;acc.p+=add.p-old.p;acc.cross+=add.cross-old.cross;old=add;
  if(acc.p<1.e-16)continue;
  if(acc.p*gain*gain>bound)gain=sqrt(bound/acc.p);
  double room=max(0.,bound-acc.w);
  if((acc.p*gain+2.*acc.cross)*gain>room){
   double root=sqrt(acc.cross*acc.cross+acc.p*room);
   gain=acc.cross>0?room/(root+acc.cross):(root-acc.cross)/acc.p;
  }
 }
 return sat(gain);
}
inline void render(Track& mix,Track& punch,const Sample& src,int contact,double amount,
                   double speed,double size,double transpose,double balance,double ceiling){
 const int n=int(punch.size());
 if(contact<0||n-contact<4320||mix.size()!=punch.size())return;
 const auto layer=texture(src,transpose);
 if(layer.empty())return;
 double base=level(punch,contact,contact+3840);
 double ref=base*dbgain(.60)*(1.+.45*(amount-.5));
 double timeScale=clamp(sqrt(speed)*exp2((.55-size)*.55),.63,1.62);
 double left=cos(max(0.,balance)*tau*.25),right=cos(max(0.,-balance)*tau*.25);
 ref/=max(1.e-9,sqrt(.5*(left*left+right*right)));
 Track wind(n),added(n);
 for(int j=0;j<n;j++){
  wind[j]={mix[j].l-punch[j].l,mix[j].r-punch[j].r};
  if(j<contact)continue;
  double pos=pre+(j-contact)*timeScale;
  if(pos>=layer.size()-1)continue;
  int i=int(pos);double frac=pos-i;
  double gain=ref*fade(n-1-j,0,768);
  added[j]={gain*left*(layer[i].l+frac*(layer[i+1].l-layer[i].l)),
            gain*right*(layer[i].r+frac*(layer[i+1].r-layer[i].r))};
 }
 if(peakOf(added)<1.e-9)return;
 // A single fixed gain per strike avoids pumping and preserves the flight.
 Track next=punch;
 for(int j=contact;j<n;j++){next[j].l+=added[j].l;next[j].r+=added[j].r;}
 double k=safeGain(wind,next,ceiling);
 if(k<.50)return; // no useful headroom, retain the previously protected strike
 for(int j=0;j<n;j++){
  scale(next[j],k);
  mix[j]={wind[j].l+next[j].l,wind[j].r+next[j].r};
 }
 punch.swap(next);
}
} // namespace impact_burst
