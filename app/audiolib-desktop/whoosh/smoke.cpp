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
void testClean(){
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
 s.design(k);auto v=s.snap();assert(v[at(1,TYPE)]==7&&v[SOLO]==2&&s.request==7);
 assert(render(&s,v)>0);
 Voice z;z.start(v,s.samples(),48000,1);double mid[3]{};
 for(int i=0;i<z.total;i++){auto f=z.next();mid[i*3/z.total]+=f.l*f.l+f.r*f.r;}
 for(double m:mid)assert(m>.01);
 assert(s.media[1]==a&&a->v.size()==12000);}
 assert(dopplerRatio(0,80)==1&&dopplerRatio(-15,80)>1&&dopplerRatio(15,80)<1);
 s.put(at(1,LOCK),1);auto before=s.snap();s.design(0);assert(s.request==8&&s.snap()==before);
 puts("Fit, five profiles, locks and Doppler PASS");}
int main(){
 testFit();
 testClean();
 auto s=okw_new();assert(s);
 const Item*items=nullptr;int n=0;
 auto event=[&](int op,int x=0,int y=0){return okw_draw(s,nullptr,op,x,y,&items,&n);};
 auto click=[&](int x,int y){int r=event(1,x,y);event(3);return r;};
 auto a=new Audio(make_shared<Sample>());(*a)->hz=48000;
 U seed=43;for(int j=0;j<48000;j++)(*a)->v.push_back(.22*noise(seed));
 okw_follow(s,a,L"Foley_Landing_Impact_01.wav",1);
 click(203,441);assert(s->page==1);assert(click(365,475+42)==5);
 for(int j=0;j<4;j++)assert(okw_linked(s,j)&&!s->par[at(j,MUTE)]);
 auto v=s->snap();assert(v[BLEND]==1);double wave=render(s,v);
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
