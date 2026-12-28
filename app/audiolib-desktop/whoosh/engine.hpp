#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <shellapi.h>
#include <cstdio>
#include <cmath>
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
struct Sample {vector<float> v; int hz;double focus=.5;};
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
 a->v.resize(frames);
 for(int j=0;j<frames;j++){double y=0;for(int k=0;k<ch;k++){
 U u=rd(st+(j*ch+k)*step,step);float m;if(fmt==3)memcpy(&m,&u,4);else m=int32_t(u<<(32-bits))/2147483648.;
 if(isfinite(m))y+=clamp(m,-2.f,2.f);}
 a->v[j]=y/ch;}
 // Use the energy median as the pass point on very front- or back-loaded sounds.
 double energy=0;for(float x:a->v)energy+=double(x)*x;
 if(energy>1e-12){double sum=0;for(int j=0;j<frames;j++){sum+=double(a->v[j])*a->v[j];if(sum>=energy*.5){a->focus=clamp((j+.5)/frames,.001,.999);break;}}}
 return a;
}
struct Par {const char*name;double lo,hi,def;bool step=false;};
const char* motion[]={"Linear","Arc","Orbit","Spiral","Approach","Depart","Return","Custom"};
const char* osc[]={"Air","Body","Metal FM","Silk","WAV","Grain","Clean","Fit"};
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
constexpr int N=GRANBASE+8*GS;
int grain(int j,int k){return GRANBASE+j*GS+k;}

int at(int j,int p){return GLOBAL+j*STRIDE+p;}
Par info(int i){
 static Par g[]={{"Length ms",80,4000,620},{"Motion",0,7,1,true},{"Range m",1,45,10},{"Near m",.2,12,1.5},{"Doppler %",0,150,78},{"Width %",0,100,85},{"Air loss %",0,100,55},{"Output dB",-48,6,-8},{"Reverse path",0,1,0,true},{"Seed",1,999999,52,true},{"Solo (0 off)",0,8,0,true},{"Fire",0,1,0,true},{"Input",0,2,0,true},{"Trigger dB",-72,-6,-36},{"Lock path",0,1,1,true}};
 if(i<GLOBAL)return g[i];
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
 Par l[]={{"Source",0,7,double(j<4?j:j==6?2:0),true},{"Level dB",-60,3,double(j<4?-6-3*j:-18)},{"Pitch st",-24,24,0},{"Glide st",-36,36,-4},{"Lowpass Hz",80,20000,double(j==1?600:9200)},{"Attack %",.1,90,j<4?35.:1.},{"Decay %",.1,80,12},{"Sustain %",0,100,j<4?72.:28.},{"Release %",1,95,j<4?50.:80.},{"Reverse",0,1,0,true},{"Lock",0,1,0,true},{"Mute",0,1,double(j>=4&&j!=6),true},{"Time %",0,99,j<4?0.:(j==4?0.:j==5?30.:j==6?50.:86.)},{"Grain ms",5,160,43},{"Start %",0,99,0},{"Duration %",1,100,j<4?100.:14.}};
 return l[(i-GLOBAL)%STRIDE];
}
using Params=array<double,N>;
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
 return v[TIME];}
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
// Hann-windowed sinc, with a narrower passband at high playback speeds.
double sampleAt(const Sample&w,double x,double step,int lo,int hi){
 if(x<lo||x>=hi)return 0;
 static const auto lut=[]{
  array<double,4097> a{};a[0]=1;
  for(int i=1;i<=4096;i++){double z=i/512.;a[i]=sin(tau*.5*z)/(tau*.5*z)*(.5+.5*cos(tau*z/16));}
  return a;}();
 double fc=min(1.,.94/max(.01,step)),sum=0,norm=0;
 int radius=min(96,int(ceil(8/fc)));
 for(int k=max(lo,int(x)-radius+1);k<min(hi,int(x)+radius+1);k++){
  double z=abs(k-x)*fc*512;if(z>=4096)continue;
  int i=int(z);double weight=lut[i]+(z-i)*(lut[i+1]-lut[i]);
  sum+=weight*w.v[k];norm+=weight;}
 double edge=min(1.,min(x-lo,hi-x)/max(1.,min((hi-lo)*.12,w.hz*.004*max(1.,step))));
 return norm>.01?sum/norm*edge*edge*(3-2*edge):0;
}
struct Unit{double origin=0,sideLP=0,anchor[8]{},delta[8]{};bool init[8]{};double ph=0,lp=0,sm=0,clock=0,grain=0;U seed=0;};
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
 if(count==size){copy_n(x,count,y.data());return out;}
 int hop=min({int(w.hz*.018),size/3,count/3});
 if(hop<8){for(int i=0;i<count;i++)y[i]=x[min(size-1,int(double(i)*size/count))];return out;}
 int win=2*hop,search=min(hop/2,int(w.hz*.006));
 int stride=max(1,hop/90);
 copy_n(x,win,y.data());
 for(int at=hop;at+hop<count;at+=hop){
 int n=min(win,count-at),ideal=int(round(double(min(at,count-win))*(size-win)/(count-win)));
 int lo=max(0,ideal-search),hi=min(size-n,ideal+search);
 int chosen=clamp(ideal,lo,hi);double best=-2,aa=1e-18;
 for(int k=0;k<hop;k+=stride)aa+=double(y[at+k])*y[at+k];
 auto score=[&](int pos){
 double ab=0,bb=1e-18;
 for(int k=0;k<hop;k+=stride){double v=x[pos+k];ab+=v*y[at+k];bb+=v*v;}
 double val=ab/sqrt(aa*bb)-.09*abs(pos-ideal)/max(1,search);
 if(val>best){best=val;chosen=pos;}};
 int coarse=max(1,w.hz/16000);
 for(int j=lo;j<=hi;j+=coarse)score(j);
 int nearPos=chosen;
 for(int j=max(lo,nearPos-coarse);j<=min(hi,nearPos+coarse);j++)score(j);
 double corr=clamp(best,0.,1.);
 for(int k=0;k<hop;k++){
 double u=double(k)/(hop-1);u=u*u*(3-2*u);
 y[at+k]=float(((1-u)*y[at+k]+u*x[chosen+k])/sqrt(1-2*u*(1-u)*(1-corr)));}
 copy_n(x+chosen+hop,n-hop,y.data()+at+hop);
 }
 return out;
}
// Moving-source Doppler. Softly bound radial speeds close to the sonic limit.
double dopplerRatio(double speed,double depth){
 double b=.72*tanh(speed*depth/(34300.*.72));
 return min(2.6,1./(1.+b));}
struct Voice{
 PostChannel post[8];double duckEnv=0,compEnv=0,limGain=1;
 double releaseStep=0,lo=0,hi=0,drive=1,limit=1;
 double hitPitch[8]{};
 int order[4]{},active=0;
 double weight(int j,double t){
 if(!v[BLEND]||active<2||j>=4)return 1;
 double phase=order[j]*1.-v[AUTOPHASE]*.01*active;
 double w=0;
 if(v[BLEND]==1){
 double x=phase-t*v[CYCLES]*active;
 x-=round(x/active)*active;w=cos(min(abs(x),1.)*tau*.25);
 }else{
 double x=t*v[CYCLES]*4;double k=floor(x);double u=x-k;u=u*u*(3-2*u);
 auto pick=[&](int a){U seed=U(v[SEED])+U(a)*197101u+U(j)*731257u;noise(seed);return .5+.5*noise(seed);};
 w=pick(int(k))*(1-u)+pick(int(k)+1)*u;
 }
 return 1.+(w-1.)*v[DEPTH]*.01;
 }

 Params v{};array<Audio,8>a;Unit u[8]{};double sr=48000,last=0,ratio=1,vel=1;int n=0,total=0;
 double distance(Point b){return sqrt(v[CLOSEST]*v[CLOSEST]+v[RANGE]*v[RANGE]*(b.x*b.x+b.y*b.y));}
 void start(const Params&p,const array<Audio,8>&wav,double rate,double velocity){
 v=p;a=wav;sr=rate;vel=velocity;total=int(sr*lengthMs(v)*.001+.5);
 active=0;duckEnv=compEnv=0;limGain=1;
 for(int k=0;k<4;k++){int j=(int(v[FIRST])-1+k)%4;if(!v[at(j,MUTE)]&&(!v[SOLO]||v[SOLO]==j+1))order[j]=active++;}
 releaseStep=exp(-1000/(sr*v[RECOVER]));lo=pow(10.,v[BASS]/20)-1;hi=pow(10.,v[TREBLE]/20)-1;
 drive=pow(10.,v[DRIVEAMT]/20);limit=pow(10.,v[CEILING]/20);
 for(int j=0;j<8;j++){post[j]=PostChannel{};if(v[DLYMIX]>0)post[j].ring.resize(int(.35*sr)+4);
 U z=U(v[SEED])+j*374983u;noise(z);hitPitch[j]=j>=4&&!v[at(j,LOCK)]?noise(z)*v[IMPACTDETUNE]:0;}
 n=0;last=distance(route(v,0));ratio=1;
 for(int j=0;j<8;j++){u[j]={};u[j].seed=U(v[SEED])+j*3571;}
 // Align the energy of a single uninterrupted take to the pass marker.
 for(int j=0;j<8;j++)if(a[j]&&!v[at(j,MUTE)]&&v[at(j,TYPE)]>=6){
 auto l=v.data()+at(j,0);auto g=v.data()+grain(j,0);auto&w=*a[j];
 double span=max(1.,(g[SCANEND]-min(g[SCANSTART],g[SCANEND]-1.))*.01*w.v.size());
 double pivot=span>=w.v.size()-1?w.focus:.5;
 double begin=clamp((l[POS]+(j>=4?v[IMPACTSHIFT]:0))*.01,0.,.99),dur=min(1-begin,l[RES]*.01);
 double elapsed=0,prev=last,r=1;
 bool fit=l[TYPE]==7;
 for(int k=0;k<(fit?total:total*v[PASSAT]*.01);k++){
 double t=double(k)/total,d=distance(route(v,t));
 r+=min(1.,380/sr)*(dopplerRatio((d-prev)*sr,v[DOP])-r);prev=d;
 double q=(t-begin)/dur;if(q<0||q>=1)continue;
 elapsed+=exp2((l[KEY]+hitPitch[j]+l[SWEEP]*(l[FLIP]?.5-q:q-.5))/12)*(j>=4&&v[DIRECTBUS]?1.:r)*w.hz/sr;}
 if(fit){
 int size=int(w.v.size());
 int start=clamp(int(min(g[SCANSTART],g[SCANEND]-1.)*.01*size),0,size-1);
 int end=clamp(int(g[SCANEND]*.01*size+.5),start+1,size);
 int off=int((end-start-1)*l[OFFSET]*.01);
 if(l[FLIP])end-=off;else start+=off;
 if(elapsed>16000000.)throw length_error("fit buffer");
 a[j]=fitTime(w,start,end,max(1,int(ceil(elapsed))));
 v[grain(j,SCANSTART)]=0;v[grain(j,SCANEND)]=100;v[at(j,OFFSET)]=0;
 }else u[j].origin=(l[FLIP]?1-pivot:pivot)*span-elapsed;
 }}
 Frame next(Frame*stems=nullptr){
 Frame o;if(n>=total)return o;Frame raw[8]{};double t=double(n)/total;
 auto b=route(v,t);double d=distance(b),speed=(d-last)*sr;last=d;
 ratio+=min(1.,380/sr)*(dopplerRatio(speed,v[DOP])-ratio);
 double pan=clamp(b.x*v[RANGE]/d*v[PAN]*.01,-1.,1.);
 double radius=v[CLOSEST]+.5;
 double gain=vel*pow(10.,v[LEVEL]/20)*pow(radius/(d+.5),.72);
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
 auto get=[&](double pos,double speed){
 return sampleAt(w,l[FLIP]?hi-1-pos:lo+pos,speed,lo,hi);};
 double off=l[OFFSET]*.01*span;
 if(ty==7)sig=get(z.clock,step);
 else if(ty==6)sig=get(z.origin+z.clock+off*(1-(l[FLIP]?1-w.focus:w.focus)),step);
 else if(ty==4){
 if(j<4||z.clock+off<span)sig=get(fmod(z.clock+off,span),step);
 }else{
 int density=int(g[DENSITY]);double len=l[GR]*.001*w.hz;
 double pivot=j==1&&span>=size-1?(l[FLIP]?1-w.focus:w.focus):.5;
 for(int k=0;k<density;k++){
 double pos=z.grain+double(k)/density,h=pos-floor(pos),blend=(1-cos(tau*h))/density;
 U seed=U(v[SEED])+U(j)*74173u+U(floor(pos))*982981u+U(k)*60103u;
 noise(seed);double jitter=noise(seed)*g[JITTER]*.001*w.hz,detune=exp2(noise(seed)*g[PVAR]/12.);
 // Freeze each grain's centre. Integrate pitch instead of moving a grain mid-window.
 if(!z.init[k]||h<z.delta[k]){
 double mid=sat(q+(.5-h)*len*sr/(w.hz*duration*total));
 double scan=(mid<.5?2*mid*pivot:pivot+2*(mid-.5)*(1-pivot))*span;
 z.anchor[k]=(off==0?scan:fmod(scan+off,span))+(h-.5)*len*pitch*detune+jitter;
 z.init[k]=true;}
 z.delta[k]=h;
 double y=get(z.anchor[k],step*detune)*blend;z.anchor[k]+=step*detune;
 sig+=y;side+=y*noise(seed)*g[SPREAD]*.01;
 }
 z.grain+=1000/(sr*l[GR]);}
 z.clock+=pitch*w.hz/sr;
 }
 double cut=min(sr*.44,l[CUT]*((ty==0||ty==3)?pitch:1)/(1+.0016*v[AIR]*(direct?0:d-v[CLOSEST])));
 double alpha=1-exp(-tau*cut/sr);z.lp+=alpha*(sig-z.lp);z.sideLP+=alpha*(side-z.sideLP);side=z.sideLP;
 double amp=env*pow(10.,l[VOL]/20)*weight(j,t);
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

