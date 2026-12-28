#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <shellapi.h>
#include <cstdio>
#include <cmath>
#include <algorithm>
#include <vector>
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
const char* osc[]={"Air","Body","Metal FM","Silk","WAV","Grain"};
const char* slots[]={"Air","Body","Texture","Magic","Start","Lift","Pass","End"};
const char* sounds[]={"Steel edge","Silk fan","Heavy blade","Arrow","Spirit","Boomerang"};
enum{TIME,PATH,RANGE,CLOSEST,DOP,PAN,AIR,LEVEL,REV,SEED,SOLO,TRIG,MODE,SENS,LOCKPATH,GLOBAL};
enum{TYPE,VOL,KEY,SWEEP,CUT,ATT,DEC,SUS,REL,FLIP,LOCK,MUTE,POS,GR,OFFSET,RES,STRIDE};
constexpr int XY=GLOBAL+8*STRIDE,N=XY+10;
int at(int j,int p){return GLOBAL+j*STRIDE+p;}
Par info(int i){
 static Par g[]={{"Length ms",80,4000,620},{"Motion",0,7,1,true},{"Range m",1,45,10},{"Near m",.2,12,1.5},{"Doppler %",0,150,78},{"Width %",0,100,85},{"Air loss %",0,100,55},{"Output dB",-48,6,-8},{"Reverse path",0,1,0,true},{"Seed",1,999999,52,true},{"Solo (0 off)",0,8,0,true},{"Fire",0,1,0,true},{"Input",0,2,0,true},{"Trigger dB",-72,-6,-36},{"Lock path",0,1,1,true}};
 if(i<GLOBAL)return g[i];
 if(i>=XY)return {(i-XY)%2?"Y":"X",-1,1,(i-XY)%2?.1:((i-XY)/2-2)*.46};
 int j=(i-GLOBAL)/STRIDE;
 Par l[]={{"Source",0,5,double(j<4?j:j==6?2:0),true},{"Level dB",-60,3,double(j<4?-6-3*j:-18)},{"Pitch st",-24,24,0},{"Glide st",-36,36,-4},{"Lowpass Hz",80,20000,double(j==1?600:9200)},{"Attack %",.1,90,j<4?35.:1.},{"Decay %",.1,80,12},{"Sustain %",0,100,j<4?72.:28.},{"Release %",1,95,j<4?50.:80.},{"Reverse",0,1,0,true},{"Lock",0,1,0,true},{"Mute",0,1,double(j>=4&&j!=6),true},{"Time %",0,99,j<4?0.:(j==4?0.:j==5?30.:j==6?50.:86.)},{"Grain ms",5,160,43},{"Start %",0,99,0},{"Duration %",1,100,j<4?100.:14.}};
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
Point route(const Params&v,double t){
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
struct Unit{double ph=0,lp=0,sm=0,clock=0,grain=0;U seed=0;};
struct Voice{
 Params v{};array<Audio,8>a;Unit u[8]{};double sr=48000,last=0,ratio=1,vel=1;int n=0,total=0;
 double distance(Point b){return sqrt(v[CLOSEST]*v[CLOSEST]+v[RANGE]*v[RANGE]*(b.x*b.x+b.y*b.y));}
 void start(const Params&p,const array<Audio,8>&wav,double rate,double velocity){
 v=p;a=wav;sr=rate;vel=velocity;total=int(sr*v[TIME]*.001+.5);n=0;last=distance(route(v,0));ratio=1;
 for(int j=0;j<8;j++){u[j]={};u[j].seed=U(v[SEED])+j*3571;}}
 Frame next(Frame*stems=nullptr){
 Frame o;if(n>=total)return o;double t=double(n)/total;
 auto b=route(v,t);double d=distance(b),speed=(d-last)*sr;last=d;
 ratio+=min(1.,1400/sr)*(clamp(1-speed/343*v[DOP]*.01,.33,2.6)-ratio);
 double pan=clamp(b.x*v[RANGE]/d*v[PAN]*.01,-1.,1.);
 double gain=vel*pow(10.,v[LEVEL]/20)*sqrt((v[CLOSEST]+.5)/(d+.5));
 double gl=gain*sqrt(1-pan),gr=gain*sqrt(1+pan);
 for(int j=0;j<8;j++){
 auto l=v.data()+at(j,0);if(l[MUTE]||(v[SOLO]&&v[SOLO]!=j+1))continue;
 double begin=l[POS]*.01,duration=min(1-begin,l[RES]*.01),q=(t-begin)/duration;if(q<0||q>=1)continue;
 Unit&z=u[j];int ty=int(l[TYPE]);double curve=l[FLIP]?1-q:q;
 double pitch=exp2((l[KEY]+l[SWEEP]*(curve-.5))/12)*ratio;
 double env=min(1.,100*q/l[ATT])*(1-(1-l[SUS]*.01)*sat((100*q-l[ATT])/l[DEC]))*min(1.,100*(1-q)/l[REL]);
 double sig=0;
 if(ty<4){
 double r=noise(z.seed);double hz=(ty==1?94.:ty==2?535.:175.)*pitch;
 z.ph+=tau*min(.42,hz/sr);if(z.ph>tau)z.ph-=tau;
 z.sm+=min(1.,320*pitch/sr)*(r-z.sm);
 if(ty==0)sig=r;else if(ty==1)sig=.58*sin(z.ph)+.42*r;else if(ty==2)sig=.59*sin(z.ph+2.7*sin(z.ph*3)+.93*sin(z.ph*5))+.13*r;else sig=r*(.35+min(.65,6*abs(z.sm)))+.22*sin(z.ph)*z.sm;
 }else if(a[j]){
 auto&w=*a[j];int size=int(w.v.size());
 auto get=[&](double pos){pos+=l[OFFSET]*.01*size;pos-=floor(pos/size)*size;if(l[FLIP])pos=size-1-pos;if(pos<0)pos+=size;int i=min(size-1,int(pos));double f=pos-i;return w.v[i]*(1-f)+w.v[i+1==size?0:i+1]*f;};
 if(ty==4){
 double loop=fmod(z.clock+l[OFFSET]*.01*size,double(size)),fade=min(size*.04,w.hz*.001);
 sig=get(z.clock)*sat(min(loop,size-loop)/max(1.,fade));
 }else {
 double len=l[GR]*.001*w.hz,h=z.grain-floor(z.grain),k=h<.5?h+.5:h-.5,blend=.5-.5*cos(tau*h);
 double pivot=j==1?w.focus:.5;
 double scan=(q<.5?2*q*pivot:pivot+2*(q-.5)*(1-pivot))*size;
 double delta=pitch-2*(q<.5?pivot:1-pivot)*size/(duration*total)*sr/w.hz;sig=get(scan+(h-.5)*len*delta)*blend+get(scan+(k-.5)*len*delta)*(1-blend);
 z.grain+=1000/(sr*l[GR]);}
 z.clock+=pitch*w.hz/sr;
 }
 double cut=min(sr*.44,l[CUT]*((ty==0||ty==3)?pitch:1)/(1+.002*v[AIR]*(d-v[CLOSEST])));
 z.lp+=(1-exp(-tau*cut/sr))*(sig-z.lp);
 double m=z.lp*env*pow(10.,l[VOL]/20);
 Frame f{m*gl,m*gr};if(stems)stems[j]=f;o.l+=f.l;o.r+=f.r;}
 ++n;return o;
 }
};

