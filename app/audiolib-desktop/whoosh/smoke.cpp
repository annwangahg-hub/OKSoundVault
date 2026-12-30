// Windows x64. Run in an empty disposable directory with assertions enabled.
#include "vault.cpp"
#include <cassert>
double render(Studio*s,Params v,bool mono=false){
 Voice z;z.start(v,s->samples(),48000,1);
 double sum=0;
 for(int k=0;k<z.total;k++){
 Frame stems[8]{},r=z.next(stems),t{};
 for(auto&f:stems){t.l+=f.l;t.r+=f.r;}
 assert(isfinite(r.l)&&isfinite(r.r)&&abs(t.l-r.l)<1e-9&&abs(t.r-r.r)<1e-9);
 assert(max(abs(r.l),abs(r.r))<=pow(10.,v[CEILING]/20)+1e-9);
 if(mono)assert(r.l==r.r);
 sum+=r.l*r.l+r.r*r.r;
 }
 return sum;
}
void testResampleQuality(){
 Sample w;w.hz=48000;
 for(int i=0;i<48000;i++)w.v.push_back(.5*sin(tau*17500*i/48000));
 for(double rate:{1.,1.5}){
  double sum=0;
  for(int i=0;i<19200;i++){
   double x=sampleAt(w,400.27+i*rate,rate,0,48000);sum+=x*x;
  }
  if(rate==1.)assert(abs(sum/2400.-1.)<.002);
  else assert(sum/2400.<1e-8);
 }
}
void testClean(){
 testResampleQuality();
 Studio s;Audio a=make_shared<Sample>();a->hz=48000;a->focus=.18;
 for(int i=0;i<48000;i++)a->v.push_back(.5*sin(tau*16900*i/48000)*exp(-i/24700.));
 okw_follow(&s,&a,L"tone.wav",1);
 assert(s.par[at(1,TYPE)]==6);
 auto v=s.snap();v[DOP]=0;v[at(1,KEY)]=12;v[at(1,SWEEP)]=0;
 // 16.9 kHz raised one octave must not fold back into the passband.
 v[at(1,TYPE)]=4;Voice z;z.start(v,s.samples(),48000,1);
 double sum=0;
 for(int i=0;i<18000;i++){auto f=z.next();if(i>=4000)sum+=f.l*f.l;}
 assert(sum/14000<1e-7);
 for(int i=0;i<48000;i++)a->v[i]=.5*sin(tau*431*i/48000)*exp(-i/24700.);
 v[at(1,KEY)]=0;v[at(1,TYPE)]=5;z.start(v,s.samples(),48000,1);
 double prev=0;
 for(int i=0;i<=z.total/2;i++){auto f=z.next();if(i==z.total/2)assert(abs(f.l-prev)<.01);prev=f.l;}
 // Reversing an excerpt must not read samples outside it.
 for(int i=0;i<48000;i++)a->v[i]=i>=4800&&i<14400?0.f:.3f;
 v[grain(1,SCANSTART)]=10;v[grain(1,SCANEND)]=30;v[at(1,FLIP)]=1;
 for(int type:{4,5,6,7}){v[at(1,TYPE)]=type;assert(render(&s,v)==0);}
 float peaks[140]{};peaks[63]=.63f;
 okw_wave(&s,peaks,.85f);assert(s.bins[63]==.63f&&s.seconds>0);
 s.draw(nullptr,416,70,true);assert(s.trajectory);
 s.draw(nullptr,340,70,true);assert(!s.trajectory);
 s.draw(nullptr,720,582,true);assert(s.request==7&&s.par[SOLO]==2&&s.par[FXOFF]);
 s.setAudio(1,a,L"new.wav");assert(s.seconds==0);
 puts("anti-alias, grain continuity, reversed selection, preview PASS");
}
void testFit(){
 Studio s;Audio a=make_shared<Sample>();a->hz=48000;
 for(int i=0;i<12000;i++)a->v.push_back(.35*sin(tau*440*i/48000));
 okw_follow(&s,&a,L"reference.wav",1);
 assert(s.page==6);
 for(int len:{97,3390,9600,12000,14667,48000,87649}){
 auto y=fitTime(*a,0,12000,len);
 assert(int(y->v.size())==len);
 if(len<3300)continue;
 int rising=0;double edge=0;
 for(int i=1;i<len;i++){
 assert(isfinite(y->v[i]));
 rising+=y->v[i]>0&&y->v[i-1]<=0;
 edge=max(edge,abs(double(y->v[i]-y->v[i-1])));}
 printf("%d frames, %.3f Hz, peak delta %.5f\n",len,48000.*rising/len,edge);
 assert(abs(48000.*rising/len-440)<48000./len+1.5);assert(edge<.05);}
 for(int k=0;k<5;k++){
 s.design(k);auto raw=s.snap();
 assert(raw[at(1,TYPE)]==6&&raw[at(1,KEY)]==0&&raw[at(1,SWEEP)]==0);
 assert(render(&s,raw)>0);
 }
 s.naturalSource=false;
 for(int k=0;k<5;k++){
 s.design(k);auto v=s.snap();assert(v[at(1,TYPE)]==7&&v[SOLO]==2&&s.request==7);
 assert(render(&s,v)>0);
 Voice z;z.start(v,s.samples(),48000,1);double mid[3]{};
 for(int i=0;i<z.total;i++){auto f=z.next();mid[i*3/z.total]+=f.l*f.l+f.r*f.r;}
 for(double m:mid)assert(m>.01);
 assert(s.media[1]==a&&a->v.size()==12000);}
 assert(dopplerRatio(0,80)==1&&dopplerRatio(-15,80)>1&&dopplerRatio(15,80)<1);
 s.put(at(1,LOCK),1);auto before=s.snap();s.design(0);assert(s.request==8&&s.snap()==before);
 puts("Fit, five profiles, locks and Doppler PASS");}
void testStereoBatch(){
 Studio s;
 for(auto path:{L"anti.wav",L"left.wav",L"silk.wav"}){
  Writer w;assert(w.open(path,24000));
  U seed=321;
  for(int i=0;i<24000;i++){
   double l=.25*noise(seed);
   assert(w.write({l,path[0]=='a'?-l:path[0]=='l'?0.:.16*noise(seed)}));
  }
  assert(w.close());
 }
 auto a=readwav(L"silk.wav");assert(a);
 okw_follow(&s,&a,L"silk.wav",1);s.design(1);s.batch=5;
 assert(CreateDirectoryW(L"micro",nullptr));
 assert(okw_render(okw_snapshot(&s,0),L"micro")==5);
 Voice original;original.start(s.snap(),s.samples(),48000,1);
 for(int i=1;i<=5;i++){
  auto mix=readwav((L"micro/0"+to_wstring(i)+L"_Mix.wav").c_str());
  auto stem=readwav((L"micro/0"+to_wstring(i)+L"_Body.wav").c_str());
  assert(mix&&stem&&mix->v==stem->v&&mix->side==stem->side);
  assert(mix->v.size()==original.total);
  Voice dry=original;double diff=0;
  for(int k=0;k<dry.total;k++){
   Frame f=dry.next();
   diff+=abs(f.l-mix->v[k]+mix->side[k])+abs(f.r-mix->v[k]-mix->side[k]);
  }
  assert(i==1?diff<.001:diff>.001);
 }
 for(auto path:{L"anti.wav",L"left.wav"}){
  auto wav=readwav(path);assert(wav);s.setAudio(1,wav,path);
  for(int ty=4;ty<=7;ty++)for(int rev:{0,1}){
   Params v=s.snap();v[PAN]=0;v[at(1,TYPE)]=ty;v[at(1,FLIP)]=rev;
   Voice z;z.start(v,s.samples(),48000,1);double e=0;
   for(int i=0;i<z.total;i++){auto x=z.next();e+=x.l*x.l;
    if(path[0]=='a')assert(abs(x.l+x.r)<1e-8);else assert(abs(x.r)<1e-8);}
   assert(e>1e-6);
  }
 }
 s.setAudio(1,a,L"silk.wav");s.put(at(1,LOCK),1);
 Voice x,y;x.start(s.snap(),s.samples(),48000,1);y.start(s.snap(),s.samples(),48000,1);
 U seed=77;y.prepareBatch(seed);
 for(int i=0;i<x.total;i++){auto u=x.next(),v=y.next();assert(u.l==v.l&&u.r==v.r);}
 puts("Stereo, reverse, locked layer and batch print PASS");
}
void testMixer(){
 Studio s;const Item*items=nullptr;int n=0;
 auto input=[&](int op,int x,int y){return okw_draw(&s,nullptr,op,x,y,&items,&n);};
 auto click=[&](int x,int y){input(1,x,y);input(3,x,y);};
 s.put(PASSAT,35);click(215,442);click(540,514);
 assert(s.page==1&&s.editingCurve);
 for(int j=0;j<8;j++){
  click(55,105+38*j+(j>=4?8:0));assert(s.sel==j);
  click(436,352);auto v=s.snap();int base=curveBase(j);
  assert(v[base]&&abs(curveGain(v,j,.35)-1.)<1e-8);
  input(1,434,130);input(2,475,208);input(3,475,208);
  v=s.snap();assert(abs(curveGain(v,j,.5)-.5)<1e-8);
  click(270,105+38*j+(j>=4?8:0));auto locked=s.snap();
  input(1,475,208);input(2,514,255);input(3,514,255);click(582,355);
  assert(locked==s.snap());click(270,105+38*j+(j>=4?8:0));
 }
 auto curves=s.snap();
 for(int j=0;j<8;j++)assert(abs(curveGain(curves,j,.5)-.5)<1e-8);
 for(int count:{CURVEBASE,PRIOR_N,BANK_V2,BANK_V3,N}){
  FILE*f=tmpfile();assert(f);
  U header[]={0x32574b4f,U(count)};Bank bank;
  fwrite(header,4,2,f);fwrite(curves.data(),sizeof(double),count,f);fwrite(bank.path,1,sizeof(bank.path),f);if(count>=BANK_V2)assert(writeExtra(f,s.pool));rewind(f);
  Studio restored;assert(restored.readBank(f));fclose(f);
  if(count>=BANK_V2)assert(restored.snap()==curves);
  else {assert(!restored.par[ADAPT]);for(int j=0;j<8;j++)assert(restored.par[curveBase(j)]==(count==PRIOR_N));}
 }
 auto v=defaults();v[SOLO]=1;v[FXOFF]=1;v[LEVEL]=-28;
 Voice a,b;a.start(v,s.samples(),48000,1);
 int i=curveBase(0);v[i]=1;for(int k=1;k<=5;k++)v[i+k]=50;
 b.start(v,s.samples(),48000,1);
 for(int k=0;k<a.total;k++){Frame stems[8]{};auto dry=a.next(),wet=b.next(stems);
  assert(abs(dry.l*.5-wet.l)<1.e-10&&wet.r==stems[0].r);}
 puts("8 mixer curves, pass, drag, lock, preset compatibility and gain PASS");
}
void testShortGrain(){
 Studio s;Audio a=make_shared<Sample>();a->hz=48000;U seed=76;
 for(int i=0;i<4200;i++)a->v.push_back(.25*noise(seed));
 okw_follow(&s,&a,L"texture.wav",1);s.design(1);
 auto v=s.snap();v[at(1,TYPE)]=5;v[grain(1,JITTER)]=160;
 for(int rev:{0,1})for(int density:{2,3,8}){
  v[at(1,FLIP)]=rev;v[grain(1,DENSITY)]=density;
  Voice z;z.start(v,s.samples(),48000,1);
  for(int n=0;n<z.total;n+=240){
   double e=0;
   for(int i=0;i<240;i++){auto r=z.next();e+=r.l*r.l+r.r*r.r;}
   if(n>=4800&&n<z.total-4800)assert(e>1.e-9);
  }
 }
 puts("Short grains, high jitter, reverse and density PASS");
}
void testPowerPass(){
 Studio s;auto a=make_shared<Sample>();a->hz=48000;
 U seed=81;for(int i=0;i<48000;i++)a->v.push_back(i<24000?.25*noise(seed):0.);
 okw_follow(&s,&a,L"hit.wav",1);
 const Item*items=nullptr;int n=0;
 assert(okw_draw(&s,nullptr,1,385,516,&items,&n)==7);
 auto v=s.snap();assert(v[at(1,TYPE)]==8&&v[TIME]==720);
 assert(render(&s,v)>0);
 v[SOLO]=2;v[grain(1,SCANSTART)]=51;
 assert(render(&s,v)==0);
 s.put(at(1,LOCK),1);s.powerPass();assert(s.request==8);
 puts("Power pass, selection isolation and lock PASS");
}
void testPrintCeiling(){
 using namespace whoosh_print;
 for(int n:{3840,19200,48000}){
  for(double polarity:{-1.,1.}){
   array<Track,9> tracks;
   for(int j:{0,1,8})tracks[j].resize(n);
   for(int i=0;i<n;i++){
    double x=.83*sin(tau*i/48.);
    tracks[0][i]={x,x};tracks[1][i]={polarity*x,polarity*x};
   }
   finish(tracks,defaults());
   for(int j:{0,1,8})assert(maxEnergy(tracks[j])<pow(10.,(-12.+.691)/10.));
   assert(peakOf(tracks[0])>.03);
   for(int i=0;i<n;i++)assert(abs(tracks[8][i].l-tracks[0][i].l-tracks[1][i].l)<1.e-8);
  }
 }
 Track silent(3840);dynamicClean(silent,.5);assert(peakOf(silent)==0);
 puts("Print ceiling: short hits, aligned and cancelling stems, silence PASS");
}
void testAdvanced(){
 Studio s;const Item*items=nullptr;int n=0;
 auto click=[&](int x,int y){okw_draw(&s,nullptr,1,x,y,&items,&n);okw_draw(&s,nullptr,3,x,y,&items,&n);};
 Audio a=make_shared<Sample>();a->hz=48000;
 for(int k=0;k<48000;k++)a->v.push_back(.25*sin(tau*(k<24000?110:6400)*k/48000));
 auto dark=analyse(*a,0,24000),bright=analyse(*a,24000,48000);
 assert(dark.low>.98&&bright.high>.98&&bright.centroid>6000);
 okw_follow(&s,&a,L"primary.wav",1);
 click(580,26);assert(s.advanced==0);click(359,112);assert(s.par[at(1,TYPE)]==8);
 double e[3];for(int k=0;k<3;k++){s.put(CHARACTER,50*k);e[k]=render(&s,s.snap());assert(e[k]>0);}
 assert(e[0]!=e[1]&&e[1]!=e[2]);
 click(768,112);assert(s.par[CHARACTER]==50&&!s.par[ADAPT]);
 click(470,78);click(563,115);click(713,116);
 assert(s.par[BLEND]==2&&!s.par[NORMALMIX]);
 auto mix=defaults();mix[BLEND]=2;mix[NORMALMIX]=1;mix[SMOOTHING]=55;mix[RANDOMHZ]=5;
 Voice voice;voice.start(mix,s.samples(),48000,1);
 for(int k=0;k<500;k++){voice.next();double sum=0;for(double g:voice.mixGain)sum+=g*g;assert(abs(sum*voice.mixNorm*voice.mixNorm-1)<1e-8);}
 click(601,76);double old=lengthMs(s.snap());click(577,160);assert(lengthMs(s.snap())<old);
 click(805,116);assert(old==lengthMs(s.snap()));
 click(661,76);assert(s.advanced==3);s.put(LAYERED,0);click(350,114);assert(s.par[at(1,TYPE)]==5);
 auto v=s.snap();double forward=render(&s,v);v[adv(1,SCANRATE)]=-1;
 double back=render(&s,v);assert(forward>0&&back>0&&abs(forward-back)>1e-6);
 click(581,118);v=s.snap();assert(v[adv(1,FREEZEG)]);double frozen=render(&s,v);
 v[adv(1,SCANRATE)]=-3;assert(frozen==render(&s,v));v[adv(1,SIZEVAR)]=40;assert(frozen!=render(&s,v));
 click(53,267);assert(s.sel==4);click(501,161);click(830,162);click(495,208);
 v=s.snap();U seed=114;v[at(4,MUTE)]=0;v[at(4,POS)]=50;
 auto orig=v;hitVariation(v,seed);
 for(int k:{POS,KEY,VOL})assert(v[at(4,k)]!=orig[at(4,k)]);
 v[at(4,LOCK)]=1;orig=v;hitVariation(v,seed);
 for(int k:{POS,KEY,VOL})assert(v[at(4,k)]==orig[at(4,k)]);
 click(55,145);click(761,73);s.pool[1]={L"one.wav",L"声音.wav"};click(541,161);click(648,114);
 v=s.snap();int b=adv(1,0);assert(v[b+CURRENT]==1&&v[b+PICK]==3);
 Choices choices;choices.paths=s.pool;int seen=0;
 for(int k=0;k<3;k++)seen|=1<<choices.pick(v,1,k,seed);
 assert(seen==7);v[b+PICK]=1;assert(choices.pick(v,1,1,seed)==2);
 v[b+PICK]=4;v[b+PROB]=v[b+PROB+1]=1;v[b+PROB+2]=100;int hits=0;
 for(int k=1;k<1001;k++)hits+=choices.pick(v,1,k,seed)==2;
 assert(hits>925);v[at(1,LOCK)]=1;assert(choices.pick(v,1,3,seed)==1);
 FILE*f=tmpfile();assert(f);s.bank.p=v;assert(fwrite(&s.bank,sizeof(Bank),1,f)==1&&writeExtra(f,s.pool));
 rewind(f);Studio restored;assert(restored.readBank(f)&&restored.pool==s.pool&&restored.snap()==v);fclose(f);
 click(677,313);assert(s.pool[1].size()==1&&s.par[b+CURRENT]==0);
 click(581,20);assert(s.advanced==-1);
 // Exercise the file-backed render worker, not just the chooser.
 for(int k=1;k<=2;k++){
  Writer w;assert(w.open(to_wstring(k)+L".wav",48000));
  for(int t=0;t<48000;t++){double a=.2*sin(tau*k*530*t/48000.);assert(w.write({a,a}));}
  assert(w.close());
 }
 Studio bank;auto main=readwav(L"1.wav");assert(main);
 okw_follow(&bank,&main,L"1.wav",1);bank.pool[1]={L"2.wav"};
 bank.put(b+CURRENT,1);bank.put(b+PICK,1);bank.batch=3;
 assert(CreateDirectoryW(L"single",nullptr)&&CreateDirectoryW(L"cycle",nullptr));
 assert(okw_render(okw_snapshot(&bank,1),L"single")==1);
  assert(GetFileAttributesW(L"single\\Whoosh.rpp")==INVALID_FILE_ATTRIBUTES);
 assert(okw_render(okw_snapshot(&bank,0),L"cycle")==3);
  assert(GetFileAttributesW(L"cycle\\Whoosh.rpp")!=INVALID_FILE_ATTRIBUTES);
 auto preview=readwav(L"single\\01_Mix.wav");assert(preview);
 for(int k=1;k<=3;k++){
  auto wave=readwav((L"cycle\\0"+to_wstring(k)+L"_Mix.wav").c_str());assert(wave);
  if(k==1)assert(preview->v==wave->v);
  auto m=analyse(*wave,0,int(wave->v.size()));
  assert(k==2?m.centroid<770:m.centroid>770);
 }
 puts("Sample bank audition and 2-1-2 sequence PASS");
 puts("Adaptive material, Character, mix norm, speed, grains, hit, banks and UI PASS");
}
void testAccents(){
 using namespace whoosh_print;
 auto v=defaults();v[at(1,TYPE)]=8;v[at(1,MUTE)]=0;v[SOLO]=2;v[CHARACTER]=50;
 assert(accentsEnabled(v));v[SOLO]=1;assert(!accentsEnabled(v));
 v[SOLO]=0;v[CHARACTER]=100;assert(!accentsEnabled(v));
 for(int n:{1,48,3600,34560}){
  Track z(n);Accents layers;
  makeAccents(z,layers,.48,1.);
  assert(peakOf(layers[0])==0&&peakOf(layers[1])==0);
  U seed=25;
  for(auto&f:z)f.l=f.r=.25*noise(seed);
  makeAccents(z,layers,.48,1.);
  for(int k=0;k<7;k++){auto&layer=layers[k];if(k>=3){assert(layer.empty());continue;}
   assert(layer.size()==z.size());
   for(auto f:layer)assert(isfinite(f.l)&&f.l==f.r);
   if(n>1000)assert(peakOf(layer)>0);
  }
 }
 puts("AirRip and Impact: routing, silence, mono and short renders PASS");
}
void testReference(){
 Studio s;
 auto audio=make_shared<Sample>();audio->hz=48000;
 audio->v.resize(48000);
 assert(!s.useGuide(audio,L"empty"));
 for(int peak:{13440,34560}){
  for(int k=0;k<48000;k++)audio->v[k]=float(sin(tau*k/80)*exp(-pow((k-peak)/3300.,2)));
  okw_follow(&s,&audio,L"synthetic.wav",1);s.powerPass();
  assert(s.useGuide(audio,L"test"));
  auto v=s.effective();
  assert(abs(v[PASSAT]*.01-peak/48000.)<.02&&lengthMs(v)==1000);
  s.put(SYNCFRAME,1);s.put(FRAMERATE,24);s.put(FRAMECOUNT,12);
  assert(lengthMs(s.effective())==500);s.put(SYNCFRAME,0);
  unique_ptr<Job> j(okw_snapshot(&s,1));s.guide.reset();assert(j&&j->guide);
  assert(lengthMs(s.effective())==720);
 }
 puts("Reference time, sync priority, immutable snapshot and clearing PASS");
}
int main(){
 testReference();
 testAccents();
 testAdvanced();
 testPrintCeiling();
 testPowerPass();
 testMixer();testShortGrain();
 testStereoBatch();
 testFit();
 testClean();
 auto s=okw_new();assert(s);
 const Item*items=nullptr;int n=0;
 auto event=[&](int op,int x=0,int y=0){return okw_draw(s,nullptr,op,x,y,&items,&n);};
 auto click=[&](int x,int y){int r=event(1,x,y);event(3);return r;};
 auto a=new Audio(make_shared<Sample>());(*a)->hz=48000;
 U seed=43;for(int j=0;j<48000;j++)(*a)->v.push_back(.22*noise(seed));
 okw_follow(s,a,L"Foley_Landing_Impact_01.wav",1);
 // Quick rendering must isolate the two axes and leave the editor unchanged.
 const auto original=s->snap();
 for(auto [motion,impact,mode]:vector<array<int,3>>{{100,0,0},{0,50,1},{70,50,2},{0,0,0}}){
  unique_ptr<Job> quick(okw_quick(s,1,0,0,100,impact,55,0,0,motion));
  assert(quick && quick->mode==mode && quick->count==1);
  assert(abs(quick->movement-max(motion,impact?0:1)*.01)<1e-9);
  assert(abs(quick->impactAmount-impact*.01)<1e-9);
  if(mode==0)for(int j=4;j<8;j++)assert(quick->v[at(j,MUTE)]);
  if(mode==1)for(int j=0;j<8;j++)assert(bool(quick->v[at(j,MUTE)])==(j!=6));
  assert(s->snap()==original);
 }
 puts("quick mode isolation and zero control fallback PASS");
 click(203,441);assert(s->page==1);assert(click(365,475+42)==5);
 for(int j=0;j<4;j++)assert(okw_linked(s,j)&&!s->par[at(j,MUTE)]);
 auto v=s->snap();assert(v[BLEND]==1);
 for(int j:{0,2,3}){
  assert(v[at(j,TYPE)]==6);
  for(int f:{KEY,SWEEP,FLIP,POS,RES,OFFSET})assert(v[at(j,f)]==v[at(1,f)]);
 }double wave=render(s,v);
 v[BLEND]=0;double fixed=render(s,v);v[BLEND]=2;double rnd=render(s,v);
 assert(wave>0&&fixed>0&&rnd>0&&wave!=fixed&&rnd!=wave);
 printf("energy wave %.5f fixed %.5f random %.5f\n",wave,fixed,rnd);
 click(169,27);assert(s->par[CENTERED]);render(s,s->snap(),true);click(169,27);
 click(215,582);assert(okw_repeat(s));click(215,582);assert(!okw_repeat(s));
 click(495,443);click(63,514);assert(lengthMs(s->snap())==500);
 click(524,514);assert(lengthMs(s->snap())==800);click(521,514);
 v=s->snap();
 for(int i=0;i<N;i++){auto z=info(i);assert(v[i]>=z.lo&&v[i]<=z.hi);}
 v[PASSAT]=35;v[BEND]=55;
 assert(abs(route(v,.35).x)<1e-8);assert(abs(route(v,0).x+1)<1e-8);
 v[SYNCFRAME]=1;v[FRAMECOUNT]=24;v[FRAMERATE]=24;
 for(int j=4;j<8;j++){s->setAudio(j,*a,L"Test.wav");v[at(j,TYPE)]=4;v[at(j,VOL)]=0;v[at(j,MUTE)]=0;}
 v[DIRECTBUS]=1;v[LEVEL]=3;double before=render(s,v);v[DUCK]=26;double after=render(s,v);
 printf("duck %.4f -> %.4f\n",before,after);assert(after<before);
 v[DLYMIX]=30;v[MODULATION]=4;v[TREMDEPTH]=33;v[DRIVEAMT]=15;v[BASS]=9;v[TREBLE]=-8;v[COMPAMT]=75;v[CEILING]=-9;v[ROTATE]=1;
 v[grain(1,DENSITY)]=8;v[grain(1,PVAR)]=7;v[grain(1,SPREAD)]=63;
 for(int path=0;path<8;path++){v[PATH]=path;assert(render(s,v)>0);}
 v[PATH]=1;s->apply(v);
 for(int pg=0;pg<6;pg++){
 click(80+pg*150,442);assert(s->page==pg);
 event(0);auto name=string("items26-")+to_string(pg)+".bin";FILE*f=fopen(name.c_str(),"wb");fwrite(items,sizeof(Item),n,f);fclose(f);
 }
 s->batch=5;auto job=okw_snapshot(s,0);assert(job);assert(CreateDirectoryW(L"out26",nullptr));
 assert(okw_render(job,L"out26")==5);
 printf("8 routes, linked layers, limiter, synced duration, 5 exports PASS\n");
 FILE*f=fopen("old26.tmp","w+bx");assert(f);assert(f);U h[]={0x32574b4f,OLDN};fwrite(h,4,2,f);auto d=defaults();d[TIME]=728;fwrite(d.data(),8,OLDN,f);wchar_t paths[8][1024]{};fwrite(paths,1,sizeof(paths),f);rewind(f);assert(s->readBank(f));assert(s->par[TIME]==728&&s->par[PASSAT]==50);fclose(f);
 okw_release(a);okw_free(s);puts("old preset read PASS");
}
