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
int main(){
 array<Audio,8> src{};
 auto w=make_shared<Sample>();w->hz=48000;
 for(int i=0;i<96000;i++){
  w->v.push_back(.27*sin(tau*92*i/48000)+.15*sin(tau*1440*i/48000));
  w->side.push_back(.08*sin(tau*3120*i/48000));
 }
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
  finish(tracks,v,&parts,{},w.get(),&src,0,0.,mode?.5:0.,mode,mode==1?0.:1.);
  auto& x=tracks[8];
  assert(peakOf(x)>.001&&peakOf(x)<=.870001);
  assert(maxEnergy(x)<=pow(10.,(-12.+.691)/10.));
  for(int i=0;i<n;i++){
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
