#include "engine.hpp"
struct Bank {U magic=0x32574b4f;U count=N;Params p{};wchar_t path[8][1024]{};};
struct Writer{
 FILE*f=nullptr;
 bool open(wstring file,int n){
 f=_wfopen(file.c_str(),L"wbx");if(!f)return false;
 U h[]={0x46464952,U(36+8*n),0x45564157,0x20746d66,16,0x20003,48000,384000,0x200008,0x61746164,U(8*n)};
 return fwrite(h,1,44,f)==44;}
 bool write(Frame o){float p[]={float(o.l),float(o.r)};return fwrite(p,4,2,f)==2;}
 bool close(){if(!f)return true;auto h=f;f=nullptr;return fclose(h)==0;}
 ~Writer(){close();}
};
struct Item {float x,y,w,h;unsigned int color;int style,align;wchar_t text[160];};
struct Studio {
 vector<Item> items;
 void item(float x,float y,float w,float h,COLORREF c,int style=-1,int align=0,const wchar_t*t=L""){
 if(w<=0||h<=0)return;items.emplace_back();auto&r=items.back();r.x=x;r.y=y;r.w=w;r.h=h;r.color=c;r.style=style;r.align=align;wcsncpy_s(r.text,t,_TRUNCATE);}

 atomic<double> par[N]; array<Audio,8>media{};Bank bank;HWND wnd=nullptr;
 array<float,140> bins{};double seconds=0,marker=.5,queued=.5;bool trajectory=false;
 int page=6;bool repeat=false,autoHear=false;int profile=-1;
 int sel=0,patch=0,drag=-1,node=-1,batch=1,grab=0,progress=-1,request=0;U seed=15717;
 atomic<float>head{-1},meter{0};wstring notice=L"Choose a layer, then use the waveform selection above.";wstring folder;
 Studio(){for(int i=0;i<N;i++)par[i]=info(i).def;}
 void play(){request=1;}
 void exportFiles(){request=2;}
 void update(){}
 void setAudio(int j,Audio a,const wchar_t*p){seconds=0;media[j]=a;wcsncpy_s(bank.path[j],p,_TRUNCATE);}
  Params snap(){Params v;for(int i=0;i<N;i++)v[i]=par[i].load();return v;}
 array<Audio,8> samples(){array<Audio,8>a;for(int j=0;j<8;j++)a[j]=atomic_load(&media[j]);return a;}
 void put(int i,double val,bool ui=true){
 if(i<0||i>=N||!isfinite(val))return;auto z=info(i);val=clamp(val,z.lo,z.hi);if(z.step)val=round(val);
 
 par[i]=val;}
 void apply(const Params&v){for(int i=0;i<N;i++)put(i,v[i]);update();}
 bool readBank(FILE*f){
 Bank b;U header[2]{};if(fread(header,4,2,f)!=2||header[0]!=b.magic)return false;
 if(header[1]!=N&&header[1]!=OLDN)return false;
 b.p=defaults();
 if(fread(b.p.data(),sizeof(double),header[1],f)!=header[1]||fread(b.path,1,sizeof(b.path),f)!=sizeof(b.path))return false;
 return load(b);}
 bool load(const Bank&b){if(b.magic!=0x32574b4f||b.count!=N)return false;
 for(int i=0;i<N;i++)if(!isfinite(b.p[i]))return false;
 for(int j=0;j<8;j++)if(b.path[j][1023])return false;
 profile=-1;int missing=0;for(int i=0;i<N;i++)put(i,i==TRIG?0:b.p[i],false);
 for(int j=0;j<8;j++){auto a=readwav(b.path[j]);if(*b.path[j]&&!a)missing++;setAudio(j,a,b.path[j]);}
 for(int j:{0,2,3})if(media[1]&&wcscmp(bank.path[j],bank.path[1])==0)media[j]=media[1];
 notice=missing?L"Missing WAV files. Select the marked layer and reload.":L"Session restored";return true;}
 void render(wstring dir,int count,Params v,array<Audio,8>a,U randseed){
 try{
 FILE*r=_wfopen((dir+L"\\Whoosh.rpp").c_str(),L"wbx");if(!r){progress=-2;return;}
 fprintf(r,"<REAPER_PROJECT 0.1 \"7.45/win64\" 0\n SAMPLERATE 48000 0 0\n");bool ok=true;
 for(int j=0;j<8;j++)if(!v[at(j,MUTE)]&&(!v[SOLO]||v[SOLO]==j+1)){
 fprintf(r," <TRACK\n NAME \"OK %s\"\n",slots[j]);for(int i=0;i<count;i++){
 fprintf(r,"  <ITEM\n   POSITION %.9f\n   LENGTH %.9f\n   LOOP 0\n   FADEIN 1 0 0 1 0 0 0\n   FADEOUT 1 0 0 1 0 0 0\n   NAME \"%02d %s\"\n   <SOURCE WAVE\n    FILE \"%02d_%s.wav\"\n   >\n  >\n",i*(lengthMs(v)*.001+.25),lengthMs(v)*.001,i+1,slots[j],i+1,slots[j]);}fprintf(r," >\n");}
 fprintf(r,">\n");ok=!ferror(r);if(fclose(r))ok=false;
 for(int i=0;i<count&&ok;i++){
 Params pv=v;if(i){vary(pv,randseed);
 if(pv[ROTATE])pv[FIRST]=1+(int(pv[FIRST])-1+i)%4;
 if(pv[BLEND]==2||pv[IMPACTDETUNE])pv[SEED]=1+randseed%999990;}Voice z;z.start(pv,a,48000,1);Writer w[9];wstring prefix=dir+L"\\"+(i<9?L"0":L"")+to_wstring(i+1)+L"_";
 for(int j=0;j<9;j++)if(j==8||(!pv[at(j,MUTE)]&&(!pv[SOLO]||pv[SOLO]==j+1))){
 string nm=j==8?"Mix":slots[j];if(!w[j].open(prefix+wstring(nm.begin(),nm.end())+L".wav",z.total))ok=false;}
 for(int n=0;n<z.total&&ok;n++){Frame st[9]{};st[8]=z.next(st);for(int j=0;j<9;j++)if(w[j].f&&!w[j].write(st[j]))ok=false;}
 for(auto&ww:w)if(!ww.close())ok=false;if(ok)progress=(i+1)*99/count;}
 progress=ok?100:-2;}catch(...){progress=-2;}}
 void choose(int j,const wchar_t*p){auto a=readwav(p);if(!a){notice=L"Use mono/stereo PCM 16/24/32 or float32 WAV, up to 64 MiB.";return;}
 setAudio(j,a,p);sel=j;put(at(j,TYPE),4);put(at(j,MUTE),0);update();notice=L"WAV loaded. Use Grain for a moving texture.";}
 void file(int mode){
 wchar_t buf[1024]{};OPENFILENAMEW o{sizeof(o)};o.hwndOwner=wnd;o.lpstrFile=buf;o.nMaxFile=1024;o.lpstrFilter=mode?L"OK Whoosh preset\0*.okw\0\0":L"WAV audio\0*.wav\0\0";o.lpstrDefExt=mode?L"okw":L"wav";o.Flags=OFN_NOCHANGEDIR|OFN_EXPLORER|(mode==2?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
 if(!(mode==2?GetSaveFileNameW(&o):GetOpenFileNameW(&o)))return;
 if(!mode){choose(sel,buf);return;}FILE*f=_wfopen(buf,mode==1?L"rb":L"wb");if(!f){notice=L"File unavailable";return;}
 Bank b;bool ok;if(mode==2){bank.p=snap();ok=fwrite(&bank,1,sizeof(bank),f)==sizeof(bank);}else{ok=readBank(f);if(ok){update();}}
 if(fclose(f))ok=false;if(!ok)notice=L"Preset file error";else if(mode==2)notice=L"Saved preset with source references.";}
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
 if(k<0||k>=5)return;auto z=profiles[k];profile=k;
 sel=1;trajectory=false;int i=at(1,0);
 put(TIME,z.ms);put(SYNCBEAT,0);put(SYNCFRAME,0);put(PATH,z.path);
 put(RANGE,z.range);put(CLOSEST,z.nearM);put(DOP,z.dop);put(PAN,z.width);put(AIR,z.loss);
 put(PASSAT,z.pass);put(BEND,z.curve);put(REV,0);put(SOLO,2);put(FXOFF,1);
 put(DUCK,0);put(BALANCE,50);put(FADEINP,1);put(FADEOUTP,2);
 put(i+TYPE,7);put(i+KEY,z.key);put(i+SWEEP,z.glide);put(i+CUT,z.cut);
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
 auto slider=[&](int x,int y,int w,int i){
 auto z=info(i);double a=v[i];double f=(a-z.lo)/(z.hi-z.lo);
 txt(x,y,w-42,i==TIME&&(v[SYNCBEAT]||v[SYNCFRAME])?L"Sync ms":i==TIME?L"时长 ms":i==RANGE?L"距离 m":i==CLOSEST?L"最近 m":i==DOP?L"多普勒 %":i==PAN?L"宽度 %":i==AIR?L"空气衰减 %":i>=GRANBASE&&(i-GRANBASE)%GS==SCANSTART?L"取样起点 %":i>=GRANBASE&&(i-GRANBASE)%GS==SCANEND?L"取样终点 %":ws(z.name),quiet);if(i==TIME)a=lengthMs(v);wchar_t b[30];swprintf_s(b,abs(a)>=100||z.step?L"%.0f":L"%.1f",a);txt(x+w-43,y,43,b,white,1,DT_RIGHT);
 if(i==TIME)f=(a-z.lo)/(z.hi-z.lo);rect(x,y+28,w,4,cell);rect(x,y+28,int(f*w),4,mint);
 if(hot(x,y,w,39)||(mx!=-1&&drag==i)){drag=i;if(i==TIME){put(SYNCBEAT,0);put(SYNCFRAME,0);}put(i,z.lo+sat(double(mx-x)/w)*(z.hi-z.lo));}};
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
 if(btn(508,14,112,L"随机参数")){vary(v,seed);apply(v);}
 if(btn(628,14,106,L"试听",true))play();
 if(btn(750,14,57,to_wstring(batch)+L" x"))batch=batch==1?5:batch==5?10:batch==10?20:1;
 if(btn(814,14,120,L"导出 WAV",true,gold))exportFiles();
 rect(16,54,285,363,panel);txt(28,62,174,L"声音分层",mint,1);txt(212,62,80,L"独听  锁定",quiet);
 for(int j=0;j<8;j++){
 int y=98+j*38+(j>=4?8:0);bool lit=j==sel;auto c=j<4?mint:gold;
 if(j==4)rect(29,y-10,258,1,cell);
 if(btn(27,y,87,ws(slots[j]),lit,c))sel=j;
 txt(120,y,67,v[at(j,TYPE)]>=4&&!atomic_load(&media[j])?L"No file":ws(osc[int(v[at(j,TYPE)])]),quiet);
 if(btn(187,y,30,L"M",v[at(j,MUTE)],gold))put(at(j,MUTE),!v[at(j,MUTE)]);
 if(btn(221,y,30,L"S",v[SOLO]==j+1))put(SOLO,v[SOLO]==j+1?0:j+1);
 toggle(255,y,32,at(j,LOCK),L"L");}
 rect(313,54,325,363,panel);if(btn(326,62,63,L"试听波形",!trajectory))trajectory=false;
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
 rect(650,54,284,363,panel);txt(664,62,130,L"编辑   "+ws(slots[sel]),mint,1);
 int i=at(sel,0);if(btn(800,62,119,(v[i]==7?wstring(L"适配时长"):v[i]==6?wstring(L"纯净直读"):ws(osc[int(v[i])]))+L"  +")){int k=menu(osc,8,int(v[i]));if(k>=0)put(i,k);}
 if(btn(664,99,93,L"载入 WAV")&&!v[i+LOCK])file(0);
 toggle(762,99,74,i+FLIP,L"反向");if(btn(841,99,78,L"随机")){vary(v,seed,sel);apply(v);}
 wstring path=bank.path[sel];txt(664,128,256,path.empty()?L"可加入波形选区":path.substr(path.find_last_of(L"\\/")+1),quiet);
 int items[]={VOL,KEY,SWEEP,CUT,ATT,DEC,SUS,REL,GR,OFFSET,POS,RES};
 for(int k=0;k<12;k++)slider(664+(k%2)*133,152+k/2*43,121,i+items[k]);
 rect(16,425,918,121,panel);
 const wchar_t* names[]={L"撞击时间线",L"声源混合",L"素材取样与颗粒",L"速度与同步",L"撞击与避让",L"后期效果"};
 for(int k=0;k<6;k++)if(btn(26+150*k,430,144,names[k],page==k))page=k;
 auto control=[&](int col,int row,int p){slider(29+150*col,458+row*42,136,p);};
 auto key=[&](int col,int row,wstring name,bool on){return btn(29+150*col,464+row*42,136,name,on);};
 if(page==6){
 const wchar_t*labels[]={L"刀剑  430 ms",L"布料  820 ms",L"拳脚  285 ms",L"魔法  1200 ms",L"飞行物  1450 ms"};
 for(int k=0;k<5;k++)if(key(k,0,labels[k],profile==k))design(k);
 if(key(5,0,L"调参自动试听",autoHear))autoHear=!autoHear;
 txt(29,506,425,L"预设使用选中 WAV 的 Body 层，保留其他层并独听主体",quiet);
 bool clean=key(3,1,L"纯净直读",v[at(1,TYPE)]==6);if(key(4,1,L"适配时长",v[at(1,TYPE)]==7)||clean){
 if(!media[1])request=6;else if(v[at(1,LOCK)])request=8;
 else {put(at(1,TYPE),clean?6:7);put(at(1,MUTE),0);put(SOLO,2);sel=1;request=7;}}
 if(key(5,1,L"取消独听 + 开后期",false)){put(SOLO,0);put(FXOFF,0);request=7;}
 }else if(page==0){

 for(int k=0;k<=10;k++)rect(39+87*k,470,1,60,cell);
 rect(39,498,870,2,quiet);
 for(int j=4;j<8;j++){int p=at(j,POS),x=39+int(870*v[p]/100),y=j%2?504:470;COLORREF c=v[at(j,MUTE)]?quiet:gold;rect(x,475,2,49,c);int left=clamp(x-24,25,874);if(btn(left,y,49,ws(slots[j]),true,c)){sel=j;grab=j;}}
 if(mx!=-1&&grab>=4)put(at(grab,POS),(mx-39)*100./870);
 if(head>=0)rect(39+int(870*head),468,2,64,mint);
 double pass=v[PASSAT]*.01;rect(39+int(870*pass),462,2,8,mint);
 }else if(page==1){
 const wchar_t*modes[]={L"固定",L"轮流淡入淡出",L"随机交叉"};
 for(int k=0;k<3;k++)if(key(k,0,modes[k],v[BLEND]==k))put(BLEND,k);
 control(3,0,DEPTH);control(4,0,CYCLES);control(5,0,AUTOPHASE);
 control(0,1,FIRST);if(key(1,1,L"批量轮换",v[ROTATE]))put(ROTATE,!v[ROTATE]);
 if(key(2,1,L"同源四层",false)){
 if(media[1]){
 if(!v[at(1,LOCK)]){put(at(1,MUTE),0);put(at(1,TYPE),6);}
 for(int j:{0,2,3})if(!v[at(j,LOCK)]&&(!media[j]||media[j]==media[1])){
 setAudio(j,media[1],bank.path[1]);put(at(j,TYPE),5);put(at(j,MUTE),0);put(at(j,KEY),j==0?7:j==2?-7:12);
 put(at(j,VOL),j==3?-21:-16);put(at(j,GR),j==0?23:j==2?68:34);put(grain(j,JITTER),12+j*5);put(at(j,FLIP),j==3);}
 put(BLEND,1);put(DEPTH,30);put(FIRST,1);put(SOLO,0);request=5;
 }else request=6;}
 if(key(3,1,L"轨迹反向",v[REV]))put(REV,!v[REV]);
 control(4,1,FADEINP);control(5,1,FADEOUTP);
 }else if(page==2){
 int base=grain(sel,0);
 if(btn(29,464,67,L"纯净直读",v[i]==6)&&media[sel])put(i,6);
 if(btn(99,464,66,sel>=4?L"单次":L"循环",v[i]==4)&&media[sel])put(i,4);
 if(btn(179,464,66,L"颗粒",v[i]==5)&&media[sel])put(i,5);
 if(btn(248,464,67,L"适配时长",v[i]==7)&&media[sel])put(i,7);
 control(2,0,base+DENSITY);control(3,0,base+JITTER);control(4,0,base+PVAR);control(5,0,base+SPREAD);
 control(0,1,base+SCANSTART);control(1,1,base+SCANEND);
 if(key(2,1,L"恢复整段",false)){put(base+SCANSTART,0);put(base+SCANEND,100);put(i+OFFSET,0);}
 if(media[sel]){
 auto&a=*media[sel];int size=int(a.v.size());
 for(int k=0;k<146;k++){double peak=0;for(int m=0;m<48;m++)peak=max(peak,abs(double(a.v[int((k+m/48.)*size/146)])));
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
 for(int j=4;j<8;j++)if(key(j-4,1,ws(slots[j]),sel==j))sel=j;
 if(key(4,1,L"对齐掠过点",false)){int j=sel<4?6:sel;if(!v[at(j,LOCK)])put(at(j,POS),v[PASSAT]-v[IMPACTSHIFT]);}
 if(key(5,1,L"均匀分布",false)){put(IMPACTSHIFT,0);for(int j=4;j<8;j++)if(!v[at(j,LOCK)])put(at(j,POS),5+(j-4)*28);}
 }else{
 for(int k=0;k<11;k++)control(k%6,k/6,DLYMIX+k);
 if(key(5,1,L"旁通 · 保留限幅",v[FXOFF]))put(FXOFF,!v[FXOFF]);
 }
 rect(16,554,918,63,panel);
 if(btn(28,573,127,L"清空此层")&&!v[i+LOCK]){setAudio(sel,{},L"");put(i,0);put(i+MUTE,1);notice=L"Layer cleared and muted.";}
 if(btn(171,573,142,L"循环试听",repeat))repeat=!repeat;
 slider(333,562,148,LEVEL);txt(490,572,56,L"峰值",quiet);
 if(btn(676,573,111,L"纯净单层试听",v[SOLO]==2&&v[FXOFF]&&v[at(1,TYPE)]==6)){
 if(!media[1])request=6;else if(v[at(1,LOCK)])request=8;else{
 put(SOLO,2);put(at(1,TYPE),6);put(at(1,MUTE),0);put(at(1,OFFSET),0);
 put(FXOFF,1);put(BALANCE,50);put(DUCK,0);put(at(1,KEY),0);put(at(1,SWEEP),-4);
 put(at(1,CUT),18000);put(at(1,VOL),0);trajectory=false;sel=1;request=7;}}
 rect(550,580,112,10,cell);double a=meter.load();rect(550,580,int(112*sat(1+log10(max(a,1e-6))/3)),10,a>=1?gold:mint);
 if(btn(803,573,116,L"打开目录"))request=4;

}

struct Job{Params v;array<Audio,8>a;U seed;int count;};
extern "C" {
Studio* okw_new(){try{return new Studio;}catch(...){return nullptr;}}
void okw_free(Studio*s){delete s;}
int okw_sel(Studio*s){return s->sel;}
bool okw_repeat(Studio*s){return s->repeat;}
bool okw_linked(Studio*s,int j){return s->media[1]&&s->media[j]==s->media[1];}
bool okw_locked(Studio*s,int j){return s->par[at(j,LOCK)]>0;}
void okw_busy(Studio*s,int i){s->progress=i;}
void okw_reset(Studio*s){s->head=-1;s->meter=0;}
void okw_wave(Studio*s,const float*b,float secs){
 copy_n(b,140,s->bins.begin());s->seconds=secs;s->marker=s->queued;
}
void okw_peak(Studio*s,float pk,float t){s->meter=pk;s->head=t;}
Audio* okw_read(const wchar_t*p){try{auto a=readwav(p);return a?new Audio(a):nullptr;}catch(...){return nullptr;}}
void okw_release(Audio*a){delete a;}
void okw_put(Studio*s,Audio*a,int j,const wchar_t*p){s->setAudio(j,*a,p);s->put(at(j,TYPE),4);s->put(at(j,MUTE),0);s->notice=L"Sample loaded. Select Grain to turn it into a texture.";}
Job* okw_snapshot(Studio*s,int preview){
 try{
 auto v=s->snap();bool any=false;
 for(int j=0;j<8;j++)if(!v[at(j,MUTE)]&&(!v[SOLO]||v[SOLO]==j+1)){
 if(v[at(j,TYPE)]>=4&&!s->media[j])return nullptr;any=true;}
 if(!any)return nullptr;
 if(preview)s->queued=v[PASSAT]*.01;
 auto a=new Job{v,s->samples(),s->seed,preview?1:s->batch};if(!preview)noise(s->seed);return a;
 }catch(...){return nullptr;}}
int okw_render(Job*j,const wchar_t*path){
 unique_ptr<Job> ref(j);try{Studio temp;temp.render(path,j->count,j->v,j->a,j->seed);return temp.progress==100?j->count:0;}catch(...){return 0;}}
void okw_dropjob(Job*j){delete j;}
void okw_follow(Studio*s,Audio*a,const wchar_t*p,int first){
 for(int j:{0,2,3})if(s->media[1]&&s->media[j]==s->media[1]&&!s->par[at(j,LOCK)])s->setAudio(j,*a,p);
 s->sel=1;int ty=(int)s->par[at(1,TYPE)];okw_put(s,a,1,p);if(ty>=5)s->put(at(1,TYPE),ty);
 if(first){
 for(int j=0;j<8;j++)s->put(at(j,MUTE),j!=1);
 s->put(SOLO,0);s->put(at(1,CUT),18000);s->put(at(1,VOL),0);
 s->put(at(1,SWEEP),-4);s->put(at(1,ATT),22);s->put(at(1,REL),40);
 s->put(at(1,TYPE),6);
 }
 s->notice=L"";
}
int okw_draw(Studio*s,HWND owner,int op,int x,int y,const Item**out,int*count){
 try{
 s->wnd=owner;s->request=0;
 if(op==3){s->grab=0;s->node=-1;s->drag=-1;}
 if(op==1||op==2){auto before=s->snap();s->draw(nullptr,x,y,op==1);
 int j=s->sel;int g=grain(j,0);if(s->par[g+SCANSTART]>=s->par[g+SCANEND]){
 if(s->drag==g+SCANSTART)s->put(g+SCANEND,s->par[g+SCANSTART]+1);
 else s->put(g+SCANSTART,s->par[g+SCANEND]-1);}
 if(s->autoHear&&!s->request&&before!=s->snap())s->request=9;}
 s->items.clear();s->draw(nullptr);
 *out=s->items.data();*count=(int)s->items.size();return s->request;
 }catch(...){return -1;}
}
}
