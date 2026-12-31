#include "engine.hpp"
#include "print_master.hpp"
struct Bank {U magic=0x32574b4f;U count=N;Params p{};wchar_t path[8][1024]{};};
struct Writer{
 FILE*f=nullptr;
 bool open(wstring file,int n){
 f=_wfopen(file.c_str(),L"wbx");if(!f)return false;
 U h[]={0x46464952,U(36+8*n),0x45564157,0x20746d66,16,0x20003,48000,384000,0x200008,0x61746164,U(8*n)};
 return fwrite(h,1,44,f)==44;}
 bool write(Frame o){float p[]={float(o.l),float(o.r)};return fwrite(p,4,2,f)==2;}
 bool writeTrack(const vector<Frame>& track){
  float buf[2048];
  for(size_t i=0;i<track.size();i+=1024){
   size_t n=min(size_t(1024),track.size()-i);
   for(size_t k=0;k<n;k++){buf[2*k]=float(track[i+k].l);buf[2*k+1]=float(track[i+k].r);}
   if(fwrite(buf,sizeof(float)*2,n,f)!=n)return false;
  }
  return true;
 }
 bool close(){if(!f)return true;auto h=f;f=nullptr;return fclose(h)==0;}
 ~Writer(){close();}
};
struct Item {float x,y,w,h;unsigned int color;int style,align;wchar_t text[160];};
// Keep candidate paths in the preset. Decode a chosen WAV only on the render worker.
using Pools=array<vector<wstring>,8>;
struct Choices{
 Pools paths;array<vector<int>,8> remaining;
 int last[8]{};
 int pick(const Params&v,int j,int take,U&seed){
  int count=1+int(paths[j].size());
  int start=min(count-1,int(v[adv(j,CURRENT)])),mode=int(v[adv(j,PICK)]);
  if(!take||!mode||count==1||v[at(j,LOCK)])return last[j]=start;
  noise(seed);
  if(mode==1)return last[j]=(start+take)%count;
  if(mode==2)return last[j]=(seed>>8)%count;
  if(mode==3){
   auto&bag=remaining[j];
   if(bag.empty())for(int k=0;k<count;k++)if(take!=1||k!=start)bag.push_back(k);
   int i=(seed>>8)%bag.size();
   if(bag[i]==last[j]&&bag.size()>1)i=(i+1)%bag.size();
   last[j]=bag[i];bag.erase(bag.begin()+i);return last[j];
  }
  double sum=0;for(int k=0;k<count;k++)sum+=v[adv(j,PROB+k)];
  double target=(noise(seed)+1)*.5*sum;
  for(int k=0;k<count;k++)if((target-=v[adv(j,PROB+k)])<0)return last[j]=k;
  return last[j]=start;
 }
};
void hitVariation(Params&v,U&seed){
 for(int j=4;j<8;j++){
  auto l=v.data()+at(j,0);
  if(l[LOCK]||l[MUTE])continue;
  double dt=noise(seed)*v[adv(j,HITMS)]*100/lengthMs(v);
  l[POS]=clamp(l[POS]+dt,0.,99.);
  l[KEY]=clamp(l[KEY]+noise(seed)*v[adv(j,HITST)],-24.,24.);
  l[VOL]=clamp(l[VOL]+noise(seed)*v[adv(j,HITDB)],-60.,3.);
 }
}
bool writeExtra(FILE*f,const Pools&pool){
 for(auto&list:pool){
  U count=U(list.size());if(count>11||fwrite(&count,4,1,f)!=1)return false;
  for(auto&s:list){
   U len=U(s.size());
   if(!len||len>32767||fwrite(&len,4,1,f)!=1||fwrite(s.data(),2,len,f)!=len)return false;
  }
 }
 return true;
}
bool readExtra(FILE*f,Pools&pool){
 for(auto&list:pool){
  U count;if(fread(&count,4,1,f)!=1||count>11)return false;
  for(U i=0;i<count;i++){
   U len;if(fread(&len,4,1,f)!=1||!len||len>32767)return false;
   wstring path(len,0);
   if(fread(path.data(),2,len,f)!=len||path.find(L'\0')!=wstring::npos)return false;
   list.push_back(path);
  }
 }
 return true;
}

struct Studio {
 whoosh_print::QuickMix quick;
 bool autoLayers=true,needsLayers=false;uint64_t layerRevision=1;array<bool,8> matched{},assigned{};
 whoosh_print::Guide guide;
 wstring guideLabel,guideError;
 bool useGuide(Audio clip,const wstring& label){
  auto g=make_shared<whoosh_print::Gesture>();
  if(!clip||!g->measure(int(clip->v.size()),clip->hz,[&](int k){
   double m=clip->v[k],d=clip->side.empty()?0:clip->side[k];return Frame{m-d,m+d};
  })){
   guideError=L"未切换 · 请选择 80–4000 ms 的非静音 WAV";return false;
  }
  guide=g;guideLabel=label;guideError.clear();return true;
 }
 // In the initial WAV-only audition there is no other recorded layer.
 // Derive accents while muted without changing the user's direct preset.
 bool auditionBus(const Params&v)const{
  if(!media[1]||!v[at(1,MUTE)]||v[at(1,TYPE)]<4||v[at(1,TYPE)]==8||
     (v[SOLO]&&v[SOLO]!=2)||v[CHARACTER]>=100)return false;
  for(int j=0;j<8;j++)if(j!=1&&!v[SOLO]&&!v[at(j,MUTE)]&&v[at(j,TYPE)]>=4)return false;
  return true;
 }
 Params effective(){
  auto v=snap();
  if(auditionBus(v))v[at(1,TYPE)]=8;
  if(guide&&whoosh_print::accentsEnabled(v)){
   if(!v[SYNCFRAME]&&!v[SYNCBEAT]){v[TIME]=guide->duration;v[SPEEDP]=100;}
   v[PASSAT]=guide->pass*100.;
  }
  return v;
 }
 Pools pool;int advanced=-1;wstring poolInfo;
 vector<Item> items;
 void item(float x,float y,float w,float h,COLORREF c,int style=-1,int align=0,const wchar_t*t=L""){
 if(w<=0||h<=0)return;items.emplace_back();auto&r=items.back();r.x=x;r.y=y;r.w=w;r.h=h;r.color=c;r.style=style;r.align=align;wcsncpy_s(r.text,t,_TRUNCATE);}

 atomic<double> par[N]; array<Audio,8>media{};Bank bank;HWND wnd=nullptr;
 array<float,140> bins{};double seconds=0,marker=.5,queued=.5;bool trajectory=false;
 bool naturalSource=true,editingCurve=false;int handle=-1;
 int page=6;bool repeat=false,autoHear=false,microBatch=true;int profile=-1;
 int sel=0,patch=0,drag=-1,node=-1,batch=1,grab=0,grabOffset=0,progress=-1,request=0;U seed=15717;
 atomic<float>head{-1},meter{0};wstring notice=L"Choose a layer, then use the waveform selection above.";wstring folder;
 Studio(){for(int i=0;i<N;i++)par[i]=info(i).def;par[ADAPT]=1;}
 void play(){request=1;}
 void exportFiles(){request=2;}
 void update(){}
 void setAudio(int j,Audio a,const wchar_t*p){
 ++layerRevision;matched[j]=false;assigned[j]=false;
 if(bank.path[j]!=wstring(p))put(adv(j,CURRENT),0);
 seconds=0;media[j]=a;wcsncpy_s(bank.path[j],p,_TRUNCATE);}
  Params snap(){Params v;for(int i=0;i<N;i++)v[i]=par[i].load();return v;}
 array<Audio,8> samples(){array<Audio,8>a;for(int j=0;j<8;j++)a[j]=atomic_load(&media[j]);return a;}
 void put(int i,double val,bool ui=true){
 if(i<0||i>=N||!isfinite(val))return;auto z=info(i);val=clamp(val,z.lo,z.hi);if(z.step)val=round(val);
 
 par[i]=val;}
 void apply(const Params&v){for(int i=0;i<N;i++)put(i,v[i]);update();}
 bool readBank(FILE*f){
 Bank b;U header[2]{};if(fread(header,4,2,f)!=2||header[0]!=b.magic)return false;
 if(header[1]!=N&&header[1]!=BANK_V3&&header[1]!=BANK_V2&&header[1]!=BANK_V1&&header[1]!=PRIOR_N&&header[1]!=CURVEBASE&&header[1]!=OLDN)return false;
 b.p=defaults();
 if(fread(b.p.data(),sizeof(double),header[1],f)!=header[1]||fread(b.path,1,sizeof(b.path),f)!=sizeof(b.path))return false;
 Pools next;
 if(header[1]>=BANK_V1&&!readExtra(f,next))return false;
 if(!load(b))return false;
 pool=std::move(next);
 for(int j=0;j<8;j++)put(adv(j,CURRENT),min(double(pool[j].size()),double(par[adv(j,CURRENT)])));
 return true;}
 bool load(const Bank&b){if(b.magic!=0x32574b4f||b.count!=N)return false;
 for(int i=0;i<N;i++)if(!isfinite(b.p[i]))return false;
 for(int j=0;j<8;j++)if(b.path[j][1023])return false;
 for(int j=0;j<8;j++)for(int k=1;k<=4;k++)
  if(knot(b.p,j,k)-knot(b.p,j,k-1)<.00999)return false;
 profile=-1;int missing=0;for(int i=0;i<N;i++)put(i,i==TRIG?0:b.p[i],false);
 for(int j=0;j<8;j++){auto a=readwav(b.path[j]);if(*b.path[j]&&!a)missing++;setAudio(j,a,b.path[j]);put(adv(j,CURRENT),b.p[adv(j,CURRENT)]);}
 for(int j:{0,2,3,4,5,6,7})if(media[1]&&wcscmp(bank.path[j],bank.path[1])==0)media[j]=media[1];
 notice=missing?L"Missing WAV files. Select the marked layer and reload.":L"Session restored";return true;}
 void render(wstring dir,int count,Params v,array<Audio,8>a,U randseed,bool micro=false,const Pools&banks={},whoosh_print::Guide reference={},unsigned matchedMask=0,bool mixOnly=false,double balance=0.,double impactAmount=-1.,int mode=-1,double movement=1.,const whoosh_print::QuickMix* quick=nullptr){
 try{
 bool ok=true;
 const bool accents=whoosh_print::accentsEnabled(v);
 const bool multi=whoosh_print::layered(v);
 const bool quickProject=quick&&!mixOnly;
 FILE*r=(mixOnly||quickProject)?nullptr:_wfopen((dir+L"\\Whoosh.rpp").c_str(),L"wbx");if(!mixOnly&&!quickProject&&!r){progress=-2;return;}
 if(r)fprintf(r,"<REAPER_PROJECT 0.1 \"7.45/win64\" 0\n SAMPLERATE 48000 0 0\n");
 const auto&laneIds=whoosh_print::layerIds;
 auto printVoice=[&](int j){return (!multi||j==1)&&whoosh_print::audible(v,j);};
 auto printExtra=[&](int k){return !multi||whoosh_print::audible(v,laneIds[k]);};
 const char* names[]={"AirRip",multi?"Punch":"Impact",multi?"Texture":"Edge","Wake","Crack","Weight","Resonance"};
 if(r){
 for(int j=0;j<(multi?15:accents?11:8);j++)if(j>=8?printExtra(j-8):printVoice(j)){
 const char* name=j<8?slots[j]:names[j-8];
 fprintf(r," <TRACK\n NAME \"OK %s\"\n",name);for(int i=0;i<count;i++){
 fprintf(r,"  <ITEM\n   POSITION %.9f\n   LENGTH %.9f\n   LOOP 0\n   FADEIN 1 0 0 1 0 0 0\n   FADEOUT 1 0 0 1 0 0 0\n   NAME \"%02d %s\"\n   <SOURCE WAVE\n    FILE \"%02d_%s.wav\"\n   >\n  >\n",i*(lengthMs(v)*.001+.25),lengthMs(v)*.001,i+1,name,i+1,name);}fprintf(r," >\n");}
 fprintf(r,">\n");ok=!ferror(r);if(fclose(r))ok=false;}
 Choices choices;choices.paths=banks;U selectSeed=randseed^0x33b57c11u;
 for(int i=0;i<count&&ok;i++){
 Params pv=v;if(i){if(!micro)vary(pv,randseed);
 if(pv[ROTATE])pv[FIRST]=1+(int(pv[FIRST])-1+i)%4;
 if(!micro&&(pv[BLEND]==2||pv[IMPACTDETUNE]))pv[SEED]=1+randseed%999990; hitVariation(pv,selectSeed);}
 // Keep a muted Body as a private excitation bus. Only the original
 // output mask controls which stems are printed and included in Mix.
 if(multi&&i){
  pv[SEED]=1+selectSeed%999990;
  for(int j=4;j<8;j++)if(!pv[at(j,LOCK)])pv[at(j,KEY)]=clamp(pv[at(j,KEY)]+noise(selectSeed)*pv[IMPACTDETUNE],-24.,24.);
 }
 auto routes=pv;if(accents)routes[at(1,MUTE)]=0;
 if(multi){routes[FXOFF]=1;routes[SOLO]=2;routes[DUCK]=0;routes[at(1,VOL)]=0;}
 auto sources=a;
 for(int j=0;j<8;j++)if((multi?(j==1||(whoosh_print::lane(j)&&whoosh_print::audible(pv,j))):whoosh_print::audible(routes,j))&&pv[at(j,TYPE)]>=4){
  int index=choices.pick(pv,j,i,selectSeed);
  if(index){
   sources[j]=readwav(banks[j][index-1].c_str());
   if(!sources[j]){progress=-2;return;}
  }
 }
 if(multi)for(int j:{0,2,3,4,5,6,7})if(sources[j]==a[1]&&!pv[at(j,LOCK)])sources[j]=sources[1];
 const bool softPass=multi&&pv[ADAPT]&&!pv[SOLO]&&!pv[at(1,LOCK)]&&
  pv[at(4,MUTE)]&&pv[at(5,MUTE)]&&pv[at(6,MUTE)]&&pv[at(7,MUTE)];
 Voice z;if(quick)z.quickCurve=quick->flight.curve;
 z.start(routes,sources,48000,1,softPass);if(i&&micro)z.prepareBatch(randseed);Writer w[9];wstring prefix=dir+L"\\"+(i<9?L"0":L"")+to_wstring(i+1)+L"_";
 for(int j=0;j<9;j++)if(j==8||(!mixOnly&&printVoice(j))){
 string nm=j==8?"Mix":slots[j];if(!w[j].open(prefix+wstring(nm.begin(),nm.end())+L".wav",z.total))ok=false;}
 array<whoosh_print::Track,9> tracks;
 for(int j=0;j<9;j++)if(j==8||printVoice(j)||(j==1&&accents))tracks[j].resize(z.total);
 for(int n=0;n<z.total&&ok;n++){
  Frame stems[8]{};z.next(stems);
  for(int j=0;j<8;j++)if(!tracks[j].empty())tracks[j][n]=stems[j];
 }
 whoosh_print::Accents extra;
 if(ok)whoosh_print::finish(tracks,pv,accents?&extra:nullptr,reference,sources[1].get(),&sources,matchedMask,balance,impactAmount,mode,movement,quick);
 if(ok&&quickProject){
  auto curve=mode==2?whoosh_print::reaperDuck(tracks[1],extra,pv,quick->duckDb):whoosh_print::DuckCurve{};
  auto project=_wfopen((dir+L"\\Whoosh.rpp").c_str(),L"wbx");
  if(!project){progress=-2;return;}
  fprintf(project,"<REAPER_PROJECT 0.1 \"7.45/win64\" 0\n SAMPLERATE 48000 0 0\n");
  whoosh_print::writeQuickRpp(project,pv,mode,curve,z.total);
  fprintf(project,">\n");
  ok=!ferror(project);
  if(fclose(project))ok=false;
 }
 // Solo is a monitor tap after mastering, never an alternative synthesis.
 if(ok&&quick&&mixOnly&&mode==2){
  for(bool hits:{false,true}){
   Writer bus;
   if(!bus.open(prefix+(hits?L"SoloImpact.wav":L"SoloWhoosh.wav"),z.total)||
      !bus.writeTrack(whoosh_print::soloBus(tracks[1],extra,pv,hits))||!bus.close()){ok=false;break;}
  }
 }
 if(accents&&!mixOnly)for(int k=0;k<(multi?7:3)&&ok;k++){
  if(!printExtra(k))continue;
  Writer layer;string nm=names[k];
  if(extra[k].size()!=tracks[8].size()||!layer.open(prefix+wstring(nm.begin(),nm.end())+L".wav",z.total)){ok=false;break;}
  if(!layer.writeTrack(extra[k])){ok=false;break;}
  if(!layer.close())ok=false;
 }
 for(int j=0;j<9&&ok;j++)if(w[j].f){
  if(!w[j].writeTrack(tracks[j])){ok=false;break;}
 }
 for(auto&ww:w)if(!ww.close())ok=false;if(ok)progress=(i+1)*99/count;}
 progress=ok?100:-2;}catch(...){progress=-2;}}
 void replaceWav(int j,Audio a,const wchar_t*p){
  bool keep=j==1&&(par[at(1,TYPE)]==8||(par[at(1,MUTE)]&&par[at(1,TYPE)]>=4));
  if(j==1&&media[1]&&par[LAYERED])for(int k:{0,2,3,4,5,6,7})
   if(!assigned[k]&&!par[at(k,LOCK)]&&pool[k].empty()&&(media[k]==media[1]||matched[k])){
    setAudio(k,a,p);put(adv(k,CURRENT),0);
   }
  setAudio(j,a,p);assigned[j]=j!=1;
  if(j==1)needsLayers=autoLayers&&keep&&par[LAYERED];
  if(!keep){put(at(j,TYPE),4);put(at(j,MUTE),0);}
  else put(adv(1,CURRENT),0);
 }
 void choose(int j,const wchar_t*p){auto a=readwav(p);if(!a){notice=L"Use mono/stereo PCM 16/24/32 or float32 WAV, up to 64 MiB.";return;}
 replaceWav(j,a,p);sel=j;update();if(j==1&&needsLayers)request=12;notice=L"WAV loaded. Use Grain for a moving texture.";}
 void file(int mode){
 wchar_t buf[1024]{};OPENFILENAMEW o{sizeof(o)};o.hwndOwner=wnd;o.lpstrFile=buf;o.nMaxFile=1024;o.lpstrFilter=mode?L"OK Whoosh preset\0*.okw\0\0":L"WAV audio\0*.wav\0\0";o.lpstrDefExt=mode?L"okw":L"wav";o.Flags=OFN_NOCHANGEDIR|OFN_EXPLORER|(mode==2?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
 if(!(mode==2?GetSaveFileNameW(&o):GetOpenFileNameW(&o)))return;
 if(!mode){choose(sel,buf);return;}FILE*f=_wfopen(buf,mode==1?L"rb":L"wb");if(!f){notice=L"File unavailable";return;}
 Bank b;bool ok;if(mode==2){bank.p=snap();ok=fwrite(&bank,1,sizeof(bank),f)==sizeof(bank)&&writeExtra(f,pool);}else{ok=readBank(f);if(ok){update();}}
 if(fclose(f))ok=false;if(!ok)notice=L"Preset file error";else if(mode==2)notice=L"Saved preset with source references.";}
 void addCandidates(){
  auto&list=pool[sel];
  if(par[at(sel,LOCK)]||!media[sel]){poolInfo=L"请先解锁并载入主 WAV";return;}
  vector<wchar_t> buf(32768);
  OPENFILENAMEW o{sizeof(o)};o.hwndOwner=wnd;o.lpstrFile=buf.data();o.nMaxFile=DWORD(buf.size());
  o.lpstrFilter=L"WAV audio\0*.wav\0\0";o.Flags=OFN_NOCHANGEDIR|OFN_ALLOWMULTISELECT|OFN_EXPLORER|OFN_FILEMUSTEXIST;
  if(!GetOpenFileNameW(&o))return;
  wstring root=buf.data();auto name=buf.data()+root.size()+1;
  auto add=[&](wstring path){
   if(list.size()>=11||!_wcsicmp(path.c_str(),bank.path[sel]))return;
   for(auto&s:list)if(!_wcsicmp(path.c_str(),s.c_str()))return;
   list.push_back(path);
  };
  if(!*name)add(root);else while(*name){add(root+L"\\"+name);name+=wcslen(name)+1;}
  if(!list.empty()&&par[at(sel,TYPE)]<4)put(at(sel,TYPE),4);
  poolInfo=list.size()==11?L"已满 · 每层含主素材共 12 条":L"已加入 · 选择轮换方式后批量导出";
 }
 void powerPass(){
  if(!media[1]){request=6;return;}
  if(par[at(1,LOCK)]){request=8;return;}
  bool fresh=!par[LAYERED]||par[at(1,TYPE)]!=8;bool muted=par[at(1,MUTE)]!=0;double bypass=par[FXOFF];design(0);put(FXOFF,bypass);profile=5;put(at(1,MUTE),muted);
  if(fresh){put(BLEND,1);put(DEPTH,42);put(CYCLES,1);put(FIRST,3);put(INERTIA,14);
   put(NORMALMIX,1);put(ROTATE,1);put(DIRECTBUS,1);put(IMPACTSHIFT,0);}
  put(LAYERED,1);put(SOLO,0);put(at(1,VOL),-4);put(ADAPT,1);put(DUCK,3.5);put(RECOVER,65);
  if(par[CHARACTER]>=100)put(CHARACTER,50);
  for(int j:{0,2,3,4,5,6,7})if(!par[at(j,LOCK)]){
   if(assigned[j]||!pool[j].empty())continue;
   bool init=!media[j]||(fresh&&media[j]==media[1]);
   if(init){
    setAudio(j,media[1],bank.path[1]);put(at(j,TYPE),4);
    put(at(j,CUT),j==0?16500:13000);
    const double db[]={-13,0,-8,-13,-3,-1,0,-9};
    put(at(j,VOL),db[j]);put(at(j,KEY),j==0?3:j==3?-4:0);
    put(at(j,OFFSET),0);put(at(j,FLIP),0);
   }
   put(at(j,TYPE),4);if(fresh&&init){put(at(j,MUTE),0);put(at(j,POS),50);}
  }
  needsLayers=autoLayers;
  put(SPEEDP,100);put(TIME,720);put(PATH,0);put(PASSAT,48);put(BEND,-18);
  put(RANGE,12);put(CLOSEST,1.65);put(DOP,92);put(PAN,82);put(AIR,45);
  int i=at(1,0);put(i+TYPE,8);put(i+ATT,42);put(i+DEC,12);put(i+SUS,95);put(i+REL,50);
  put(i+KEY,0);put(i+SWEEP,-5);put(i+CUT,18500);put(curveBase(1),0);
 }
 void design(int k){
 if(!media[1]){request=6;return;}
 if(par[at(1,LOCK)]){request=8;return;}
 // Only Body is auditioned. Independent media and layers are retained.
 struct Setting{int ms,path,range;double nearM;int dop,width,loss,key,glide,cut,attack,release,pass,curve;};
 static const Setting profiles[]={
 {430,1,13,1.1,86,87,52,1,-5,17000,32,42,49,0},
 {820,1,6,2.3,42,73,68,0,-2,13100,40,51,46,16},
 {285,0,7,1.2,63,52,75,-4,-6,9300,42,38,56,-8},
 {1200,1,10,2.7,54,95,36,5,6,17500,49,48,53,24},
 {1450,0,31,3.3,96,98,62,-3,-3,14800,35,49,45,12}};
 if(k<0||k>=5)return;put(LAYERED,0);auto z=profiles[k];profile=k;
 sel=1;trajectory=false;int i=at(1,0);
 put(SPEEDP,100);put(TIME,z.ms);put(SYNCBEAT,0);put(SYNCFRAME,0);put(PATH,z.path);
 put(RANGE,z.range);put(CLOSEST,z.nearM);put(DOP,z.dop);put(PAN,z.width);put(AIR,z.loss);
 put(PASSAT,z.pass);put(BEND,z.curve);put(REV,0);put(SOLO,2);put(FXOFF,1);
 put(DUCK,0);put(BALANCE,50);put(FADEINP,1);put(FADEOUTP,2);
 // Leave authored material intact in natural mode. Motion still drives Doppler.
 put(i+TYPE,naturalSource?6:7);put(i+KEY,naturalSource?0:z.key);
 put(i+SWEEP,naturalSource?0:z.glide);put(i+CUT,naturalSource?20000:z.cut);
 if(naturalSource)put(DOP,min(z.dop,38));
 put(i+ATT,z.attack);put(i+DEC,16);put(i+SUS,88);put(i+REL,z.release);
 put(i+MUTE,0);put(i+OFFSET,0);put(i+FLIP,0);put(i+VOL,0);put(i+POS,0);put(i+RES,100);
 request=7;
 }
 void draw(HDC h,int mx=-1,int my=-1,bool click=false);
};

const int W=950,H=662;
const COLORREF bg=RGB(25,27,30),panel=RGB(34,37,42),cell=RGB(49,53,60),white=RGB(231,237,244),quiet=RGB(177,186,196),mint=RGB(131,207,196),gold=RGB(255,184,121);
wstring ws(string t){return wstring(t.begin(),t.end());}
void Studio::draw(HDC h,int mx,int my,bool click){
 auto v=snap();
 auto rect=[&](int x,int y,int w,int ht,COLORREF c){if(w!=W)item(x,y,w,ht,c);};
 auto txt=[&](int x,int y,int w,wstring t,COLORREF c=white,int f=0,int align=DT_LEFT){item(x,y,w,26,c,f,align,t.c_str());};
 auto hot=[&](int x,int y,int w,int d){return click&&mx>=x&&mx<x+w&&my>=y&&my<y+d;};
 auto btn=[&](int x,int y,int w,wstring s,bool lit=false,COLORREF c=mint){rect(x,y,w,26,lit?c:cell);txt(x,y,w,s,lit?bg:white,1,DT_CENTER);return hot(x,y,w,26);};
 auto menu=[&](const char*const* names,int count,int cur){
 HMENU m=CreatePopupMenu();for(int i=0;i<count;i++)AppendMenuW(m,MF_STRING|(i==cur?MF_CHECKED:0),i+1,ws(names[i]).c_str());
 POINT pt{};GetCursorPos(&pt);ReleaseCapture();int k=TrackPopupMenu(m,TPM_RETURNCMD|TPM_NONOTIFY,pt.x,pt.y,0,wnd,nullptr);DestroyMenu(m);return k-1;};
 auto slider=[&](int x,int y,int w,int i,const wchar_t*label=nullptr){
 auto z=info(i);double a=v[i];double f=(a-z.lo)/(z.hi-z.lo);
 txt(x,y,w-42,label?wstring(label):i==TIME&&(v[SYNCBEAT]||v[SYNCFRAME])?L"Sync ms":i==TIME?L"时长 ms":i==RANGE?L"距离 m":i==CLOSEST?L"最近 m":i==DOP?L"多普勒 %":i==PAN?L"宽度 %":i==AIR?L"空气衰减 %":i>=GRANBASE&&i<CURVEBASE&&(i-GRANBASE)%GS==SCANSTART?L"取样起点 %":i>=GRANBASE&&i<CURVEBASE&&(i-GRANBASE)%GS==SCANEND?L"取样终点 %":ws(z.name),quiet);if(i==TIME)a=lengthMs(v);wchar_t b[30];swprintf_s(b,abs(a)>=100||z.step?L"%.0f":L"%.1f",a);txt(x+w-43,y,43,b,white,1,DT_RIGHT);
 if(i==TIME)f=sat((a-z.lo)/(z.hi-z.lo));rect(x,y+28,w,4,cell);rect(x,y+28,int(f*w),4,mint);
 if(hot(x,y,w,39)||(mx!=-1&&drag==i)){drag=i;if(i==TIME)put(SPEEDP,100);if(i==TIME||i==SPEEDP){put(SYNCBEAT,0);put(SYNCFRAME,0);}put(i,z.lo+sat(double(mx-x)/w)*(z.hi-z.lo));}};
 auto toggle=[&](int x,int y,int w,int i,wstring t){if(btn(x,y,w,t,v[i]!=0))put(i,!v[i]);};
 rect(0,0,W,H,bg);if(btn(16,14,112,L"Whoosh 预设",page==6))page=6;
 toggle(134,14,82,CENTERED,L"声像居中");
 if(btn(222,14,131,(profile>=0?wstring(L"其他预设"):ws(sounds[patch]))+L"  +")){int chosen=menu(sounds,6,patch);if(chosen>=0){profile=-1;patch=chosen;auto original=v;preset(v,patch);
 if(original[at(1,TYPE)]>=4&&media[1]){
 for(int j=0;j<8;j++)for(int k=0;k<STRIDE;k++)
 if(j==1||original[at(j,LOCK)]||original[at(j,TYPE)]>=4||k==MUTE)v[at(j,k)]=original[at(j,k)];
 v[SOLO]=original[SOLO];for(int k=OLDN;k<N;k++)v[k]=original[k];}
 apply(v);notice=L"Factory preset loaded. Save custom edits before switching.";}}
 if(btn(360,14,64,L"读取"))file(1);if(btn(430,14,64,L"保存"))file(2);
 if(btn(508,14,52,L"随机")){vary(v,seed);apply(v);}
 if(btn(563,14,57,L"进阶",advanced>=0))advanced=advanced>=0?-1:0;
 if(btn(628,14,106,L"试听",true))play();
 if(btn(750,14,57,to_wstring(batch)+L" x"))batch=batch==1?5:batch==5?10:batch==10?20:1;
 if(btn(814,14,120,L"导出 WAV",true,gold))exportFiles();
 bool multi=whoosh_print::layered(v);
 auto titleFor=[&](int j){return ws(multi?whoosh_print::layerNames[j]:slots[j]);};
 rect(16,54,285,363,panel);
 if(multi){
  if(btn(27,60,76,L"换一组",false,mint))request=10;
  if(btn(106,60,99,autoLayers?L"自动配层 ✓":L"自动配层",autoLayers,mint)){
   autoLayers=!autoLayers;needsLayers=autoLayers;++layerRevision;
   request=autoLayers?10:11;
  }
 }
 else txt(28,62,174,L"声音分层",mint,1);txt(212,62,80,L"独听  锁定",quiet);
 for(int j=0;j<8;j++){
 int y=98+j*38+(j>=4?8:0);bool lit=j==sel;auto c=j<4?mint:gold;
 if(j==4)rect(29,y-10,258,1,cell);
 if(btn(27,y,87,titleFor(j),lit,c)){sel=j;poolInfo.clear();}
 txt(120,y,67,whoosh_print::layered(v)&&j!=1&&matched[j]?L"匹配":multi&&j!=1&&!assigned[j]&&media[j]==media[1]?L"同源":v[at(j,TYPE)]>=4&&!atomic_load(&media[j])?L"No file":ws(osc[int(v[at(j,TYPE)])]),quiet);
 if(btn(187,y,30,L"M",v[at(j,MUTE)],gold)){
  put(at(j,MUTE),!v[at(j,MUTE)]);
  if(whoosh_print::layered(v)||(j==1&&media[1]&&(whoosh_print::accentsEnabled(v)||auditionBus(v)||auditionBus(snap()))))request=7;
 }
 if(btn(221,y,30,L"S",v[SOLO]==j+1)){put(SOLO,v[SOLO]==j+1?0:j+1);if(whoosh_print::layered(v))request=7;}
 toggle(255,y,32,at(j,LOCK),L"L");}
 if(advanced<0){
 rect(313,54,325,363,panel);
 if(page==1&&editingCurve){
  int base=curveBase(sel);
  bool locked=v[at(sel,LOCK)]!=0;
  txt(326,62,115,titleFor(sel)+L" · 音量",mint,1);
  if(btn(444,62,82,locked?L"已锁定":v[base]?L"已启用":L"已旁通",v[base])&&!locked)put(base,!v[base]);
  if(btn(532,62,92,L"返回波形")){editingCurve=false;trajectory=false;}
  constexpr int x0=339,y0=130,w=272,h=156;
  rect(327,99,297,206,bg);
  for(int k=0;k<=4;k++){
   rect(x0+w*k/4,y0,1,h,cell);rect(x0,y0+h*k/4,w,1,cell);
  }
  int pass=x0+int(w*v[PASSAT]/100+.5);
  rect(pass,y0,2,h,gold);
  int lastY=y0+h-int(h*curveGain(v,sel,0)+.5);
  for(int x=1;x<=w;x++){
   int y=y0+h-int(h*curveGain(v,sel,x/double(w))+.5);
   rect(x0+x-1,min(y,lastY)-1,2,abs(y-lastY)+2,v[base]?mint:quiet);lastY=y;
  }
  if(head>=0)rect(x0+int(head*w),y0,1,h,white);
  double nearest=121;
  for(int k=0;k<5;k++){
   int x=x0+int(knot(v,sel,k)*w+.5),y=y0+h-int(v[base+1+k]*h*.01+.5);
   rect(x-5,y-5,11,11,k==handle?gold:white);rect(x-3,y-3,7,7,bg);
   double dist=(mx-x)*(mx-x)+(my-y)*(my-y);
   if(click&&!locked&&dist<nearest){handle=k;nearest=dist;}
  }
  if(mx!=-1&&handle>=0&&!locked){
   int k=handle;
   if(k>0&&k<4){
    double low=knot(v,sel,k-1)*100+3,high=knot(v,sel,k+1)*100-3;
    if(low<=high)put(base+5+k,clamp(100.*(mx-x0)/w,low,high));
   }
   put(base+1+k,100.*(y0+h-my)/h);put(base,1);
  }
  wchar_t label[96];
  if(handle>=0)swprintf_s(label,L"%.0f ms    ·    %.1f %%",lengthMs(v)*knot(v,sel,handle),v[base+1+handle]);
  else swprintf_s(label,L"过点 %.0f ms    /    总长 %.0f ms",lengthMs(v)*v[PASSAT]*.01,lengthMs(v));
  txt(329,99,292,label,gold,1,DT_CENTER);
  txt(329,306,292,L"拖动节点调整时间与音量 · 橙线为过点",quiet,0,DT_CENTER);
  const wchar_t*shapes[]={L"渐入",L"过点",L"渐出",L"复位"};
  const double levels[][5]={{0,38.26834,70.71068,92.38795,100},{0,45,100,45,0},{100,92.38795,70.71068,38.26834,0},{100,100,100,100,100}};
  for(int m=0;m<4;m++)if(btn(328+74*m,340,69,shapes[m])&&!locked){
   for(int k=0;k<5;k++)put(base+1+k,levels[m][k]);
   double pivot=m==3?50:v[PASSAT];
   put(base+6,pivot*.5);put(base+7,pivot);put(base+8,(100+pivot)*.5);put(base,m!=3);
  }
  txt(329,376,292,L"选左侧切换分层 · 曲线叠加到原音量",quiet,0,DT_CENTER);
 }else{
 if(btn(326,62,63,L"试听波形",!trajectory))trajectory=false;
 if(btn(392,62,63,L"运动路线",trajectory))trajectory=true;
 if(btn(462,62,105,ws(motion[int(v[PATH])]))){int k=menu(motion,8,int(v[PATH]));if(k>=0){put(PATH,k);trajectory=true;}}
 toggle(573,62,51,REV,L"反向");
 rect(329,99,293,168,bg);
 if(!trajectory){
 if(seconds>0){
 double top=*max_element(bins.begin(),bins.end());
 int mark=334+int(280*marker);
 rect(334,183,280,1,cell);
 for(int k=0;k<140;k++){
 int h=int(51*bins[k]/max(top,1.e-9)+.5);
 if(h)rect(334+2*k,183-h,2,h*2,k<140*marker?mint:RGB(143,179,225));}
 rect(mark,129,2,108,gold);
 if(head>=0)rect(334+int(280*head),129,2,108,white);
 txt(334,101,280,L"上次试听   ·   橙线为过点 "+to_wstring(int(marker*seconds*1000+.5))+L" ms",gold,1,DT_CENTER);
 txt(335,238,85,L"0 ms",quiet);
 txt(405,238,140,L"高度表示峰值",quiet,0,DT_CENTER);
 txt(537,238,78,to_wstring(int(seconds*1000+.5))+L" ms",quiet,0,DT_RIGHT);
 }else{
 txt(334,146,280,L"选中 WAV 后点击试听",mint,1,DT_CENTER);
 txt(334,184,280,L"这里显示合成结果，橙线标记过点",quiet,0,DT_CENTER);}
 }else{
 for(int i=-2;i<=2;i++){rect(475+65*i,100,1,165,cell);rect(329,183+36*i,293,1,cell);}
 auto point=[&](double t){auto b=route(v,t);return POINT{LONG(475+132*b.x),LONG(183-74*b.y)};};
 auto last=route(v,0);for(int k=1;k<=160;k++){auto p=route(v,k/160.);
 double dx=(p.x-last.x)*132,dy=(p.y-last.y)*74;
 int n=max(1,int(ceil(max(abs(dx),abs(dy)))));
 for(int b=0;b<n;b++)item(474+132*last.x+dx*b/n,182-74*last.y-dy*b/n,2,2,mint);
 last=p;}
 rect(471,179,9,9,white);auto ap=point(head<0?0:head.load());rect(ap.x-5,ap.y-5,11,11,gold);
 if(v[PATH]==7){for(int k=0;k<5;k++){int x=475+132*v[XY+2*k],y=183-74*v[XY+2*k];rect(x-5,y-5,10,10,mint);if(hot(x-10,y-10,20,20))node=k;}
 if(mx!=-1&&node>=0){put(XY+node*2,(mx-475)/132.);put(XY+node*2+1,(183-my)/74.);}}
 if(v[PATH]!=7){txt(333,100,280,L"橙色是声源   ·   白色是你",quiet,0,DT_CENTER);}
 }
 slider(329,276,138,TIME);slider(483,276,138,RANGE);slider(329,321,138,CLOSEST);slider(483,321,138,DOP);slider(329,366,138,PAN);slider(483,366,138,AIR);
 }
 rect(650,54,284,363,panel);txt(664,62,130,L"编辑   "+titleFor(sel),mint,1);
 int i=at(sel,0);bool aux=whoosh_print::layered(v)&&sel!=1;
 if(aux){if(btn(800,62,119,L"恢复同源")&&!v[i+LOCK]){setAudio(sel,media[1],bank.path[1]);put(i+TYPE,4);put(i+MUTE,0);put(adv(sel,CURRENT),0);request=7;}}
 else if(btn(800,62,119,(v[i]==7?wstring(L"适配时长"):v[i]==6?wstring(L"纯净直读"):ws(osc[int(v[i])]))+L"  +")){int k=menu(osc,9,int(v[i]));if(k>=0)put(i,k);}
 if(btn(664,99,93,L"载入 WAV")&&!v[i+LOCK])file(0);
 toggle(762,99,74,i+FLIP,L"反向");if(btn(841,99,78,L"随机")){vary(v,seed,sel);apply(v);}
 wstring path=bank.path[sel];txt(664,128,256,path.empty()?L"可加入波形选区":path.substr(path.find_last_of(L"\\/")+1),quiet);
 int items[]={VOL,KEY,SWEEP,CUT,ATT,DEC,SUS,REL,GR,OFFSET,POS,RES};
 if(aux){
  for(int k=0;k<4;k++)slider(664+(k%2)*133,152+k/2*43,121,i+items[k==2?4:k==3?9:k]);
  if(sel>=4){slider(664,243,245,i+POS,L"落点 % · 50 为过点");slider(664,290,121,DUCK);slider(797,290,121,RECOVER);}
  txt(664,354,250,L"独立 WAV 可点恢复同源重新跟随",quiet);
 }else for(int k=0;k<12;k++)slider(664+(k%2)*133,152+k/2*43,121,i+items[k]);
 }else{
  rect(313,54,621,363,panel);
  const wchar_t*tabs[]={L"材质",L"混合",L"运动",L"颗粒 / 撞击",L"素材池",L"调制"};
  for(int k=0;k<6;k++)if(btn(325+100*k,64,96,tabs[k],advanced==k))advanced=k;
  auto knob=[&](int col,int row,int p,const wchar_t*title){
   slider(332+300*col,145+row*50,275,p,title);
  };
  auto hint=[&](int y,wstring t){txt(327,y,591,t,quiet,0,DT_CENTER);};
  int i=at(sel,0),b=adv(sel,0);
  if(advanced==0){
   if(btn(330,104,186,L"重型掠过 · Clean",v[at(1,TYPE)]==8))powerPass();
   toggle(526,104,184,ADAPT,L"随素材调整");
   if(btn(720,104,190,L"恢复固定音色")){
    put(ADAPT,0);for(int p:{CHARACTER,FORCE,WEIGHT,SHARP})put(p,50);
   }
   knob(0,0,CHARACTER,L"Character · 原声保留");knob(1,0,FORCE,L"过点力度");
   knob(0,1,WEIGHT,L"低频重量");knob(1,1,SHARP,L"高频锐度");
   knob(0,2,MASS,L"Mass · 质量 %");
   txt(636,251,270,L"轻快  →  厚重",quiet,0,DT_CENTER);
   if(btn(330,285,190,L"载入参考 WAV")){
    wchar_t buf[32768]={};OPENFILENAMEW of{sizeof(of)};of.hwndOwner=wnd;of.lpstrFile=buf;
    of.nMaxFile=32768;of.lpstrFilter=L"WAV\0*.wav\0\0";of.Flags=OFN_FILEMUSTEXIST|OFN_EXPLORER|OFN_NOCHANGEDIR;
    if(GetOpenFileNameW(&of)){
     wstring path=buf;
     if(useGuide(readwav(buf),path.substr(path.find_last_of(L"\\/")+1))&&media[1]&&whoosh_print::accentsEnabled(v))request=7;
    }
   }
   if(btn(529,285,195,L"当前 Body 作参考")){
    if(useGuide(media[1],L"Body")&&whoosh_print::accentsEnabled(v))request=7;
   }
   if(btn(734,285,176,L"清除参考",guide!=nullptr)){
    guide.reset();guideLabel.clear();guideError.clear();if(media[1]&&whoosh_print::accentsEnabled(v))request=7;
   }
   if(guide){
    auto m=effective();
    hint(325,L"参考 · "+guideLabel.substr(0,20)+L"  "+to_wstring(int(guide->duration+.5))+L" ms   过点 "+to_wstring(int(guide->pass*100+.5))+L"%");
    hint(360,!guideError.empty()?guideError:!whoosh_print::accentsEnabled(m)?L"选择重型掠过，原声保留需低于 100":L"本次匹配 · 输出 "+to_wstring(int(lengthMs(m)+.5))+L" ms · 帧或节拍同步优先");
   }else{
    hint(325,guideError.empty()?L"参考匹配 · 提取时长、过点、动态、音色变化和声像":guideError);
    hint(360,L"重型掠过 · 四路运动音源 + 四路撞击 · 参考仅本次会话有效");
   }
   if((whoosh_print::accentsEnabled(v)||auditionBus(v))&&v[at(1,MUTE)])hint(386,L"Body 已静音 · 其余分层独立输出");
  }else if(advanced==1){
   const wchar_t*modes[]={L"固定",L"波形",L"随机"};
   for(int k=0;k<3;k++)if(btn(330+k*111,104,105,modes[k],v[BLEND]==k))put(BLEND,k);
   toggle(665,104,120,NORMALMIX,L"能量归一");toggle(791,104,125,ROTATE,L"轮换起点");
   knob(0,0,DEPTH,L"混合深度 %");knob(1,0,CYCLES,L"周期数");
   knob(0,1,FIRST,L"起始层");knob(1,1,AUTOPHASE,L"初始相位 %");
   if(v[BLEND]==1){knob(0,2,SHAPE,L"波形形状");knob(1,2,INERTIA,L"惯性 ms");}
   if(v[BLEND]==2){
    knob(0,2,CONTRAST,L"对比度");knob(1,2,SMOOTHING,L"平滑 ms");
    knob(0,3,RANDOMHZ,L"速率 Hz · 0 跟随周期");
    if(btn(632,300,275,L"跟随周期"))put(RANDOMHZ,0);
   }
   hint(367,L"前四层至少同时启用两层，取消独听后可听到交叉变化");
  }else if(advanced==2){
   toggle(330,104,189,LINKDIST,L"速度联动最近距离");
   txt(526,105,236,L"实际时长  "+to_wstring(int(lengthMs(v)+.5))+L" ms",quiet,0,DT_CENTER);
   if(btn(769,104,145,L"原速"))put(SPEEDP,100);
   knob(0,0,SPEEDP,L"速度 %");knob(1,0,AMPLITUDE,L"距离衰减强度 %");
   knob(0,1,RANGE,L"行程 m");knob(1,1,CLOSEST,L"最近距离 m");
   knob(0,2,DOP,L"多普勒 %");knob(1,2,AIR,L"空气衰减 %");
   knob(0,3,PASSAT,L"过点 %");knob(1,3,BEND,L"加减速");
   hint(367,L"拖动速度会解除帧和节拍同步，直接拖动时长会恢复原速");
  }else if(advanced==3){
   if(v[i+LOCK])hint(196,L"当前层已锁定 · 点击左侧 L 解锁");
   else if(sel<4){
    if(multi)slider(332,103,186,CLOUD,L"颗粒混合 %");else if(btn(330,104,189,L"使用颗粒",v[i]==5)){if(media[sel]){put(i,5);put(i+MUTE,0);}else request=6;}
    toggle(531,104,180,b+FREEZEG,L"冻结位置");
    if(btn(722,104,190,L"恢复正向扫描")){put(b+FREEZEG,0);put(b+SCANRATE,1);}
    knob(0,0,b+FRPOS,L"冻结位置 %");knob(1,0,b+SCANRATE,L"扫描速度 ×");
    knob(0,1,b+SIZEVAR,L"粒长随机 ± %");knob(1,1,i+GR,L"粒长 ms");
    knob(0,2,grain(sel,DENSITY),L"密度");knob(1,2,grain(sel,JITTER),L"位置抖动 ms");
    hint(322,L"负值反向扫描 · 冻结后仍保留颗粒抖动");
    hint(365,L"选择左侧后四层可调整撞击随机");
   }else{
    if(btn(330,104,274,L"未锁定撞击对齐过点")){
     for(int j=4;j<8;j++)if(!v[at(j,LOCK)])put(at(j,POS),(multi?50.:v[PASSAT])-v[IMPACTSHIFT]);
    }
    if(btn(632,104,275,L"清零本层随机"))for(int k:{HITMS,HITST,HITDB})put(b+k,0);
    knob(0,0,b+HITMS,L"时间 ± ms");knob(1,0,b+HITST,L"音高 ± st");
    knob(0,1,b+HITDB,L"音量 ± dB");knob(1,1,i+POS,L"位置 %");
    if(multi)knob(0,2,i+REL,L"全频释放 %");
    hint(306,L"批量从第二条开始变化 · 在撞击与避让页可调整全局偏移");
   }
  }else if(advanced==5){
   if(!multi)hint(190,L"在设计页选择重型掠过后即可使用多层调制");
   else{
    const wchar_t* mode[]={L"阻尼 · 接近",L"阻尼 · 窄峰",L"阻尼 · 单向"};
    if(btn(330,104,186,mode[int(v[DAMPSTYLE])]))put(DAMPSTYLE,(int(v[DAMPSTYLE])+1)%3);
    toggle(530,104,181,WHOLEHIT,L"独立撞击全频");
    if(btn(722,104,190,L"恢复调制默认"))for(int p=CLOUD;p<N;p++)put(p,info(p).def);
    knob(0,0,LFOA,L"A 速率 Hz");knob(1,0,LFOB,L"B 速率 Hz");
    knob(0,1,MODPITCH,L"A → 粒音高 st");knob(1,1,MODWIDTH,L"B → 粒声像 %");
    knob(0,2,MODCOLOR,L"A → 亮度 %");knob(1,2,MODGAIN,L"B → 振幅 %");
    knob(0,3,CLOUD,L"颗粒混合 %");knob(1,3,CROSSDUCK,L"分频避让 %");
    knob(0,4,ASYMMETRY,L"速度不对称 %");knob(1,4,MASS,L"Mass · 质量 %");
   }
  }else{
   auto&list=pool[sel];int current=min(int(v[b+CURRENT]),int(list.size()));
   bool lock=v[i+LOCK]!=0;
   const wchar_t*methods[]={L"固定",L"顺序",L"随机",L"不重复",L"权重"};
   for(int k=0;k<5;k++)if(btn(327+k*91,105,86,methods[k],v[b+PICK]==k)&&!lock)put(b+PICK,k);
   if(btn(783,105,136,L"添加 WAV…")&&!lock)addCandidates();
   for(int k=0;k<=int(list.size());k++){
    wstring path=k?list[k-1]:bank.path[sel];
    wstring title=(k?to_wstring(k+1):L"主")+L"  "+path.substr(path.find_last_of(L"\\/")+1);
    if(btn(328+198*(k%3),147+35*(k/3),191,title.substr(0,21),current==k)&&!lock){
     put(b+CURRENT,k);request=7;
    }
   }
   if(!lock){
    slider(332,296,275,b+PROB+current,L"所选素材权重");
    if(current&&btn(633,300,274,L"从池中移除")){
     list.erase(list.begin()+current-1);
     for(int k=current;k<11;k++)put(b+PROB+k,v[b+PROB+k+1]);
     put(b+PROB+11,50);put(b+CURRENT,0);poolInfo.clear();
    }
   }
   hint(342,lock?L"当前层已锁定":poolInfo.empty()?L"每层最多 12 条 · 第一条使用当前选择":poolInfo);
   hint(376,L"选择左侧分层编辑各自的素材池 · 保存预设只记录路径");
  }
 }
 int i=at(sel,0);
 rect(16,425,918,121,panel);
 const wchar_t* names[]={L"撞击时间线",L"声源混合",L"素材取样与颗粒",L"速度与同步",L"撞击与避让",L"后期效果"};
 for(int k=0;k<6;k++)if(btn(26+150*k,430,144,names[k],page==k))page=k;
 auto control=[&](int col,int row,int p){slider(29+150*col,458+row*42,136,p);};
 auto key=[&](int col,int row,wstring name,bool on){return btn(29+150*col,464+row*42,136,name,on);};
 if(page==6){
 const wchar_t*labels[]={L"刀剑  430 ms",L"布料  820 ms",L"拳脚  285 ms",L"魔法  1200 ms",L"飞行物  1450 ms"};
 for(int k=0;k<5;k++)if(key(k,0,labels[k],profile==k))design(k);
 if(key(5,0,L"调参自动试听",autoHear))autoHear=!autoHear;
 if(key(0,1,L"批量微变",microBatch))microBatch=!microBatch;
 if(key(1,1,naturalSource?L"原声优先":L"设计模式",naturalSource))naturalSource=!naturalSource;
 if(key(2,1,L"重型掠过 · Clean",v[at(1,TYPE)]==8))powerPass();
 bool clean=key(3,1,L"纯净直读",v[at(1,TYPE)]==6);if(key(4,1,L"适配时长",v[at(1,TYPE)]==7)||clean){
 if(!media[1])request=6;else if(v[at(1,LOCK)])request=8;
 else {put(at(1,TYPE),clean?6:7);put(at(1,MUTE),0);put(SOLO,2);sel=1;request=7;}}
 if(key(5,1,multi?L"返回手动模式":L"取消独听 + 开后期",false)){if(multi)put(at(1,TYPE),6);put(LAYERED,0);put(SOLO,0);put(FXOFF,0);request=7;}
 }else if(page==0){

 for(int k=0;k<=10;k++)rect(39+87*k,470,1,60,cell);
 rect(39,498,870,2,quiet);
 double shift=multi?v[PASSAT]-50.+v[IMPACTSHIFT]:0.;
 for(int j=4;j<8;j++){
  int x=39+int(870*clamp(v[at(j,POS)]+shift,0.,99.)/100);
  COLORREF c=v[at(j,MUTE)]?quiet:gold;
  rect(x,475,2,49,c);
  int left=clamp(x+(j<6?-86:2),25,836);
  if(btn(left,j%2?504:470,84,titleFor(j),sel==j,c)){sel=j;if(!v[at(j,LOCK)]){grab=j;grabOffset=mx-x;}}
 }
 if(mx!=-1&&!click&&grab>=4&&!v[at(grab,LOCK)])put(at(grab,POS),(mx-grabOffset-39)*100./870-shift);
 if(head>=0)rect(39+int(870*head),468,2,64,mint);
 double pass=v[PASSAT]*.01;rect(39+int(870*pass),462,2,8,mint);
 }else if(page==1){
 const wchar_t*modes[]={L"固定",L"轮流淡入淡出",L"随机交叉"};
 for(int k=0;k<3;k++)if(key(k,0,modes[k],v[BLEND]==k))put(BLEND,k);
 control(3,0,DEPTH);control(4,0,CYCLES);control(5,0,AUTOPHASE);
 control(0,1,FIRST);if(key(1,1,L"批量轮换",v[ROTATE]))put(ROTATE,!v[ROTATE]);
 if(key(2,1,L"同源四层",false)){
 if(multi){for(int j:{0,2,3})if(!assigned[j]&&pool[j].empty()&&!v[at(j,LOCK)]&&(!media[j]||matched[j]||media[j]==media[1])){setAudio(j,media[1],bank.path[1]);put(at(j,TYPE),4);put(at(j,MUTE),0);put(adv(j,CURRENT),0);}request=5;}else
 if(media[1]){
 if(!v[at(1,LOCK)]){put(at(1,MUTE),0);put(at(1,TYPE),6);}
 for(int j:{0,2,3})if(!assigned[j]&&pool[j].empty()&&!v[at(j,LOCK)]&&(!media[j]||media[j]==media[1])){
 setAudio(j,media[1],bank.path[1]);
 if(naturalSource){
  // Phase-locked copies: vary timing of the envelopes, never the sample clocks.
  put(at(j,TYPE),6);put(at(j,MUTE),0);
  for(int f:{KEY,SWEEP,FLIP,POS,RES,OFFSET})put(at(j,f),v[at(1,f)]);
  for(int f:{SCANSTART,SCANEND})put(grain(j,f),v[grain(1,f)]);
  put(at(j,CUT),j==0?19000:j==2?1800:8200);
  put(at(j,ATT),j==0?14:j==2?32:55);put(at(j,REL),j==0?65:j==2?44:18);
  put(at(j,VOL),j==2?-14:-18);
  continue;
 }
 put(at(j,TYPE),5);put(at(j,MUTE),0);put(at(j,KEY),j==0?7:j==2?-7:12);
 put(at(j,VOL),j==3?-21:-16);put(at(j,GR),j==0?23:j==2?68:34);put(grain(j,JITTER),12+j*5);put(at(j,FLIP),j==3);}
 put(LAYERED,0);put(BLEND,1);put(DEPTH,30);put(FIRST,1);put(SOLO,0);request=5;
 }else request=6;}
 if(key(3,1,L"分层曲线",editingCurve))editingCurve=!editingCurve;
 control(4,1,FADEINP);control(5,1,FADEOUTP);
 }else if(page==2){
 int base=grain(sel,0);
 if(btn(29,464,67,L"纯净直读",v[i]==6)&&media[sel])put(i,6);
 if(btn(99,464,66,sel>=4?L"单次":L"循环",v[i]==4)&&media[sel])put(i,4);
 if(btn(179,464,66,sel>=4?L"撞击":L"颗粒",multi?v[CLOUD]>0:v[i]==5)&&media[sel]){if(multi||sel>=4)advanced=3;else put(i,5);}
 if(btn(248,464,67,L"适配时长",v[i]==7)&&media[sel])put(i,7);
 control(2,0,base+DENSITY);control(3,0,base+JITTER);control(4,0,base+PVAR);control(5,0,base+SPREAD);
 control(0,1,base+SCANSTART);control(1,1,base+SCANEND);
 if(key(2,1,L"恢复整段",false)){put(base+SCANSTART,0);put(base+SCANEND,100);put(i+OFFSET,0);}
 if(media[sel]){
 auto&a=*media[sel];int size=int(a.v.size());
 for(int k=0;k<146;k++){double peak=0;for(int m=0;m<48;m++)peak=max(peak,a.peakAt(int((k+m/48.)*size/146)));
 int ht=1+int(16*sqrt(min(1.,peak)));
 rect(614+2*k,520-ht,2,ht*2,k>=v[base+SCANSTART]*1.46&&k<v[base+SCANEND]*1.46?mint:cell);}
 txt(478,506,132,L"原声 · 绿区取样",quiet,0,DT_CENTER);
 }else txt(480,504,425,L"选择带 WAV 的层，或点「加入当前层」",quiet,0,DT_CENTER);
 }else if(page==3){
 control(0,0,PASSAT);control(1,0,BEND);
 if(key(2,0,L"过点居中",false)){put(PASSAT,50);put(BEND,0);}
 if(key(3,0,L"锁定轨迹",v[LOCKPATH]))put(LOCKPATH,!v[LOCKPATH]);
 control(4,0,FADEINP);control(5,0,FADEOUTP);
 if(key(0,1,L"节拍定长",v[SYNCBEAT])){put(SYNCBEAT,!v[SYNCBEAT]);put(SYNCFRAME,0);}
 control(1,1,TEMPO);control(2,1,BEATS);
 if(key(3,1,L"帧数定长",v[SYNCFRAME])){put(SYNCFRAME,!v[SYNCFRAME]);put(SYNCBEAT,0);}
 control(4,1,FRAMERATE);control(5,1,FRAMECOUNT);
 }else if(page==4){
 control(0,0,BALANCE);control(1,0,DUCK);control(2,0,RECOVER);control(3,0,IMPACTSHIFT);control(4,0,IMPACTDETUNE);
 if(key(5,0,L"撞击直通",v[DIRECTBUS]))put(DIRECTBUS,!v[DIRECTBUS]);
 for(int j=4;j<8;j++)if(key(j-4,1,titleFor(j),sel==j))sel=j;
 if(key(4,1,L"对齐掠过点",false)){int j=sel<4?6:sel;if(!v[at(j,LOCK)])put(at(j,POS),(multi?50.:v[PASSAT])-v[IMPACTSHIFT]);}
 if(key(5,1,L"均匀分布",false)){put(IMPACTSHIFT,0);for(int j=4;j<8;j++)if(!v[at(j,LOCK)])put(at(j,POS),5+(j-4)*28);}
 }else{
 for(int k=0;k<11;k++)control(k%6,k/6,DLYMIX+k);
 if(key(5,1,L"旁通 · 保留限幅",v[FXOFF]))put(FXOFF,!v[FXOFF]);
 }
 rect(16,554,918,63,panel);
 if(btn(28,573,127,L"清空此层")&&!v[i+LOCK]){setAudio(sel,{},L"");put(i,0);put(i+MUTE,1);notice=L"Layer cleared and muted.";}
 if(btn(171,573,142,L"循环试听",repeat))repeat=!repeat;
 slider(333,562,148,LEVEL);txt(490,572,56,L"峰值",quiet);
 if(btn(676,573,111,L"纯净单层试听",v[SOLO]==2&&v[FXOFF]&&!v[curveBase(1)]&&v[at(1,TYPE)]==6)){
 if(!media[1])request=6;else if(v[at(1,LOCK)])request=8;else{
 put(SOLO,2);put(curveBase(1),0);put(at(1,TYPE),6);put(at(1,MUTE),0);put(at(1,OFFSET),0);
 put(FXOFF,1);put(BALANCE,50);put(DUCK,0);put(at(1,KEY),0);put(at(1,SWEEP),0);
 put(at(1,CUT),18000);put(at(1,VOL),0);trajectory=false;sel=1;request=7;}}
 rect(550,580,112,10,cell);double a=meter.load();rect(550,580,int(112*sat(1+log10(max(a,1e-6))/3)),10,a>=1?gold:mint);
 if(btn(803,573,116,L"打开目录"))request=4;

}

struct Job{Params v;array<Audio,8>a;U seed;int count;bool micro;Pools banks;whoosh_print::Guide guide;unsigned matchedMask=0;bool mixOnly=false;double balance=0.,impactAmount=-1.;int mode=-1;double movement=1.;whoosh_print::QuickMix quick;};
extern "C" {
Studio* okw_new(){try{return new Studio;}catch(...){return nullptr;}}
void okw_free(Studio*s){delete s;}
int okw_sel(Studio*s){return s->sel;}
bool okw_repeat(Studio*s){return s->repeat;}
bool okw_linked(Studio*s,int j){return !s->assigned[j]&&s->media[1]&&s->media[j]==s->media[1];}
// Compact, level independent material signature. Bound the work for long files.
bool okw_timbre(Audio*a,double*out){
 if(!a||!*a||!out)return false;
 const auto&w=**a;
 if(w.hz<8000||w.v.empty())return false;
 double e[4]{},peak=0,all=0;
 int len=int(w.v.size()),block=min(256,len),blocks=min(48,len/block);
 double alpha[3];
 for(int k=0;k<3;k++)alpha[k]=1.-exp(-6.283185307*(k==0?190.:k==1?950.:3700.)/w.hz);
 for(int b=0;b<blocks;b++){
  int start=blocks==1?0:int(double(len-block)*b/(blocks-1));
  double energy=0;
  for(int ch=0;ch<(w.side.empty()?1:2);ch++){
   auto&src=ch?w.side:w.v;
   double z[3]{};
   for(int i=start;i<start+block;i++){
    double x=src[i],last=0;energy+=x*x;
    for(int k=0;k<3;k++){
     z[k]+=alpha[k]*(x-z[k]);double y=z[k]-last;e[k]+=y*y;last=z[k];
    }
    e[3]+=(x-last)*(x-last);
   }
  }
  peak=max(peak,energy);all+=energy;
 }
 double total=e[0]+e[1]+e[2]+e[3];
 if(!(total>1e-12)||!std::isfinite(total))return false;
 for(int k=0;k<4;k++)out[k]=sqrt(e[k]/total);
 out[4]=sqrt(all/(peak*blocks));return true;
}
bool okw_body_timbre(Studio*s,double*out){return s&&okw_timbre(&s->media[1],out);}
double okw_contact_score(Audio*a,int j){
 if(!a||!*a||j<0||j==1||j>7)return -1.;
 try{
  if(j<4){
   const auto&w=**a;
   if(w.hz<8000||w.v.size()<size_t(w.hz/20))return -1.;
   double early=0,late=0,peak=0;
   for(size_t k=0;k<w.v.size();k++){
    double e=w.energyAt(int(k));peak=max(peak,e);
    (k<w.v.size()/2?early:late)+=e;
   }
   if(peak<1e-9)return -1.;
   auto m=analyse(w,0,int(w.v.size()));
   double tail=late/(early+late),air=sat(m.centroid/4600.);
   double density=sat((early+late)*22./(peak*w.v.size()));
   if(j==0)return .44*air+.32*density+.24*(1.-sat(m.tonality*4));
   if(j==2)return .42*sat(m.attacks*7)+.32*density+.26*(1.-abs(air-.48));
   return .46*sat(tail*2)+.32*sat(w.v.size()/(.75*w.hz))+.22*(1.-air);
  }
  return whoosh_print::probeContact(**a,0,int((*a)->v.size()),false,j).score;}
 catch(...){return -1.;}
}
bool okw_take_layers(Studio*s){
 bool take=s->needsLayers&&s->autoLayers&&whoosh_print::layered(s->snap());
 s->needsLayers=false;return take;
}
void okw_lane_path(Studio*s,int j,wchar_t*path){
 if(j>=0&&j<8)wcsncpy_s(path,1024,s->bank.path[j],_TRUNCATE);
}
bool okw_candidate(Studio*s,int j){
 return j>=0&&j<8&&j!=1&&!s->assigned[j]&&!s->par[at(j,LOCK)]&&!s->par[at(j,MUTE)]&&
  (s->media[j]==s->media[1]||s->matched[j])&&s->pool[j].empty();
}
uint64_t okw_layer_key(Studio*s,wchar_t*path){
 if(!whoosh_print::layered(s->snap())||!s->media[1])return 0;
 if(path)wcsncpy_s(path,1024,s->bank.path[1],_TRUNCATE);
 return s->layerRevision;
}
bool okw_locked(Studio*s,int j){return s->par[at(j,LOCK)]>0;}
void okw_busy(Studio*s,int i){s->progress=i;}
void okw_reset(Studio*s){s->head=-1;s->meter=0;}
void okw_wave(Studio*s,const float*b,float secs){
 copy_n(b,140,s->bins.begin());s->seconds=secs;s->marker=s->queued;
}
void okw_peak(Studio*s,float pk,float t){s->meter=pk;s->head=t;}
Audio* okw_read(const wchar_t*p){try{auto a=readwav(p);return a?new Audio(a):nullptr;}catch(...){return nullptr;}}
void okw_release(Audio*a){delete a;}
void okw_put(Studio*s,Audio*a,int j,const wchar_t*p){s->replaceWav(j,*a,p);if(j!=1&&s->par[LAYERED]){s->put(adv(j,CURRENT),0);}s->notice=L"Sample loaded. Select Grain to turn it into a texture.";}
void okw_match(Studio*s,Audio*a,int j,const wchar_t*p){
 if(okw_candidate(s,j)){okw_put(s,a,j,p);s->matched[j]=true;s->assigned[j]=false;}
}
Job* okw_snapshot(Studio*s,int preview){
 try{
 auto v=s->effective();bool multi=whoosh_print::layered(v);
 bool any=!multi&&whoosh_print::accentsEnabled(v);
 if(multi&&!s->media[1])return nullptr;
 if(any&&!s->media[1]&&!v[adv(1,CURRENT)])return nullptr;
 for(int j=0;j<8;j++)if((!multi||whoosh_print::lane(j))&&whoosh_print::audible(v,j)){
 if((multi||v[at(j,TYPE)]>=4)&&!s->media[j]&&!v[adv(j,CURRENT)])return nullptr;any=true;}
 if(!any)return nullptr;
 if(preview)s->queued=v[PASSAT]*.01;
 auto a=new Job{v,s->samples(),s->seed,preview?1:s->batch,s->microBatch,s->pool,s->guide};
 for(int k=0;k<8;k++)if(s->matched[k]&&s->pool[k].empty()&&!v[at(k,LOCK)])a->matchedMask|=1u<<k;
 a->mixOnly=preview!=0;if(!preview)noise(s->seed);return a;
 }catch(...){return nullptr;}}
// Build an isolated automatic pass from just the chosen material.
// Never consult the advanced sample pools or global layer matcher.
void okw_strike_source(Studio*s,int j,Audio* audio){
 if(j==1)s->quick=whoosh_print::QuickMix{};
 s->quick.strike[j]=*audio;
 s->quick.mask|=1u<<j;
}
Job* okw_quick(Studio*s,int preview,int pitch,int pan,int speed,int impact,int size=55,int offset=0,unsigned mask=0,
               int motion=100,int duck=4,int direction=0,int distance=165,int doppler=100,int curve=0,int duration=0,int fps=0){
 try{
  if(!s||!s->media[1])return nullptr;
  Studio u;u.autoLayers=false;
  okw_put(&u,&s->media[1],1,s->bank.path[1]);
  u.powerPass();
  u.put(FXOFF,1); // Quick presets generate sources. Mix processing belongs in REAPER.
  u.put(SPEEDP,clamp(speed,50,200));
  impact=clamp(impact,0,100);
  double movement=clamp(motion,0,100)*.01;
  if(!impact&&!movement)movement=.01;
  int mode=!impact?0:!movement?1:2;
  // Move the contact towards the beginning as the approach disappears.
  u.put(PASSAT,18.+30.*movement);
  double amount=clamp(impact,0,100)*.01;
  if(mode==1){
   u.put(FADEINP,1);u.put(FADEOUTP,9);
  }
  u.put(MASS,clamp(size,0,100));
  u.put(DUCK,0);u.put(RECOVER,42.+114.*amount);
  u.put(BALANCE,amount==0?50:25.+44.*amount);
  u.put(WEIGHT,30.+43.*amount);u.put(SHARP,34.+31.*amount);
  u.put(DEPTH,64);u.put(INERTIA,12.+size*.17);
  u.put(FIRST,3);u.put(BLEND,1);u.put(CYCLES,1.);
  u.put(at(1,SWEEP),-3.-size*.047);
  for(int j:{0,2,3,4,5,6,7}){
   if((mask&(1u<<j))&&s->media[j]){
    u.setAudio(j,s->media[j],s->bank.path[j]);u.matched[j]=true;
   }else if(mask&(j<4?0xdu:0xf0u))u.put(at(j,MUTE),1);
  }
  for(int j=0;j<8;j++){
   u.put(at(j,KEY),clamp(u.par[at(j,KEY)]+clamp(pitch,-12,12),-24.,24.));
   if(j>=4){
    if(impact<=0)u.put(at(j,MUTE),1);
    if(impact>0)u.put(at(j,VOL),u.par[at(j,VOL)]+14.*log10(clamp(impact,1,100)/50.)+(j==6?2.:j==5?-1.:0.));
   }
  }
  // A one-source automatic Hybrid shares its flight with Clean. Do not
  // create empty AirRip/Texture/Wake tracks in the exported project.
  if(mode==0||(mode==2&&!(mask&0xf0u)))
   for(int j:{0,2,3})if(!(mask&(1u<<j)))u.put(at(j,MUTE),1);
  if(mode==1){
   for(int j=0;j<8;j++)u.put(at(j,MUTE),j!=6);
  }else if(mode==2&&impact>0){
   for(int j=4;j<8;j++)if(!(mask&(1u<<j)))u.put(at(j,MUTE),j!=6);
  }
  auto job=okw_snapshot(&u,preview);
  if(!job)return nullptr;
  job->mode=mode;job->movement=movement;job->quick=s->quick;job->quick.duckDb=clamp(duck,0,12);
  job->impactAmount=amount;job->balance=clamp(pan,-100,100)*.01;job->count=1;
  setQuickTiming(job->v,motion,offset,duration,fps);
  if(mode!=1){
   job->quick.flight={clamp(direction,0,3),clamp(curve,-100,100),duration>0};
   job->v[CLOSEST]=clamp(distance,25,1200)/100.;
   job->v[DOP]=92.*clamp(doppler,0,150)/100.;
   // The layered path also reads the standard engine's movement controls.
   if(job->quick.flight.axial()){
    job->v[PATH]=direction==2?4:5;job->v[CENTERED]=1;
   }
  }
  return job;
 }catch(...){return nullptr;}
}
float okw_contact(Job*j){return float(clamp((j->v[PASSAT]+(j->mode==0?0.:j->v[IMPACTSHIFT]))*.01,0.,1.));}
int okw_render(Job*j,const wchar_t*path){
 unique_ptr<Job> ref(j);try{Studio temp;temp.render(path,j->count,j->v,j->a,j->seed,j->micro,j->banks,j->guide,j->matchedMask,j->mixOnly,j->balance,j->impactAmount,j->mode,j->movement,j->mode>=0?&j->quick:nullptr);return temp.progress==100?j->count:0;}catch(...){return 0;}}
void okw_dropjob(Job*j){delete j;}
void okw_follow(Studio*s,Audio*a,const wchar_t*p,int first){
 for(int j:{0,2,3,4,5,6,7})if(j<4&&!s->assigned[j]&&!s->par[LAYERED]&&s->media[1]&&s->media[j]==s->media[1]&&!s->par[at(j,LOCK)])s->setAudio(j,*a,p);
 s->sel=1;double mute=s->par[at(1,MUTE)];int ty=(int)s->par[at(1,TYPE)];okw_put(s,a,1,p);if(ty>=5)s->put(at(1,TYPE),ty);
 if(!first)s->put(at(1,MUTE),mute);
 if(first){
 for(int j=0;j<8;j++)s->put(at(j,MUTE),j!=1);
 s->put(SOLO,0);s->put(at(1,CUT),18000);s->put(at(1,VOL),0);
 s->put(at(1,SWEEP),0);s->put(at(1,ATT),22);s->put(at(1,REL),40);
 s->put(at(1,TYPE),6);
 }
 s->notice=L"";
}
int okw_draw(Studio*s,HWND owner,int op,int x,int y,const Item**out,int*count){
 try{
 s->wnd=owner;s->request=0;
 if(op==3){s->handle=-1;s->grab=0;s->node=-1;s->drag=-1;}
 if(op==1||op==2){auto before=s->snap();s->draw(nullptr,x,y,op==1);
 int j=s->sel;int g=grain(j,0);if(s->par[g+SCANSTART]>=s->par[g+SCANEND]){
 if(s->drag==g+SCANSTART)s->put(g+SCANEND,s->par[g+SCANSTART]+1);
 else s->put(g+SCANSTART,s->par[g+SCANEND]-1);}
 auto after=s->snap();
 for(int k=0;k<8;k++)if(before[at(k,LOCK)]!=after[at(k,LOCK)]||before[at(k,MUTE)]!=after[at(k,MUTE)]||
  before[adv(k,CURRENT)]!=after[adv(k,CURRENT)]){++s->layerRevision;break;}
 if(before[LAYERED]!=after[LAYERED]||before[at(1,TYPE)]!=after[at(1,TYPE)])++s->layerRevision;
 if(s->autoHear&&!s->request&&before!=s->snap())s->request=9;}
 s->items.clear();s->draw(nullptr);
 *out=s->items.data();*count=(int)s->items.size();return s->request;
 }catch(...){return -1;}
}
}
