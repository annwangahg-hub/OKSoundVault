#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <shellapi.h>
#include <cstdio>
#include <cmath>
#include <complex>
#include <algorithm>
#include <vector>
#include <stdexcept>
#include <array>
#include <memory>
#include <atomic>
#include <string>
#include <cstring>
using namespace std;
using U=uint32_t;
const double tau=6.283185307179586;
double sat(double x){return clamp(x,0.,1.);}
struct Sample {vector<float> v; int hz;double focus=.5;
 // v is mid, side is (R-L)/2. Keep mono clips on the original allocation path.
 vector<float> side;
 double energyAt(int i)const{return double(v[i])*v[i]+(side.empty()?0.:double(side[i])*side[i]);}
 double peakAt(int i)const{return abs(double(v[i]))+(side.empty()?0.:abs(double(side[i])));}
};
using Audio=shared_ptr<Sample>;
Audio readwav(const wchar_t*path){
 if(!*path)return {};
 FILE*f=_wfopen(path,L"rb");if(!f)return {};
 fseek(f,0,SEEK_END);long len=ftell(f);rewind(f);
 if(len<44||len>67108864){fclose(f);return {};}
 vector<unsigned char>b(len);auto bytes=fread(b.data(),1,len,f);fclose(f);
 if(bytes!=len||memcmp(b.data(),"RIFF",4)||memcmp(b.data()+8,"WAVE",4))return {};
 auto rd=[&](int i,int n=4){U a=0;memcpy(&a,b.data()+i,n);return a;};
 int fmt=0,ch=0,hz=0,bits=0,st=0,sz=0;
 for(int i=12;i+8<=len;){U n=rd(i+4);if(n>len-i-8)return {};
 if(rd(i)==0x20746d66&&n>=16){fmt=rd(i+8,2);ch=rd(i+10,2);hz=rd(i+12);bits=rd(i+22,2);if(fmt==65534&&n>=40)fmt=rd(i+32,2);}
 if(rd(i)==0x61746164){st=i+8;sz=n;}
 i+=8+n+(n&1);}
 if(ch<1||ch>2||hz<8000||hz>384000||!st||!((fmt==1&&(bits==16||bits==24||bits==32))||(fmt==3&&bits==32)))return {};
 auto a=make_shared<Sample>();a->hz=hz;int step=bits/8,frames=sz/(ch*step);if(frames<8)return {};
 a->v.resize(frames);if(ch==2)a->side.resize(frames);
 for(int j=0;j<frames;j++){double y=0,diff=0;for(int k=0;k<ch;k++){
 U u=rd(st+(j*ch+k)*step,step);float m;if(fmt==3)memcpy(&m,&u,4);else m=int32_t(u<<(32-bits))/2147483648.;
 if(isfinite(m)){double value=clamp(m,-2.f,2.f);y+=value;diff+=k?value:-value;}}
 if(ch==2)a->side[j]=float(diff*.5);
 a->v[j]=y/ch;}
 // Use the energy median as the pass point on very front- or back-loaded sounds.
 double energy=0;for(int j=0;j<frames;j++)energy+=a->energyAt(j);
 if(energy>1e-12){double sum=0;for(int j=0;j<frames;j++){sum+=a->energyAt(j);if(sum>=energy*.5){a->focus=clamp((j+.5)/frames,.001,.999);break;}}}
 return a;
}
struct Par {const char*name;double lo,hi,def;bool step=false;};
const char* motion[]={"Linear","Arc","Orbit","Spiral","Approach","Depart","Return","Custom"};
const char* osc[]={"Air","Body","Metal FM","Silk","WAV","Grain","Clean","Fit","Power"};
const char* slots[]={"Air","Body","Texture","Magic","Start","Lift","Pass","End"};
const char* sounds[]={"Steel edge","Silk fan","Heavy blade","Arrow","Spirit","Boomerang"};
enum{TIME,PATH,RANGE,CLOSEST,DOP,PAN,AIR,LEVEL,REV,SEED,SOLO,TRIG,MODE,SENS,LOCKPATH,GLOBAL};
enum{TYPE,VOL,KEY,SWEEP,CUT,ATT,DEC,SUS,REL,FLIP,LOCK,MUTE,POS,GR,OFFSET,RES,STRIDE};
constexpr int XY=GLOBAL+8*STRIDE,OLDN=XY+10;
enum {BLEND=OLDN,DEPTH,CYCLES,FIRST,ROTATE,AUTOPHASE,DUCK,RECOVER,BALANCE,DIRECTBUS,IMPACTSHIFT,IMPACTDETUNE,
 PASSAT,BEND,CENTERED,FADEINP,FADEOUTP,TEMPO,BEATS,SYNCBEAT,FRAMERATE,FRAMECOUNT,SYNCFRAME,
 DLYMIX,DLYTIME,FEEDBACKAMT,MODULATION,TREMRATE,TREMDEPTH,BASS,TREBLE,DRIVEAMT,COMPAMT,CEILING,FXOFF,
 GRANBASE};
enum {DENSITY,JITTER,PVAR,SPREAD,SCANSTART,SCANEND,GS};
// Append to the bank so earlier preset layouts remain readable.
constexpr int CURVEBASE=GRANBASE+8*GS, CS=9, PRIOR_N=CURVEBASE+8*CS;
enum {ADAPT=PRIOR_N,CHARACTER,FORCE,WEIGHT,SHARP,SPEEDP,AMPLITUDE,LINKDIST,
 SHAPE,INERTIA,CONTRAST,SMOOTHING,NORMALMIX,RANDOMHZ,ADV};
enum {FREEZEG,FRPOS,SCANRATE,SIZEVAR,HITMS,HITST,HITDB,PICK,CURRENT,PROB,ADVSTEP=PROB+12};
constexpr int BANK_V1=ADV+ADVSTEP*8, LAYERED=BANK_V1, BANK_V2=LAYERED+1;
enum {CLOUD=BANK_V2,LFOA,LFOB,MODPITCH,MODWIDTH,MODCOLOR,MODGAIN,DAMPSTYLE,CROSSDUCK,WHOLEHIT,ASYMMETRY};
constexpr int BANK_V3=ASYMMETRY+1, MASS=BANK_V3, N=MASS+1;
int adv(int j,int k){return ADV+j*ADVSTEP+k;}
int curveBase(int j){return CURVEBASE+j*CS;}
int grain(int j,int k){return GRANBASE+j*GS+k;}

int at(int j,int p){return GLOBAL+j*STRIDE+p;}
Par info(int i){
 if(i==MASS)return {"Mass %",0,100,55};
 if(i>=CLOUD){
  static Par motion[]={{"Grain mix",0,100,36},{"LFO A Hz",.1,14,2.1},{"LFO B Hz",.1,24,6.7},
   {"A pitch",0,2,.42},{"B width",0,100,45},{"A tone",0,100,38},{"B level",0,40,8},
   {"Damping",0,2,0,true},{"Mask %",0,100,58},{"Full hits",0,1,1,true},{"Asym %",-90,90,18}};
  static_assert(sizeof(motion)/sizeof(Par)==BANK_V3-CLOUD);
  return motion[i-CLOUD];
 }
 if(i==LAYERED)return {"Independent layers",0,1,0,true};
 static Par g[]={{"Length ms",80,4000,620},{"Motion",0,7,1,true},{"Range m",1,45,10},{"Near m",.2,12,1.5},{"Doppler %",0,150,78},{"Width %",0,100,85},{"Air loss %",0,100,55},{"Output dB",-48,6,-8},{"Reverse path",0,1,0,true},{"Seed",1,999999,52,true},{"Solo (0 off)",0,8,0,true},{"Fire",0,1,0,true},{"Input",0,2,0,true},{"Trigger dB",-72,-6,-36},{"Lock path",0,1,1,true}};
 if(i<GLOBAL)return g[i];
 if(i>=ADV){
  static Par lane[]={{"Freeze",0,1,0,true},{"Hold %",0,100,50},{"Scan x",-4,4,1},{"Size %",0,60,0},
   {"Time ms",0,150,0},{"Pitch st",0,12,0},{"Level dB",0,12,0},{"Pick",0,4,0,true},{"Slot",0,11,0,true}};
  int k=(i-ADV)%ADVSTEP;
  return k>=PROB?Par{"Weight",1,100,50,true}:lane[k];
 }
 if(i>=PRIOR_N){
  static Par global[]={{"Adapt",0,1,0,true},{"Character",0,100,50},{"Power",0,100,50},{"Weight",0,100,50},{"Edge",0,100,50},
   {"Speed %",40,220,100},{"Amp %",0,200,100},{"Link",0,1,0,true},
   {"Shape",.25,4,1},{"Inertia ms",0,300,0},{"Contrast",.25,4,1},{"Smooth ms",0,500,0},{"Norm",0,1,0,true},{"Rate Hz",0,16,0}};
  static_assert(sizeof(global)/sizeof(Par)==ADV-PRIOR_N);
  return global[i-PRIOR_N];
 }
 if(i>=CURVEBASE){
  int field=(i-CURVEBASE)%CS;
  if(!field)return {"Curve",0,1,0,true};
  if(field<=5)return {"Gain %",0,100,100};
  return {"Time %",1,99,25.*(field-5)};
 }
 if(i>=GRANBASE){
 static Par gr[]={{"Density",2,8,3,true},{"Jitter ms",0,180,0},{"Pitch ± st",0,12,0},{"Spread %",0,100,0},{"From %",0,99,0},{"To %",1,100,100}};
 return gr[(i-GRANBASE)%GS];}
 if(i>=OLDN){
 static Par ext[]={
 {"Blend",0,2,0,true},{"Depth %",0,100,85},{"Cycles",.25,5,1},{"First",1,4,1,true},{"Rotate",0,1,0,true},{"Phase",0,100,0},
 {"Duck dB",0,36,0},{"Release ms",10,600,125},{"Impact %",0,100,50},{"Direct",0,1,0,true},{"Shift %",-40,40,0},{"Hit ± st",0,12,0},
 {"Pass %",10,90,50},{"Curve",-90,90,0},{"Center",0,1,0,true},{"Fade in %",0,50,1},{"Fade out %",0,50,2},
 {"BPM",60,240,120,true},{"Beats",.5,4,1},{"Sync",0,1,0,true},{"FPS",24,60,30,true},{"Frames",5,96,24,true},{"Frames on",0,1,0,true},
 {"Delay %",0,80,0},{"Delay ms",2,320,80},{"Feedback %",0,85,25},{"Mod ms",0,12,0},{"Trem Hz",.5,24,5},{"Trem %",0,100,0},
 {"Low dB",-18,18,0},{"High dB",-18,18,0},{"Drive dB",0,24,0},{"Comp %",0,100,0},{"Limit dB",-18,0,-1},{"Bypass",0,1,0,true}};
 static_assert(sizeof(ext)/sizeof(Par)==GRANBASE-OLDN);
 return ext[i-OLDN];}
 if(i>=XY)return {(i-XY)%2?"Y":"X",-1,1,(i-XY)%2?.1:((i-XY)/2-2)*.46};
 int j=(i-GLOBAL)/STRIDE;
 Par l[]={{"Source",0,8,double(j<4?j:j==6?2:0),true},{"Level dB",-60,3,double(j<4?-6-3*j:-18)},{"Pitch st",-24,24,0},{"Glide st",-36,36,-4},{"Lowpass Hz",80,20000,double(j==1?600:9200)},{"Attack %",.1,90,j<4?35.:1.},{"Decay %",.1,80,12},{"Sustain %",0,100,j<4?72.:28.},{"Release %",1,95,j<4?50.:80.},{"Reverse",0,1,0,true},{"Lock",0,1,0,true},{"Mute",0,1,double(j>=4&&j!=6),true},{"Time %",0,99,j<4?0.:(j==4?0.:j==5?30.:j==6?50.:86.)},{"Grain ms",5,160,43},{"Start %",0,99,0},{"Duration %",1,100,j<4?100.:14.}};
 return l[(i-GLOBAL)%STRIDE];
}
using Params=array<double,N>;
double knot(const Params&v,int j,int k){
 if(k<=0)return 0;
 if(k>=4)return 1;
 return v[curveBase(j)+5+k]*.01;
}
// Interpolate power so complementary layers crossfade without a dip.
double curveGain(const Params&v,int j,double t){
 const int base=curveBase(j);
 int k=0;while(k<3&&t>knot(v,j,k+1))++k;
 double left=knot(v,j,k),right=knot(v,j,k+1);
 double u=sat((t-left)/max(.000001,right-left));
 u=u*u*(3-2*u);
 double a=v[base+k+1]*.01,b=v[base+k+2]*.01;
 return sqrt((1-u)*a*a+u*b*b);
}
Params defaults(){Params v;for(int i=0;i<N;i++)v[i]=info(i).def;return v;}
void preset(Params&v,int k){
 v=defaults();v[TIME]=array<int,6>{620,850,1080,290,1340,1100}[k];v[PATH]=array<int,6>{1,2,0,0,3,6}[k];
 if(k==1||k==3){v[at(2,MUTE)]=1;v[at(6,MUTE)]=1;v[at(3,VOL)]=-5;v[at(1,VOL)]=-20;}
 if(k==2){v[at(1,VOL)]=-2;v[at(1,KEY)]=-9;v[at(6,VOL)]=-8;v[at(7,MUTE)]=0;v[at(7,TYPE)]=1;}
 if(k==3){v[RANGE]=21;v[at(0,CUT)]=15000;v[at(0,SWEEP)]=-14;v[CLOSEST]=.5;}
 if(k==4){v[at(2,VOL)]=-7;v[at(2,KEY)]=9;v[at(2,SWEEP)]=12;v[at(6,MUTE)]=1;v[at(3,FLIP)]=1;}
 if(k==5){v[at(5,MUTE)]=0;v[at(5,POS)]=25;v[at(6,POS)]=75;v[at(0,SUS)]=100;v[at(0,ATT)]=15;v[at(0,REL)]=15;}
}
double noise(U&s){s=1664525*s+1013904223;return s/2147483648.-1;}
void vary(Params&v,U&s,int only=-1){
 for(int j=0;j<8;j++)if(!v[at(j,LOCK)]&&(only<0||j==only)){
  for(int p:{VOL,KEY,SWEEP,CUT,GR}){int i=at(j,p);auto z=info(i);double a=noise(s);v[i]=clamp(p==CUT?v[i]*exp(a*.45):v[i]+a*(p==VOL?2:p==KEY?4:p==GR?14:8),z.lo,z.hi);}
 }
 if(only<0&&!v[LOCKPATH]){v[PATH]=s%7;v[RANGE]=4+12*(1+noise(s));v[REV]=s&1;}
}
struct Point{double x,y;};
double lengthMs(const Params&v){
 if(v[SYNCFRAME])return 1000*v[FRAMECOUNT]/v[FRAMERATE];
 if(v[SYNCBEAT])return 60000*v[BEATS]/v[TEMPO];
 return v[TIME]*100./v[SPEEDP];}
// Keep the timebase rational until Voice::start rounds to a sample. The
// marker and the two drag limits share the same 2 ms margin as the UI.
struct QuickTiming {
 int numerator,denominator,anchor;
 int minimum()const{return max(-150,2-numerator*anchor/(1000*denominator));}
 int maximum()const{return min(150,numerator*(1000-anchor)/(1000*denominator)-2);}
};
QuickTiming quickTiming(int motion,int speed,int duration=0,int fps=0){
 int anchor=180+3*clamp(motion,0,100);
 if(duration<=0)return {120000,clamp(speed,50,200),anchor};
 switch(fps){
 case 24:case 25:case 30:case 50:case 60:
  return {1000*clamp(duration,(240*fps+999)/1000,4*fps),fps,anchor};
 default:return {clamp(duration,240,4000),1,anchor};
 }
}
void setQuickTiming(Params&v,int motion,int offset,int duration,int fps){
 auto time=quickTiming(motion,int(v[SPEEDP]),duration,fps);
 // Set only the private job, outside the advanced editor's 96-frame and
 // ±40% shift limits. A long fixed clip still has independent pass speed.
 v[SYNCBEAT]=0;v[SYNCFRAME]=duration>0&&time.denominator>1;
 if(v[SYNCFRAME]){
  v[FRAMERATE]=time.denominator;v[FRAMECOUNT]=time.numerator/1000;
 }else v[TIME]=duration>0?time.numerator*v[SPEEDP]/100.:1200.;
 v[IMPACTSHIFT]=100.*clamp(offset,time.minimum(),time.maximum())/lengthMs(v);
}
double passTime(const Params&v,double t){
 double c=v[PASSAT]*.01;
 double z=t<c?t/c:(1-t)/(1-c);
 double u=z+v[BEND]*.01*z*(1-z);
 return t<c?.5*u:1-.5*u;}
Point route(const Params&v,double t){
 t=passTime(v,t);
 if(v[REV])t=1-t;
 double x=2*t-1,y=0;
 switch(int(v[PATH])){
 case 1:y=.65*x*x;break;case 2:x=-cos(t*tau)*.8;y=sin(t*tau)*.8;break;
 case 3:x=-cos(2*t*tau)*(1-.85*t);y=sin(2*t*tau)*(1-.85*t);break;
 case 4:x=0;y=1-t;break;case 5:x=0;y=t;break;case 6:x=-cos(t*tau);break;
 case 7:{int i=min(3,int(t*4));double f=t*4-i;f=f*f*(3-2*f);x=v[XY+2*i]*(1-f)+v[XY+2*i+2]*f;y=v[XY+2*i+1]*(1-f)+v[XY+2*i+3]*f;}break;}
 return {x,y};
}
struct Frame{double l=0,r=0;};
// Blackman-windowed sinc. Use a shared phase for both channels and narrow
// the interpolation bandwidth at higher playback rates to suppress foldback.
template<int lobes=28>
double sampleAt(const Sample&w,double x,double step,int lo,int hi,double*side=nullptr){
 if(side)*side=0;
 const float*diff=side&&!w.side.empty()?w.side.data():nullptr;
 double width=0;
 if(x<lo||x>=hi)return 0;
 constexpr int resolution=512, limit=lobes*resolution;
 static const auto lut=[]{
  array<double,limit+1> a{};a[0]=1;
  for(int i=1;i<=limit;i++){
   double z=double(i)/resolution,theta=tau*.5*z/lobes;
   a[i]=sin(tau*.5*z)/(tau*.5*z)*(.42+.5*cos(theta)+.08*cos(2*theta));
  }
  return a;}();
 double fc=min(1.,.94/max(.01,step)),sum=0,norm=0;
 int radius=min(256*lobes/28,int(ceil(lobes/fc)));
 for(int k=max(lo,int(x)-radius+1);k<min(hi,int(x)+radius+1);k++){
  double z=abs(k-x)*fc*resolution;if(z>=limit)continue;
  int i=int(z);double weight=lut[i]+(z-i)*(lut[i+1]-lut[i]);
  sum+=weight*w.v[k];if(diff)width+=weight*diff[k];norm+=weight;}
 double edge=min(1.,min(x-lo,hi-x)/max(1.,min((hi-lo)*.12,w.hz*.004*max(1.,step))));
 if(diff&&norm>.01)*side=width/norm*edge*edge*(3-2*edge);
 return norm>.01?sum/norm*edge*edge*(3-2*edge):0;
}
// Search only on grain starts. The same offset is used on both channels.
// Compare a short region in the upcoming overlap with the previous grain.
double alignGrain(const Sample&w,int lo,int hi,bool reverse,double at,double reference,
                  double distance,double floorPos,double ceilPos){
 int radius=int(min(w.hz*.0025,distance*.3));
 if(radius<2||abs(at-reference)<.25||distance<16)return at;
 int span=hi-lo;
 double offset=distance*.32;
 if(reference+offset<0||reference+offset+distance*.28>=span-1)return at;
 double first=max(floorPos,at-radius),last=min(ceilPos,at+radius);
 if(first>=last)return at;
 int spacing=max(1,int(min(distance*.28,w.hz*.002)/24));
 int count=min(25,int(distance*.28/spacing));
 if(count<5)return at;
 auto index=[&](double x){return reverse?hi-1-int(x):lo+int(x);};
 int dir=reverse?-spacing:spacing;
 int ref=index(reference+offset);
 double refEnergy=0;
 for(int m=0;m<count;m++)refEnergy+=w.energyAt(ref+m*dir);
 if(refEnergy<1e-12)return at;
 double best=.12,chosen=at;
 auto score=[&](double x){
  if(x+offset<0||x+offset+(count-1)*spacing>=span-1)return;
  int candidate=index(x+offset);
  double ab=0,bb=1e-20;
  for(int m=0;m<count;m++){
   int i=ref+m*dir,j=candidate+m*dir;
   ab+=double(w.v[i])*w.v[j];bb+=w.energyAt(j);
   if(!w.side.empty())ab+=double(w.side[i])*w.side[j];
  }
  // Prefer the nominal scan position unless phase alignment clearly improves.
  double value=2*ab/(refEnergy+bb)-.10*abs(x-at)/radius;
  if(value>best){best=value;chosen=x;}
 };
 score(at);
 int coarse=max(1,radius/36);
 for(double x=first;x<=last;x+=coarse)score(x);
 double center=chosen;
 for(int j=-coarse;j<=coarse;j++)if(center+j>=first&&center+j<=last)score(center+j);
 return chosen;
}
struct Unit{double detune[8]{},spread[8]{};double origin=0,sideLP=0,anchor[8]{},delta[8]{};bool init[8]{};double ph=0,lp=0,sm=0,clock=0,grain=0;U seed=0;};
struct PostChannel {
 vector<Frame> ring; Frame low{},mid{};
 Frame process(Frame f,const Params&v,int n,double sr,double delay,double trem,double lo,double hi){
 if(v[FXOFF])return f;
 if(v[DLYMIX]>0){
 int len=int(ring.size()),idx=n%len;double p=idx+len-delay;
 int m=int(p);double r=p-m;Frame a=ring[m%len],b=ring[(m+1)%len];
 Frame echo{a.l+(b.l-a.l)*r,a.r+(b.r-a.r)*r};
 ring[idx]={f.l+echo.l*v[FEEDBACKAMT]*.01,f.r+echo.r*v[FEEDBACKAMT]*.01};
 f.l+=v[DLYMIX]*.01*(echo.l-f.l);f.r+=v[DLYMIX]*.01*(echo.r-f.r);
 }
 auto filter=[&](double x,double&l,double&m){
 l+=.025*(x-l);m+=.445*(x-m);return (x+l*lo+(x-m)*hi)*trem;};
 return {filter(f.l,low.l,mid.l),filter(f.r,low.r,mid.r)};
 }
};
// WSOLA: match each new analysis window against the existing overlap.
// Work on the requested source interval only. The following resampler still
// controls pitch and Doppler independently of the synthesis hop.
Audio fitTime(const Sample&w,int first,int end,int count){
 auto out=make_shared<Sample>();out->hz=w.hz;
 int size=end-first;const float*x=w.v.data()+first;
 auto&y=out->v;y.resize(count);
 const float*xs=w.side.empty()?nullptr:w.side.data()+first;
 auto&ys=out->side;if(xs)ys.resize(count);
 if(count==size){copy_n(x,count,y.data());if(xs)copy_n(xs,count,ys.data());return out;}
 int hop=min({int(w.hz*.018),size/3,count/3});
 if(hop<8){for(int i=0;i<count;i++){int j=min(size-1,int(double(i)*size/count));y[i]=x[j];if(xs)ys[i]=xs[j];}return out;}
 int win=2*hop,search=min(hop/2,int(w.hz*.006));
 int stride=max(1,hop/90);
 int previous=0;
 copy_n(x,win,y.data());if(xs)copy_n(xs,win,ys.data());
 for(int at=hop;at+hop<count;at+=hop){
 int n=min(win,count-at),ideal=int(round(double(min(at,count-win))*(size-win)/(count-win)));
 int lo=max(0,ideal-search),hi=min(size-n,ideal+search);
 int chosen=clamp(ideal,lo,hi);double best=-2,aa=1e-18;
 for(int k=0;k<hop;k+=stride)aa+=out->energyAt(at+k);
 auto score=[&](int pos){
 double ab=0,bb=1e-18;
 for(int k=0;k<hop;k+=stride){double v=x[pos+k];ab+=v*y[at+k];bb+=v*v;
 if(xs){double side=xs[pos+k];ab+=side*ys[at+k];bb+=side*side;}}
 double val=2*ab/(aa+bb)-.09*abs(pos-ideal)/max(1,search);
 // For expansions, discourage a frozen hop or replay of a previous transient.
 if(count>size&&ideal>previous&&pos<=previous)val-=.28;
 if(val>best){best=val;chosen=pos;}};
 int coarse=max(1,w.hz/16000);
 for(int j=lo;j<=hi;j+=coarse)score(j);
 int nearPos=chosen;
 for(int j=max(lo,nearPos-coarse);j<=min(hi,nearPos+coarse);j++)score(j);
 previous=chosen;
 double dot=0,energy=0;
 for(int k=0;k<hop;k++){
  dot+=double(y[at+k])*x[chosen+k];
  if(xs)dot+=double(ys[at+k])*xs[chosen+k];
  energy+=out->energyAt(at+k)+w.energyAt(first+chosen+k);
 }
 double corr=clamp(2*dot/(energy+1.e-18),0.,1.);
 for(int k=0;k<hop;k++){
 double u=double(k)/(hop-1);u=u*u*(3-2*u);
 // One match and one crossfade for both channels to keep stereo phase coherent.
 double norm=sqrt(1-2*u*(1-u)*(1-corr));
 y[at+k]=float(((1-u)*y[at+k]+u*x[chosen+k])/norm);
 if(xs)ys[at+k]=float(((1-u)*ys[at+k]+u*xs[chosen+k])/norm);}
 copy_n(x+chosen+hop,n-hop,y.data()+at+hop);
 if(xs)copy_n(xs+chosen+hop,n-hop,ys.data()+at+hop);
 }
 return out;
}
// Moving-source Doppler. Softly bound radial speeds close to the sonic limit.
double dopplerRatio(double speed,double depth){
 double b=.72*tanh(speed*depth/(34300.*.72));
 return min(2.6,1./(1.+b));}
// Offline batch only, 48 kHz. Shared 2.5 ms sparse filter on mid and side.
// Fixed per take, after resampling and before panning. No delay on the dry path.
struct MicroTake{
 array<Frame,128> history{};
 array<int,8> lag{};
 array<double,8> weight{};
 Frame low{};
 unsigned cursor=0;
 void prepare(U&seed){
  double power=0;
  for(int i=0;i<8;i++){
   lag[i]=1+i*15+int((1+noise(seed))*7.5);
   weight[i]=(noise(seed)<0?-1.:1.)*pow(10.,-lag[i]/120.);
   power+=weight[i]*weight[i];
  }
  for(auto&g:weight)g*=.115/sqrt(power);
 }
 void apply(double&mid,double&side){
  low.l+=.052*(mid-low.l);low.r+=.052*(side-low.r);
  history[cursor]={mid-.92*low.l,side-.92*low.r};
  for(int i=0;i<8;i++){
   auto tap=history[(cursor-lag[i])&127u];
   mid+=weight[i]*tap.l;side+=weight[i]*tap.r;
  }
  cursor=(cursor+1)&127u;
 }
};
// Build a continuous texture from the selection, with no added oscillator.
// Smooth the percussive envelope before shaping the fly-by in the output clock.
// Spread the short metal clicks in time without adding unrelated noise.
namespace pass_detail {
using Bin=std::complex<double>;
constexpr int block=8192;
void fft(vector<Bin>&a,bool inverse){
 const int block=int(a.size());
 for(int i=1,j=0;i<block;i++){
  int bit=block/2;
  while(j&bit){j^=bit;bit>>=1;}
  j^=bit;if(i<j)swap(a[i],a[j]);
 }
 // Reuse twiddles across all frames on this worker. Grow by stage,
 // preserving the original multiplication order in both directions.
 static thread_local vector<Bin> plans[2];
 auto& plan=plans[inverse?1:0];
 for(int len=2;len<=block;len*=2){
  int half=len/2;
  if(int(plan.size())<len){
   plan.resize(len);
   Bin step=polar(1.,(inverse?tau:-tau)/len),phase=1.;
   for(int j=0;j<half;j++,phase*=step)plan[half+j]=phase;
  }
  for(int i=0;i<block;i+=len){
   for(int j=0;j<half;j++){
    Bin left=a[i+j],right=plan[half+j]*a[i+j+half];
    a[i+j]=left+right;a[i+j+len/2]=left-right;
   }
  }
 }
 if(inverse)for(auto&x:a)x/=block;
}
void polish(Sample&src,U seed,double abstract){
 const int size=int(src.v.size()),hop=block/4;
 vector<double> window(block);
 for(int k=0;k<block;k++)window[k]=.5-.5*cos(tau*k/block);
 vector<vector<float>> masks;
 auto channel=[&](vector<float>&samples){
  int frame=0;
  if(samples.empty())return;
  U state=seed;
  vector<float> out(size);
  vector<Bin> a(block);
  for(int t=-block+hop;t<size;t+=hop){
   for(int k=0;k<block;k++)a[k]=(t+k>=0&&t+k<size)?samples[t+k]*window[k]:0.;
   fft(a,false);
   a[0]=a[block/2]=0.;
   if(&samples==&src.v){
    vector<Bin> side(block);
    if(!src.side.empty()){
     for(int k=0;k<block;k++)if(t+k>=0&&t+k<size)side[k]=src.side[t+k]*window[k];
     fft(side,false);
    }
    vector<double> prefix(block/2+1);
    for(int k=0;k<block/2;k++)prefix[k+1]=prefix[k]+norm(a[k])+norm(side[k]);
    vector<float> mask(block/2,1);
    for(int k=170;k<1620;k++){
     int r=max(18,k/22);
     double core=(prefix[k+3]-prefix[k-2])/5;
     double bed=(prefix[k+r]-prefix[k+6]+prefix[k-5]-prefix[k-r])/(2*r-11);
     double db=10*log10((core+1e-16)/(max(0.,bed)+1e-16));
     double strength=sat((k-170)/140.)*sat((1620-k)/340.);
     mask[k]=float(pow(10.,-strength*clamp(.55*(db-6.),0.,4.)/20.));
    }
    masks.push_back(std::move(mask));
   }
   const float* trim=masks[frame++].data();
   for(int k=1;k<block/2;k++){
    double hz=k*48000./block;
    double hp=1./sqrt(1.+pow(59./hz,6));
    double lp=1./sqrt(1.+pow(hz/9200.,6));
    auto phase=polar(hp*lp*pow(hz/1000.,.58*abstract),noise(state)*tau*.5);
    {
     // Keep a coherent component strongest in the presence band.
     double u=log2(hz/1800.)/1.7;
     double direct=(.22+.57*exp(-.5*u*u))*(1.-abstract);
     phase=sqrt(1.-direct*direct)*phase+Bin(.7*direct*hp*lp,0.);
    }
    phase*=double(trim[k]);a[k]*=phase;a[block-k]=conj(a[k]);
   }
   fft(a,true);
   for(int k=max(0,-t);k<min(block,size-t);k++)
    out[t+k]+=float(a[k].real()*window[k]/1.5);
  }
  samples.swap(out);
 };
 // Identical phase rotations keep the original stereo relationship.
 channel(src.v);channel(src.side);
}
}
Audio powerTexture(const Sample&w,int first,int end,int count,U seed,double abstraction,double continuity=0.,bool soft=false){
 auto y=make_shared<Sample>();y->hz=48000;y->v.resize(count);
 if(!w.side.empty())y->side.resize(count);
 int len=end-first;
 if(len<16)return y;
 int hop=max(1,w.hz/100);
 vector<double> env((len+hop-1)/hop);
 for(int i=0;i<len;i++)env[i/hop]+=w.energyAt(first+i)/hop;
 double peak=*max_element(env.begin(),env.end());
 if(peak<1e-12)return y;
 // Smooth the normalization envelope rather than resetting gain on each attack.
 if(soft){
  auto bed=env;
  double z=bed.front();
  for(auto&e:bed){z+=.31*(e-z);e=z;}
  for(auto it=bed.rbegin();it!=bed.rend();++it){z+=.31*(*it-z);*it=z;}
  for(size_t i=0;i<env.size();i++)env[i]=.28*env[i]+.72*bed[i];
 }
 vector<int> usable;
 for(int i=0;i<int(env.size());++i)if(env[i]>peak*.0005)usable.push_back(i);
 // Reduce isolated impacts. Keep short recordings and sustained notes intact.
 vector<double> clean(env.size(),1.);
 if(env.size()>=12){
  for(int i=3;i+3<int(env.size());i++){
   double bed=(env[i-3]+env[i-2]+env[i+2]+env[i+3])*.25;
   double jump=env[i]/(bed+peak*.0001);
   clean[i]=max(.32,sqrt(3.5/max(jump,3.5)));
  }
 }
 // Overlap independent reads. Use a common offset and rate for L and R.
 const int voices=12-int(round(8*continuity));
 const int grainLimit=soft?int(19200+12500*continuity):int(9200+18300*continuity);
 for(int layer=0;layer<voices;++layer){
  double speed=(soft?1.08+.31*noise(seed):.72+.62*(noise(seed)+1))*w.hz/48000.;

  int n=max(8,min(grainLimit,int((len-1)/speed)));
  double sign=noise(seed)<0?-1.:1.;
  for(int t=-int(n*(noise(seed)+1)*.5);t<count;t+=n){
   int pos=usable[(seed>>5)%usable.size()]*hop;
   noise(seed);
   if(len>n*speed){
    int center=pos/hop;
    auto score=[&](int i){
     double e=0.;
     for(int j=max(0,i-3);j<=min(i+3,int(env.size())-1);j++)
      e+=clean[j]*clean[j]*min(1.,env[j]/(.018*peak));
     return e-.28*abs(i-center);
    };
    int best=center;
    for(int i=max(0,center-7);i<=min(center+7,int(env.size())-1);i++)
     if(score(i)>score(best))best=i;
    if(score(center)<1.8 && score(best)>score(center)+1.5)pos=best*hop;
   }
   double start=clamp(pos-.5*n*speed,0.,max(0.,len-1.-(n-1)*speed));
   for(int k=max(0,-t);k<n&&k+t<count;k++){
    double r=start+((layer&1)?k:n-1-k)*speed;
    if(r>=len-1)continue;
    double h=max(0.,r/hop-.5);int m=int(h);
    double e=env[m]+(h-m)*(env[min(m+1,int(env.size()-1))]-env[m]);
    double amp=sign*sqrt(12./voices)*(1.-cos(tau*k/n))/sqrt(e+.009*peak);
    amp*=clean[m]+(h-m)*(clean[min(m+1,int(env.size()-1))]-clean[m]);
    double side=0;
    double mid=sampleAt(w,first+r,speed,first,end,&side);
    y->v[t+k]+=float(amp*mid);
    if(!w.side.empty())y->side[t+k]+=float(amp*side);
   }
  }
 }
 pass_detail::polish(*y,seed,abstraction);
 // Preserve one uninterrupted forward read through the pass, no retrigger.
 if(continuity>.02){
  double step=w.hz/48000.;
  int run=min(count,int((len-1)/step));
  if(run>64){
   int span=max(1,int(run*step/hop)),best=0;double sum=0,highest=-1;
   for(int i=0;i<int(env.size());++i){
    auto rank=[&](int k){return clean[k]*min(1.,env[k]/(.035*peak));};
    sum+=rank(i);if(i>=span)sum-=rank(i-span);
    if(sum>highest){highest=sum;best=max(0,i-span+1);}
   }
   int out=(count-run)/2;
   for(int k=0;k<run;k++){
    double r=best*hop+k*step;if(r>=len-1)break;
    double wgt=continuity*min({1.,k/(.18*run),(run-1-k)/(.18*run)});
    double side=0,mid=sampleAt(w,first+r,step,first,end,&side);
    double g=wgt*1.8/sqrt(peak);
    y->v[out+k]=float((1-.32*wgt)*y->v[out+k]+g*mid);
    if(!w.side.empty())y->side[out+k]=float((1-.32*wgt)*y->side[out+k]+g*side);
   }
  }
 }
 return y;
}
struct PassFilter{
 double a=0,b=0,slow=0;
 double run(double x,double fc,double sr){
  double g=tan(tau*.5*min(fc/sr,.36));
  double mid=(a+g*(x-b))/(1+g*(g+1.03));
  double low=b+g*mid;a=2*mid-a;b=2*low-b;
  slow+=(1-exp(-tau*36/sr))*(low-slow);
  return mid+.38*(low-slow);
 }
};
struct Material{
 double centroid=0,low=0,high=0,width=0,attacks=0,tonality=0,resonance=0,dynamics=0;
};
Material analyse(const Sample&w,int first,int end){
 Material m;
 int n=end-first;if(n<8)return m;
 int size=1024;while(size<w.hz/24&&size<8192)size*=2;
 int windows=min(48,max(1,n/(size/2)));
 vector<pass_detail::Bin> frame(size);
 vector<double> bins(size/2);
 double side=0,energy=0,peak=0,prev=0;
 for(int u=0;u<windows;u++){
  int start=first+max(0,n-size)*int64_t(u)/max(1,windows-1);
  double level=0;
  for(int i=0;i<size;i++){
   int k=start+i;
   if(k>=end){frame[i]=0;continue;}
   double mid=w.v[k],diff=w.side.empty()?0:w.side[k];
   level+=mid*mid+diff*diff;side+=diff*diff;
   peak=max(peak,w.peakAt(k));
   frame[i]=pass_detail::Bin(mid,diff)*(.5-.5*cos(tau*(i+.5)/min(size,n)));
  }
  if(u&&level>4*prev&&level>1e-9)m.attacks++;
  prev=level;energy+=level;
  pass_detail::fft(frame,false);
  for(int i=1;i<size/2;i++)bins[i]+=norm(frame[i])+norm(frame[size-i]);
 }
 if(energy<1.e-16)return m;
 m.width=sqrt(side/energy);m.attacks/=windows;
 m.dynamics=20*log10(max(1.,peak/sqrt(energy/(windows*min(n,size)))));
 double sum=1e-18,largest=0;
 for(int i=1;i<size/2;i++){
  double hz=i*double(w.hz)/size;if(hz>20000)break;
  double e=bins[i];sum+=e;m.centroid+=hz*e;
  if(hz<240)m.low+=e;if(hz>=3500)m.high+=e;
  if(e>largest){largest=e;m.resonance=hz;}
 }
 m.centroid/=sum;m.low/=sum;m.high/=sum;m.tonality=largest/sum;
 return m;
}
struct Rush{
 double bassScale=1,midScale=1,topScale=1,weight=1,sharp=1;
 void tune(const Material&m,const Params&v){
  if(v[ADAPT]){
   double light=sat((m.centroid-450)/4300.+.32*max(0.,.7-m.low));
   double tonal=sat((m.tonality-.16)*2);
   bassScale=1.+.6*light+.14*tonal*sat(m.resonance/500);
   midScale=1.+.75*light+.25*m.high;
   topScale=1.+.55*light-.22*m.attacks;
   weight=1.-.48*light;
   sharp=1.+.32*light-.14*sat((m.dynamics-18)/12.);
  }
  weight*=exp2((v[WEIGHT]-50)/42.);
  sharp*=exp2((v[SHARP]-50)/45.);
 }
 PassFilter body,cut,air;double e0=.18,e1=.02,e2=.002;
 double run(double x,double time,double rate){
  // Shared pass clock, separate spectral trajectories. Mid and side stay linked.
  double lowTime=.5+.5*tanh((time-.009)/.076);
  double midTime=.5+.5*tanh(time/.043);
  double airTime=.5+.5*tanh((time+.013)/.032);
  double lowFocus=exp(-pow((time-.006)/.052,2));
  double midFocus=exp(-pow(time/.034,2));
  double airFocus=exp(-pow((time+.012)/.039,2));
  double lowGain=.82+.38*lowFocus;
  double midGain=.91+.25*midFocus;
  double airGain=.84+.23*airFocus-.29*airTime;
  double bass=body.run(x,(194-133*lowTime)*bassScale,rate);
  double edge=cut.run(x,(1450-1160*midTime)*midScale,rate);
  double top=air.run(x,(5700-4100*airTime)*topScale,rate);
  double follow=1.-exp(-34./rate);
  e0+=follow*(bass*bass-e0);e1+=follow*(edge*edge-e1);e2+=follow*(top*top-e2);
  double v=.225*lowGain*weight*bass/sqrt(e0+1.)+.155*midGain*edge/sqrt(e1+.018)+.105*airGain*sharp*top/sqrt(e2+.00065);
  return v*1.65;
 }
};
struct Voice{
 bool fastPass=false;
 int quickCurve=0;
 Point motion(double t)const{
  // The multi-layer pass must start, cross and end on its original frames.
  if(quickCurve){
   double p=v[PASSAT]*.01,span=t<p?p:1.-p,z=(t-p)/span;
   t+=.008*quickCurve*span*z*z*(1.-abs(z));
  }
  if(!fastPass||v[PATH]!=0)return route(v,t);
  // Monotone log warp with a common derivative at closest approach.
  double p=v[PASSAT]*.01,span=t<p?p:1-p;
  double u=(t-p)/span;
  double speed=1.22-.007*v[BEND];
  double k=2*span*speed;
  double x=u*k/(1.+(k-1.)*abs(u));
  return {v[REV]?-x:x,0.};
 }
 double rateAt(double speed)const{
  if(!fastPass)return dopplerRatio(speed,v[DOP]);
  // Compress extreme velocities smoothly before the sonic singularity.
  double beta=.80*tanh(speed/274.4);
  return exp(clamp(-log1p(beta)*v[DOP]*.01,-.96,.96));
 }
 Rush rush[8][2]{};
 vector<MicroTake> subtle;
 void prepareBatch(U&seed){
  subtle.resize(8);
  for(auto&filter:subtle)filter.prepare(seed);
 }
 PostChannel post[8];double duckEnv=0,compEnv=0,limGain=1;
 double releaseStep=0,lo=0,hi=0,drive=1,limit=1;
 double hitPitch[8]{};
 int order[4]{},active=0;
 double mixGain[4]{},sizePhase[8]{};
 array<Audio,8> originals{};
 int dryFirst[8]{},dryEnd[8]{};
 double dryClock[8]{},dryOrigin[8]{},widthScale[8]{};
 bool enabled(int j)const{return !v[at(j,MUTE)]&&(!v[SOLO]||v[SOLO]==j+1);}
 void updateMix(double t){
  if(!v[BLEND]||active<2)return;
  double ms=v[BLEND]==1?v[INERTIA]:v[SMOOTHING];
  double slew=ms>0&&n?1-exp(-1000./(sr*ms)):1;
  double sum=0;
  for(int j=0;j<4;j++)if(enabled(j)){
   mixGain[j]+=slew*(target(j,t)-mixGain[j]);sum+=mixGain[j]*mixGain[j];
  }
  mixNorm=v[NORMALMIX]&&sum>1.e-12?1/sqrt(sum):1;
 }
 double mixNorm=1;
 double target(int j,double t){
 if(!v[BLEND]||active<2||j>=4)return 1;
 double phase=order[j]*1.-v[AUTOPHASE]*.01*active;
 double w=0;
 if(v[BLEND]==1){
 double x=phase-t*v[CYCLES]*active;
 x-=round(x/active)*active;w=pow(max(0.,cos(min(abs(x),1.)*tau*.25)),v[SHAPE]);
 }else{
 double x=v[RANDOMHZ]>0?n/sr*v[RANDOMHZ]:t*v[CYCLES]*4;double k=floor(x);double u=x-k;u=u*u*(3-2*u);
 auto pick=[&](int a){U seed=U(v[SEED])+U(a)*197101u+U(j)*731257u;noise(seed);double p=.5+.5*noise(seed);return .5+.5*tanh(v[CONTRAST]*atanh(clamp(2*p-1.,-.999999,.999999)));};
 w=pick(int(k))*(1-u)+pick(int(k)+1)*u;
 }
 return 1.+(w-1.)*v[DEPTH]*.01;
 }

 Params v{};array<Audio,8>a;Unit u[8]{};double sr=48000,last=0,ratio=1,vel=1;int n=0,total=0;
 double distance(Point b){return sqrt(v[CLOSEST]*v[CLOSEST]+v[RANGE]*v[RANGE]*(b.x*b.x+b.y*b.y));}
 void start(const Params&p,const array<Audio,8>&wav,double rate,double velocity,bool softPass=false){
 subtle.clear();v=p;a=wav;sr=rate;
 if(v[LINKDIST])v[CLOSEST]=clamp(v[CLOSEST]*v[SPEEDP]*.01,.2,12.);
 originals={};mixNorm=1;
 for(int j=0;j<8;j++){dryClock[j]=sizePhase[j]=0;widthScale[j]=.44;}
 vel=velocity;total=int(sr*lengthMs(v)*.001+.5);
 active=0;duckEnv=compEnv=0;limGain=1;
 for(int k=0;k<4;k++){int j=(int(v[FIRST])-1+k)%4;if(!v[at(j,MUTE)]&&(!v[SOLO]||v[SOLO]==j+1))order[j]=active++;}
 releaseStep=exp(-1000/(sr*v[RECOVER]));lo=pow(10.,v[BASS]/20)-1;hi=pow(10.,v[TREBLE]/20)-1;
 drive=pow(10.,v[DRIVEAMT]/20);limit=pow(10.,v[CEILING]/20);
 for(int j=0;j<8;j++){post[j]=PostChannel{};if(v[DLYMIX]>0)post[j].ring.resize(int(.35*sr)+4);
 U z=U(v[SEED])+j*374983u;noise(z);hitPitch[j]=j>=4&&!v[at(j,LOCK)]?noise(z)*v[IMPACTDETUNE]:0;}
 fastPass=v[at(1,TYPE)]==8&&v[CHARACTER]<100&&!v[at(1,MUTE)]&&enabled(1);
 n=0;last=distance(motion(0));ratio=1;
 for(int j=0;j<8;j++){u[j]={};rush[j][0]={};rush[j][1]={};u[j].seed=U(v[SEED])+j*3571;}
 // Align the energy of a single uninterrupted take to the pass marker.
 for(int j=0;j<8;j++)if(a[j]&&!v[at(j,MUTE)]&&enabled(j)&&v[at(j,TYPE)]>=6){
 auto l=v.data()+at(j,0);auto g=v.data()+grain(j,0);auto&w=*a[j];
 double span=max(1.,(g[SCANEND]-min(g[SCANSTART],g[SCANEND]-1.))*.01*w.v.size());
 double pivot=span>=w.v.size()-1?w.focus:.5;
 double begin=clamp((l[POS]+(j>=4?v[IMPACTSHIFT]:0))*.01,0.,.99),dur=min(1-begin,l[RES]*.01);
 double elapsed=0,prev=last,r=1,atPass=0;
 if(l[TYPE]==8&&v[CHARACTER]>=100)l[TYPE]=6;
 bool power=l[TYPE]==8,fit=l[TYPE]==7||power;
 for(int k=0;k<(fit?total:total*v[PASSAT]*.01);k++){
 double t=double(k)/total,d=distance(motion(t));
 r+=min(1.,380/sr)*(rateAt((d-prev)*sr)-r);prev=d;
 
 double q=(t-begin)/dur;if(q<0||q>=1)continue;
 elapsed+=exp2((l[KEY]+hitPitch[j]+l[SWEEP]*(l[FLIP]?.5-q:q-.5))/12)*(j>=4&&v[DIRECTBUS]?1.:r)*(power?48000.:w.hz)/sr;
 if(t<v[PASSAT]*.01)atPass=elapsed;}
 if(fit){
 int size=int(w.v.size());
 int start=clamp(int(min(g[SCANSTART],g[SCANEND]-1.)*.01*size),0,size-1);
 int end=clamp(int(g[SCANEND]*.01*size+.5),start+1,size);
 int off=int((end-start-1)*l[OFFSET]*.01);
 if(l[FLIP])end-=off;else start+=off;
 if(elapsed>16000000.)throw length_error("fit buffer");
 int frames=max(1,int(ceil(elapsed)));
 double continuity=0.;
 if(power){
  Material m=v[ADAPT]?analyse(w,start,end):Material{};
  if(v[ADAPT])continuity=sat(.93-2.4*m.attacks-.038*max(0.,m.dynamics-11.)-.6*m.tonality)*sat(.02*v[CHARACTER]);
  for(auto&filter:rush[j])filter.tune(m,v);
  if(v[ADAPT])widthScale[j]=.44+.48*m.width;
  if(v[CHARACTER]>50){
   originals[j]=a[j];
   double fraction=(end-start==size?w.focus:.5);
   dryOrigin[j]=(l[FLIP]?1-fraction:fraction)*(end-start)-atPass*w.hz/48000.;
   dryFirst[j]=start;dryEnd[j]=end;
  }
 }
 a[j]=power?powerTexture(w,start,end,frames,u[j].seed,max(0.,1.-.02*v[CHARACTER]),continuity,j==1&&softPass):fitTime(w,start,end,frames);
 v[grain(j,SCANSTART)]=0;v[grain(j,SCANEND)]=100;v[at(j,OFFSET)]=0;
 }else u[j].origin=(l[FLIP]?1-pivot:pivot)*span-elapsed;
 }}
 Frame next(Frame*stems=nullptr){
 Frame o;if(n>=total)return o;Frame raw[8]{};double t=double(n)/total;
 auto b=motion(t);double d=distance(b),speed=(d-last)*sr;last=d;
 ratio+=min(1.,380/sr)*(rateAt(speed)-ratio);
 double pan=clamp(b.x*v[RANGE]/d*v[PAN]*.01,-1.,1.);
 double radius=v[CLOSEST]+.5;
 updateMix(t);
 double gain=vel*pow(10.,v[LEVEL]/20)*pow(radius/(d+.5),.72*v[AMPLITUDE]*.01);
 // Cross-feed distant sources to avoid hard left/right jumps.
 pan*=.8+.2*radius/(d+.5);
 double gl=gain*sqrt(1-pan),gr=gain*sqrt(1+pan);
 for(int j=0;j<8;j++){
 auto l=v.data()+at(j,0);if(l[MUTE]||(v[SOLO]&&v[SOLO]!=j+1))continue;
 double begin=clamp((l[POS]+(j>=4?v[IMPACTSHIFT]:0))*.01,0.,.99),duration=min(1-begin,l[RES]*.01),q=(t-begin)/duration;if(q<0||q>=1)continue;
 Unit&z=u[j];int ty=int(l[TYPE]);double curve=l[FLIP]?1-q:q;
 bool direct=j>=4&&v[DIRECTBUS];
 double pitch=exp2((l[KEY]+hitPitch[j]+l[SWEEP]*(curve-.5))/12)*(direct?1.:ratio);
 double side=0;
 double env=min(1.,100*q/l[ATT])*(1-(1-l[SUS]*.01)*sat((100*q-l[ATT])/l[DEC]))*min(1.,100*(1-q)/l[REL]);
 double sig=0;
 if(ty<4){
 double r=noise(z.seed);double hz=(ty==1?94.:ty==2?535.:175.)*pitch;
 z.ph+=tau*min(.42,hz/sr);if(z.ph>tau)z.ph-=tau;
 z.sm+=min(1.,320*pitch/sr)*(r-z.sm);
 if(ty==0)sig=r;else if(ty==1)sig=.58*sin(z.ph)+.42*r;else if(ty==2)sig=.59*sin(z.ph+2.7*sin(z.ph*3)+.93*sin(z.ph*5))+.13*r;else sig=r*(.35+min(.65,6*abs(z.sm)))+.22*sin(z.ph)*z.sm;
 }else if(a[j]){
 auto&w=*a[j];int size=int(w.v.size());
 auto g=v.data()+grain(j,0);
 double left=min(g[SCANSTART],g[SCANEND]-1.)*.01*size,span=max(1.,g[SCANEND]*.01*size-left);
 int lo=clamp(int(left),0,size-1),hi=clamp(int(left+span+.5),lo+1,size);
 span=hi-lo;double step=pitch*w.hz/sr;
 auto get=[&](double pos,double speed,double&diff){
 return sampleAt(w,l[FLIP]?hi-1-pos:lo+pos,speed,lo,hi,&diff);};
 double off=l[OFFSET]*.01*span;
 if(ty==8){
  sig=get(z.clock,step,side);
  double sec=(t-v[PASSAT]*.01)*total/sr;
  sig=rush[j][0].run(sig,sec,sr);
  side=widthScale[j]*rush[j][1].run(side,sec,sr);
  double retain=v[CHARACTER]*.01;
  double power=exp2((v[FORCE]-50)/35.*exp(-sec*sec/.012));
  sig*=power;side*=power*min(1.,retain*2);
  if(originals[j]){
   const auto&raw=*originals[j];
   double at=dryOrigin[j]+dryClock[j],inc=step*raw.hz/48000.,sd=0;
   double orig=sampleAt(raw,l[FLIP]?dryEnd[j]-1-at:dryFirst[j]+at,inc,dryFirst[j],dryEnd[j],&sd);
   dryClock[j]+=inc;
   double f=(retain-.5)*2;
   sig=sig*(1-f)+orig*f;side=side*(1-f)+sd*f;
  }
 }else if(ty==7)sig=get(z.clock,step,side);
 else if(ty==6)sig=get(z.origin+z.clock+off*(1-(l[FLIP]?1-w.focus:w.focus)),step,side);
 else if(ty==4){
 if(j<4||z.clock+off<span)sig=get(fmod(z.clock+off,span),step,side);
 }else{
 int density=int(g[DENSITY]);
 double lengthMod=1;
 if(v[adv(j,SIZEVAR)]){
  U seed=U(v[SEED])+U(j)*74173u+U(floor(sizePhase[j]))*982981u;
  noise(seed);double first=noise(seed);
  seed=U(v[SEED])+U(j)*74173u+(U(floor(sizePhase[j]))+1)*982981u;
  noise(seed);double f=sizePhase[j]-floor(sizePhase[j]);
  lengthMod+=v[adv(j,SIZEVAR)]*.01*(first+(noise(seed)-first)*f*f*(3-2*f));
 }
 double len=min(l[GR]*lengthMod*.001*w.hz,max(w.hz*.004,span*.45));
 sizePhase[j]+=1000./(l[GR]*sr);
 double pivot=j==1&&span>=size-1?(l[FLIP]?1-w.focus:w.focus):.5;
 double coverage=0;
 for(int k=0;k<density;k++){
  double pos=z.grain+double(k)/density,h=pos-floor(pos),blend=(1-cos(tau*h))/density;
  if(!z.init[k]||h<z.delta[k]){
   U seed=U(v[SEED])+U(j)*74173u+U(floor(pos))*982981u+U(k)*60103u;
   noise(seed);
   double jitter=noise(seed)*g[JITTER]*.001*w.hz;
   z.detune[k]=exp2(noise(seed)*g[PVAR]/12.);
   z.spread[k]=noise(seed)*g[SPREAD]*.01;
   double mid=sat(q+(.5-h)*len*sr/(w.hz*duration*total));
   double scanRate=v[adv(j,SCANRATE)];
   if(scanRate!=1){
    mid*=abs(scanRate);mid-=floor(mid);if(scanRate<0)mid=1-mid;
   }
   double scan=(mid<.5?2*mid*pivot:pivot+2*(mid-.5)*(1-pivot))*span;
   if(v[adv(j,FREEZEG)])scan=span*v[adv(j,FRPOS)]*.01;
   double travel=len*pitch*z.detune[k];
   double margin=min((span-1)*.5,travel*.5);
   double room=span-1-2*margin;
   double centre=off==0?scan:fmod(scan+off,span);
   // Reflect large jitter inside the selection instead of emitting empty grains.
   if(room>1.e-6&&g[JITTER]>0){
    double r=fmod(centre-margin+jitter,2*room);
    centre=margin+room-abs((r<0?r+2*room:r)-room);
   }else centre=clamp(centre,margin,span-1-margin);
   double shift=(h-.5)*travel;
   double anchor=centre+shift;
   int prev=(k+1)%density;
   if(z.init[k]&&z.init[prev]&&abs(z.detune[k]-z.detune[prev])<.02){
    double ref=z.anchor[prev]-(prev<k?step*z.detune[prev]:0.);
    anchor=alignGrain(w,lo,hi,l[FLIP]!=0,anchor,ref,travel,margin+shift,span-1-margin+shift);
   }
   z.anchor[k]=anchor;z.init[k]=true;
  }
  z.delta[k]=h;
  if(z.anchor[k]>=0&&z.anchor[k]<span)coverage+=blend;
  double diff=0;
  double y=get(z.anchor[k],step*z.detune[k],diff)*blend;
  z.anchor[k]+=step*z.detune[k];
  sig+=y;side+=diff*blend+y*z.spread[k];
 }
 double compensation=1./max(.55,coverage);
 sig*=compensation;side*=compensation;
 z.grain+=w.hz/(sr*len);}
 z.clock+=pitch*w.hz/sr;
 }
 if(!subtle.empty()&&!l[LOCK])subtle[j].apply(sig,side);
 double cut=min(sr*.44,l[CUT]*((ty==0||ty==3)?pitch:1)/(1+.0016*v[AIR]*(direct?0:d-v[CLOSEST])));
 if(ty==8&&!direct){
  double remoteness=sat(1.-radius/(d+.5));
  cut*=exp(-remoteness*remoteness*(.0055+.0015*tanh(speed/12.))*v[AIR]);
  side*=1.12-.57*remoteness;
 }
 double alpha=1-exp(-tau*cut/sr);z.lp+=alpha*(sig-z.lp);z.sideLP+=alpha*(side-z.sideLP);side=z.sideLP;
 double amp=env*pow(10.,l[VOL]/20)*(j<4&&v[BLEND]&&active>1?mixGain[j]*mixNorm:1.);
 if(v[curveBase(j)])amp*=curveGain(v,j,t);
 double m=z.lp*amp;double l0=direct?vel*pow(10.,v[LEVEL]/20):gl,r0=direct?l0:gr;
 raw[j]={(m-side*amp)*l0,(m+side*amp)*r0};
 }
 double key=0;for(int j=4;j<8;j++)key=max(key,max(abs(raw[j].l),abs(raw[j].r)));
 duckEnv=max(duckEnv*releaseStep, min(1.,key*24.));
 double duck=pow(10.,-v[DUCK]*duckEnv/20);
 double fade=min(1.,min((100.*t)/max(.0001,v[FADEINP]),(100.*(total-n-1)/total)/max(.0001,v[FADEOUTP])));
 double delay=clamp(v[DLYTIME]+v[MODULATION]*sin(tau*.6*n/sr),1.,340.)*.001*sr;
 double trem=1-v[TREMDEPTH]*.005*(1-cos(tau*v[TREMRATE]*n/sr));
 for(int j=0;j<8;j++){
 if(v[at(j,MUTE)]||(v[SOLO]&&v[SOLO]!=j+1))continue;
 double f=j<4?duck*min(1.,2-v[BALANCE]*.02):min(1.,v[BALANCE]*.02);
 auto x=post[j].process({raw[j].l*f,raw[j].r*f},v,n,sr,delay,trem,lo,hi);
 if(v[CENTERED])x.l=x.r=.5*(x.l+x.r);
 raw[j]=x;o.l+=x.l;o.r+=x.r;
 }
 double peak=max(abs(o.l),abs(o.r));gain=fade;
 if(!v[FXOFF]){
 if(drive>1.&&peak>1e-10){double d=tanh(peak*drive)/peak;gain*=d;peak*=d;}
 compEnv=max(peak,compEnv*.9997);
 if(compEnv>.125)gain*=pow(.125/compEnv,v[COMPAMT]*.008);
 }
 double pk=max(abs(o.l),abs(o.r))*gain;
 limGain=min(limGain+(1-limGain)*.00035,limit/max(1.e-10,pk));gain*=limGain;
 if(stems)for(int j=0;j<8;j++)stems[j]={raw[j].l*gain,raw[j].r*gain};
 o.l*=gain;o.r*=gain;
 ++n;return o;
 }
};

