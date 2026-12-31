use crate::{decoder::Decoder,measure::{Meter,Powers}};
use std::{path::{Path,PathBuf},sync::{Mutex,atomic::{AtomicBool,AtomicU32,AtomicUsize,Ordering::*}}};
#[derive(Default,Clone)]
pub struct Fx {pub track:u16,pub pair:usize,pub path:PathBuf,pub reverse:bool,pub fade:bool,pub db:f32,pub cuts:u128,pub pro:Pro}
#[derive(Clone,Debug,PartialEq)]
pub struct Pro{
 pub attack:f32,pub decay:f32,pub sustain:f32,pub release:f32,
 pub fade_in:f32,pub fade_out:f32,pub mode:i32,pub pitch:f32,pub speed:f32,
 pub chain:Option<PathBuf>,pub bypass:bool,
}
impl Default for Pro{
 fn default()->Self{Self{attack:0.,decay:0.,sustain:1.,release:0.,fade_in:0.,fade_out:0.,mode:0,pitch:0.,speed:1.,chain:None,bypass:false}}
}
impl Fx{
 pub fn effective(self)->Self{if self.pro.bypass{Self{track:self.track,pair:self.pair,path:self.path,..Default::default()}}else{self}}
 pub fn altered(&self)->bool{self.track!=0||!self.pro.bypass&&(self.reverse||self.cuts!=0||self.fade||self.db!=0.||self.pro!=Pro::default())}
}
impl Pro{
 fn envelope(&self,t:f32,left:f32)->f32{
 let ramp=|ms:f32,x:f32|if ms<=0.{1.}else{(x/ms).clamp(0.,1.)};
 let ads=if t<self.attack{ramp(self.attack,t)}else{1.+(self.sustain-1.)*ramp(self.decay,t-self.attack)};
 ads*ramp(self.release,left)*ramp(self.fade_in,t)*ramp(self.fade_out,left)
 }
 fn monitor(&self,f:&mut[f32]){
 if self.mode==0{return}
 for pair in f.chunks_exact_mut(2){
 let mid=(pair[0]+pair[1])*0.5;let side=(pair[0]-pair[1])*0.5;
 if self.mode==3{pair[0]=side;pair[1]= -side}else{pair.fill(mid)}
 }
 if f.len()==1&&self.mode==3{f[0]=0.}
 }
}

// Two independent Butterworth sections, channel-local state. Zero Hz bypasses.
static CUTS: AtomicU32 = AtomicU32::new(0);
pub fn set_cuts(hp:u32,lp:u32) {
    CUTS.store(hp.min(20000) | (lp.min(20000)<<16), Release);
}
static BELLS:std::sync::atomic::AtomicU64=std::sync::atomic::AtomicU64::new(0);
pub fn set_bells(values:[f32;9]){
    let mut bits=0u64;
    for (i,v) in values.into_iter().enumerate(){
        bits |= ((v.clamp(0.,1.)*126.).round() as u64)<<(7*i);
    }
    for i in 0..3{if (bits>>(i*21+7))&127==63{bits &= !(0x1fffff << (i*21));}}
    BELLS.store(bits,Release);
}
pub fn cuts()->u128 {CUTS.load(Acquire) as u128 | ((BELLS.load(Acquire) as u128)<<32)}
pub fn reset_eq(){set_cuts(0,0);BELLS.store(0,Release)}
fn bell_params(bits:u128)->(f64,f64,f64){
    let f=|i:usize|((bits>>i)&127) as f64/126.;
    (20.*1000f64.powf(f(0)),24.*f(7)-12.,0.3*20f64.powf(f(14)))
}
pub fn curve(key:u128,hz:f64)->f32{
    let hp=(key&65535) as f64;
    let lp=((key>>16)&65535) as f64;
    let mut db= -10.*(1.+(hp/hz).powi(4)).log10();
    if lp>0.{db-=10.*(1.+(hz/lp).powi(4)).log10()}
    for i in 0..3{
        let bits=(key>>(32+21*i))&0x1fffff;
        if bits!=0{
            let (f,g,q)=bell_params(bits);
            let a=10f64.powf(g/20.);
            let x=(q*(hz/f-f/hz)).powi(2);
            db+=10.*((x+a)/(x+1./a)).log10();
        }
    }
    db as f32
}

#[derive(Default)]
struct Section {
    c: [f64;5],
    z: Vec<[f64;2]>,
}
impl Section {
    fn new(hz:u32, highpass:bool, rate:u32, ch:usize)->Self {
        if hz==0 {return Self::default()}
        let f=(hz as f64 / rate.max(1) as f64).min(0.49);
        let (s,c)=(std::f64::consts::TAU*f).sin_cos();
        let a=s*std::f64::consts::FRAC_1_SQRT_2;
        let sign=if highpass {-1.}else{1.};
        let b=(1.-sign*c)/2.;
        Self { c:[b,2.*sign*b,b,-2.*c,1.-a].map(|x|x/(1.+a)),z:vec![[0.;2];ch] }
    }
    fn tick(&mut self,i:usize,x:f64)->f64 {
        if self.z.is_empty(){return x}
        let [b0,b1,b2,a1,a2]=self.c;
        let z=&mut self.z[i];
        let out=x*b0+z[0];
        z[0]=x*b1-out*a1+z[1];
        z[1]=x*b2-out*a2;
        out
    }
}

#[derive(Default)]
struct Pair { hp: Section, lp: Section, bands: [Section;3] }
impl Pair {
    fn tick(&mut self,i:usize,x:f64)->f64 {
        let mut y=self.lp.tick(i,self.hp.tick(i,x));
        for b in &mut self.bands{y=b.tick(i,y)} y
    }
}
#[derive(Default)]
pub(crate) struct Eq {
    rate:u32, live:bool, last_gain:Option<f32>, current:Option<u128>, pair:Pair, old:Pair, remaining:u32,
}
impl Eq {
    pub(crate) fn new(rate:u32,live:bool)->Self{ Self{rate,live,..Default::default()} }
    fn run(&mut self,buf:&mut[f32],ch:usize,snapshot:u128){
        let key=if self.live{cuts()}else{snapshot};
        let ramp=(self.rate/200).max(1);
        if self.current!=Some(key){
            self.old=std::mem::take(&mut self.pair);
            self.pair=Pair{hp:Section::new(key as u32&65535,true,self.rate,ch),lp:Section::new((key as u32)>>16,false,self.rate,ch),
                bands:std::array::from_fn(|i|{
                    let bits=(key>>(32+21*i))&0x1fffff;
                    if bits==0{return Section::default()}
                    let (hz,g,q)=bell_params(bits);
                    let a=10f64.powf(g/40.);
                    let (s,c)=(std::f64::consts::TAU*(hz/self.rate.max(1) as f64).min(0.49)).sin_cos();
                    let b=s/(2.*q);
                    Section{c:[1.+b*a,-2.*c,1.-b*a,-2.*c,1.-b/a].map(|x|x/(1.+b/a)),z:vec![[0.;2];ch]}
                })};
            self.remaining=if self.current.is_some(){ramp}else{0};
            self.current=Some(key);
        }
        if key==0 && self.remaining==0{return}
        for frame in buf.chunks_mut(ch){
            for (i,v) in frame.iter_mut().enumerate(){
                let x=*v as f64;
                let mut y=self.pair.tick(i,x);
                if self.remaining>0 {y+=(self.old.tick(i,x)-y)*self.remaining as f64/ramp as f64;}
                *v=y as f32;
            }
            self.remaining=self.remaining.saturating_sub(1);
        }
    }
}
pub static FX:Mutex<Option<Fx>>=Mutex::new(None);
pub(crate) struct Process {pub eq:Eq,pub fx:Fx,pub start:u64,pub end:u64,pub cursor:u64,pub fade:u64}
impl Process{
pub fn apply(&mut self,data:&mut [f32],ch:usize){
let n=data.len()/ch;
if self.fx.reverse {for i in 0..n/2 {for j in 0..ch {data.swap(i*ch+j,(n-1-i)*ch+j);}}}
self.eq.run(data,ch,self.fx.cuts);
let mut target=self.fx.db;
if self.eq.live && let Ok(lock)=FX.try_lock() && let Some(cur)=lock.as_ref().filter(|v|v.path==self.fx.path) {
 target=if cur.pro.bypass{0.}else{cur.db};
 self.fx.db=target;
}
let gain=10f32.powf(target/20.);
let mut current=self.eq.last_gain.unwrap_or(gain);
if !self.fx.fade && current==1. && gain==1. && self.fx.pro==Pro::default() {self.eq.last_gain=Some(gain);self.cursor+=n as u64;return}
let ramp=(gain-current)/(n.min((self.eq.rate/100).max(1) as usize).max(1) as f32);
for frame in data.chunks_mut(ch){
let dist=(self.cursor-self.start).min(self.end.saturating_sub(self.cursor+1));
let k=if self.fx.fade && self.fade>0 {(dist as f32/self.fade as f32).min(1.)}else{1.};
let ms=1000./self.eq.rate as f32;
let k=k*self.fx.pro.envelope(self.cursor.saturating_sub(self.start) as f32*ms,self.end.saturating_sub(self.cursor+1) as f32*ms);
self.fx.pro.monitor(frame);
current=(current+ramp).clamp(current.min(gain),current.max(gain));
self.eq.last_gain=Some(current);
for x in frame{*x*=current*k;}
self.cursor+=1;
}
}
}
pub struct Report {pub who_lufs:Option<f32>,pub text:String,pub gain:f32,pub first:f64,pub last:f64,pub hits:Vec<f64>}
fn db(x:f64)->f64{20.*x.max(1e-6).log10()}
pub fn scan(path:&Path,a:f64,b:f64)->Result<Report,String>{
let mut d=Decoder::open(path).map_err(|e|e.to_string())?;
let m=&d.info.metadata;let rate=m.sample_rate;let r=rate as f64;let ch=m.channels as usize;
let start=(a*r).round() as u64;let end=((b*r).round() as u64).min(m.frames);
if end<=start||ch==0{return Err("无有效音频".into())}
let mut meter=Meter::new(rate,ch as u16,end-start);
let mut p=Powers::new(rate,ch as u16);
let(mut peak,mut sum,mut mm,mut ss)=(0f64,0f64,0f64,0f64);
let mut env=Vec::new();let step=(rate/200).max(1) as usize;
d.seek(start).map_err(|e|e.to_string())?;
let mut pos=start;
while pos<end{
let buf=d.read((end-pos).min((step*32) as u64) as usize).map_err(|e|e.to_string())?;
if buf.is_empty(){break}
for part in buf.chunks(step*ch){
let mut mx=0f64;
for frame in part.chunks_exact(ch){
meter.push(frame);
if p.push(frame){let(mut x,mut y)=(0.,0.);for v in p.values(){x+=v[0];y+=v[1];}mm=mm.max(x);ss=ss.max(y);}
for &s in frame{let v=s as f64;mx=mx.max(v.abs());sum+=v*v;}
pos+=1;
}
env.push(mx);peak=peak.max(mx);
}
}
let res=meter.finish();let rms=db((sum/((pos-start) as f64*ch as f64).max(1.)).sqrt());
let fmt=|v:Option<f64>|v.map(|n|format!("{n:.1}")).unwrap_or("—".into());
let lufs=|power:f64,secs:f64|fmt((power>0.&&(pos-start) as f64>=secs*r).then(||-0.691+10.*power.log10()));
let gain=(-18.-res.integrated_lufs.unwrap_or(rms)).clamp(-60.,18.).min(-1.-res.true_peak_dbtp.unwrap_or(db(peak))) as f32;
let text=format!("LUFS   I  {}     S max  {}     M max  {}     •     TP  {} dBTP\nPeak  {:.1}     RMS  {:.1} dBFS     Crest  {:.1} dB     Corr  {}",fmt(res.integrated_lufs),lufs(ss,3.),lufs(mm,0.4),fmt(res.true_peak_dbtp),db(peak),rms,db(peak)-rms,fmt(res.stereo_correlation));
let gate=(peak*0.01).max(0.0001);let t=|i:usize|a+i as f64*step as f64/r;
let first=env.iter().position(|x|*x>gate).map(|i|t(i.saturating_sub(2))).unwrap_or(a);
let last=env.iter().rposition(|x|*x>gate).map(|i|t(i+7).min(b)).unwrap_or(b);
let mut hits=vec![];let mut slow=0f64;
for(i,x)in env.into_iter().enumerate(){
if x>gate && x>slow*2.2 && t(i)-hits.last().copied().unwrap_or(-1.)>0.085 {hits.push((t(i)-0.005).max(a));}
slow=slow*0.85+x*0.15;
}
Ok(Report{who_lufs:res.integrated_lufs.map(|x|x as f32),text,gain,first,last,hits})
}
const CAP:usize=65536;
static SIGNAL:[std::sync::atomic::AtomicU64;CAP]=[const{std::sync::atomic::AtomicU64::new(0)};CAP];
pub struct LiveMeter{
 rate:u32,head:usize,frames:u64,p:Powers,gates:Vec<f64>,m:f64,s:f64,
}
impl LiveMeter{
 pub fn new(rate:u32)->Self{
 Self{rate,head:HEAD.load(Acquire),frames:0,p:Powers::new(rate.max(8000),2),gates:Vec::new(),m:0.,s:0.}
 }
 pub fn read(&mut self,rate:u32)->String{
 let head=HEAD.load(Acquire);
 if self.rate!=rate||head.wrapping_sub(self.head)>CAP{*self=Self::new(rate);return String::new()}
 while self.head!=head{
 let b=SIGNAL[self.head%CAP].load(Relaxed);self.head=self.head.wrapping_add(1);
 self.frames+=1;
 if self.p.push(&[f32::from_bits(b as u32),f32::from_bits((b>>32) as u32)]){
 self.m=self.p.values().map(|v|v[0]).sum();
 self.s=self.p.values().map(|v|v[1]).sum();
 if self.frames*10>=4*rate as u64 && self.frames*10%(rate.max(1) as u64)<10 && self.m>10f64.powf((-70.+0.691)/10.){self.gates.push(self.m)}
 }
 }
 let threshold=0.1*self.gates.iter().sum::<f64>()/self.gates.len().max(1) as f64;
 let (sum,n)=self.gates.iter().filter(|&&x|x>threshold).fold((0.,0usize),|(s,n),x|(s+x,n+1));
 let fmt=|v:f64,t:f64|if v>0.&&self.frames as f64>=rate as f64*t{format!("{:.1}",-0.691+10.*v.log10())}else{"—".into()};
 format!("LUFS    M  {}      S  {}      I  {}",fmt(self.m,0.4),fmt(self.s,3.),fmt(sum/n.max(1) as f64,0.4))
 }
}
pub static ACTIVE:AtomicBool=AtomicBool::new(false);
static HEAD:AtomicUsize=AtomicUsize::new(0);
static RING:[AtomicU32;4096]=[const{AtomicU32::new(0)};4096];
pub(crate) fn tap(v:&[f32],gain:f32){
if !ACTIVE.load(Relaxed)||v.is_empty(){return}
let i=HEAD.load(Relaxed);
let x=v[0];let y=*v.get(1).unwrap_or(&0.);
SIGNAL[i%CAP].store((x*gain).to_bits() as u64|(((y*gain).to_bits() as u64)<<32),Relaxed);
RING[i%4096].store((if x.abs()>=y.abs(){x*gain}else{y*gain}).to_bits(),Relaxed);
HEAD.store(i.wrapping_add(1),Release);
}
pub fn spectrum(rate:u32)->Vec<f32>{
let h=HEAD.load(Acquire);let mut re=[0f32;4096];let mut im=[0f32;4096];
for i in 0..4096usize{re[i.reverse_bits()>>(usize::BITS-12)]=f32::from_bits(RING[(h+i)%4096].load(Relaxed))*(0.5-0.5*(i as f32*std::f32::consts::TAU/4096.).cos());}
for k in 1..=12{let n=1<<k;for j in 0..n/2{let(s,c)=(-std::f32::consts::TAU*j as f32/n as f32).sin_cos();
for i in (j..4096).step_by(n){let b=i+n/2;let x=c*re[b]-s*im[b];let y=s*re[b]+c*im[b];re[b]=re[i]-x;im[b]=im[i]-y;re[i]+=x;im[i]+=y;}}}
let idx=|i:i32|((20.*1000f32.powf(i as f32/60.)*4096./rate.max(1) as f32).round() as usize).clamp(1,2047);
(0..60).map(|i|{let p=(idx(i)..idx(i+1).max(idx(i)+1)).map(|j|re[j].hypot(im[j])).fold(0.,f32::max);(1.+20.*(p/1024.).log10()/80.).clamp(0.,1.)}).collect()
}
#[cfg(feature = "playback")]
pub fn print_wav(fx:Fx,a:f64,b:f64,dest:&Path)->Result<(),String>{
    print_cancellable(fx,a,b,dest,&AtomicBool::new(false))
}
#[cfg(feature = "playback")]
pub fn print_cancellable(fx:Fx,a:f64,b:f64,dest:&Path,cancel:&AtomicBool)->Result<(),String>{
let fx=fx.effective();
let Some(chain)=fx.pro.chain.clone() else{return render(fx,a,b,dest,cancel)};
if !chain.is_file()||!chain.extension().is_some_and(|e|e.eq_ignore_ascii_case("RfxChain")){return Err("请选择可信的 REAPER .RfxChain 预设".into())}
let temp=tempfile::tempdir().map_err(|e|e.to_string())?;
let input=temp.path().join("dry.wav");let output=temp.path().join("wet.wav");
render(fx,a,b,&input,cancel)?;
let list=temp.path().join("convert.txt");
let nch=Decoder::open(&input).map_err(|e|e.to_string())?.info.metadata.channels;
let cfg=format!("{}\t{}\n<CONFIG\nNCH {nch}\nFXCHAIN \"{}\"\n<OUTFMT\nZXZhdxgAAA==\n>\n>\n",input.display(),output.display(),chain.display());
std::fs::write(&list,cfg).map_err(|e|e.to_string())?;
let mut child=std::process::Command::new(r"C:\Program Files\REAPER (x64)\reaper.exe")
 .arg("-batchconvert").arg(&list).spawn().map_err(|e|format!("REAPER FX 启动失败 {e}"))?;
let start=std::time::Instant::now();
loop{
 if let Some(s)=child.try_wait().map_err(|e|e.to_string())?{if !s.success(){return Err("REAPER 处理失败".into())}break}
 if cancel.load(Relaxed)||start.elapsed().as_secs()>180{let _=child.kill();let _=child.wait();return Err("FX 渲染已取消或超时".into())}
 std::thread::sleep(std::time::Duration::from_millis(80));
}
let d=Decoder::open(&output).map_err(|_|"未生成 FX 音频，请检查 REAPER 与插件链".to_string())?;
if d.info.metadata.channels!=nch{return Err("插件链改变了目标声道数，请核对 REAPER 设置".into())}
if d.info.metadata.frames==0{return Err("FX 输出为空".into())}
let mut tmp=tempfile::NamedTempFile::new_in(dest.parent().unwrap_or(Path::new("."))).map_err(|e|e.to_string())?;
std::io::copy(&mut std::fs::File::open(output).map_err(|e|e.to_string())?,&mut tmp).map_err(|e|e.to_string())?;
tmp.persist_noclobber(dest).map_err(|e|e.to_string())?;Ok(())
}
#[cfg(feature = "playback")]
fn render(fx:Fx,a:f64,b:f64,dest:&Path,cancel:&AtomicBool)->Result<(),String>{
use std::io::{Write,Seek};
let mut d=Decoder::open(&fx.path).map_err(|e|e.to_string())?;
let m=&d.info.metadata;let rate=m.sample_rate;let ch=m.channels;
let start=(a*rate as f64).round() as u64;
let end=((b*rate as f64).round() as u64).min(m.frames);
let input_ch=ch as usize;
let ch=match fx.track{1=>1,2=>2,_=>ch};
let pair=if fx.pair*2<input_ch{fx.pair}else{0};
let input_bytes=end.saturating_sub(start).saturating_mul(4*input_ch as u64);
let size=end.saturating_sub(start).saturating_mul(4*ch as u64);
if size==0||size>u32::MAX as u64-36||ch>128{return Err("WAV 超过限制或选区为空".into())}
d.seek(start).map_err(|e|e.to_string())?;
let mut stretch=if fx.pro.speed!=1.||fx.pro.pitch!=0.{Some(crate::audition::soundtouch_processor::MonitorProcessor::new(ch as usize,rate,fx.pro.speed,fx.pro.pitch).map_err(|e|e.to_string())?)}else{None};
d.process=Some(Process{eq:Eq::new(rate,false),fx,start,end,cursor:start,fade:(rate as u64/200).min((end-start)/2)});
let mut h=b"RIFF0000WAVEfmt \x10\0\0\0\x03\0".to_vec();
h[4..8].copy_from_slice(&(size as u32+36).to_le_bytes());
h.extend(ch.to_le_bytes());h.extend(rate.to_le_bytes());h.extend((rate*ch as u32*4).to_le_bytes());h.extend((ch*4).to_le_bytes());h.extend(32u16.to_le_bytes());h.extend(b"data");h.extend((size as u32).to_le_bytes());
let mut out=std::io::BufWriter::new(std::fs::File::create_new(dest).map_err(|e|e.to_string())?);
let result=(||->Result<(),String>{
out.write_all(&h).map_err(|e|e.to_string())?;let mut left=input_bytes;
while left>0{if cancel.load(Relaxed){return Err("Cancelled".into())}let buf=d.processed(8192).map_err(|e|e.to_string())?;
if buf.is_empty(){return Err("音频提前结束".into())}
left-=buf.len() as u64*4;
let buf=if input_ch==ch as usize{buf}else{
 let mut mixed=Vec::with_capacity(buf.len()/input_ch*ch as usize);
 for frame in buf.chunks_exact(input_ch){
 let (l,r)=crate::engine::monitor_pair(frame,pair);
 if ch==1{mixed.push((l+r)*0.5)}else{mixed.extend([l,r])}
 }
 mixed
};
let mut write=|v:&[f32]|out.write_all(&v.iter().flat_map(|x|x.to_le_bytes()).collect::<Vec<_>>()).map_err(|e|e.to_string());
if let Some(proc)=stretch.as_mut(){
 proc.put_samples(&buf).map_err(|e|e.to_string())?;
 if left==0{proc.flush()}
 let mut block=vec![0.;4096*ch as usize];
 loop{let n=proc.receive_samples(&mut block);if n==0{break}write(&block[..n*ch as usize])?;}
}else{write(&buf)?}
}
let len=out.stream_position().map_err(|e|e.to_string())?;
if len<=44||len>u32::MAX as u64{return Err("输出超出 WAV 长度限制".into())}
if stretch.is_some(){
h[4..8].copy_from_slice(&((len-8) as u32).to_le_bytes());h[40..44].copy_from_slice(&((len-44) as u32).to_le_bytes());
out.rewind().map_err(|e|e.to_string())?;out.write_all(&h).map_err(|e|e.to_string())?;
}
out.flush().map_err(|e|e.to_string())})();
drop(out);if result.is_err(){let _=std::fs::remove_file(dest);}result
}

#[test]fn pro_monitor(){
 let p=Pro{mode:3,attack:20.,release:60.,..Default::default()};
 let mut a=[1.,-1.];p.monitor(&mut a);assert_eq!(a,[1.,-1.]);
 a=[1.,1.];p.monitor(&mut a);assert_eq!(a,[0.,0.]);
 assert_eq!(p.envelope(10.,80.),0.5);assert_eq!(p.envelope(40.,30.),0.5);
}
#[cfg(feature = "playback")]
#[test]fn pro_render(){
 let Some(path)=std::env::var_os("PRO_TEST") else{return};
 let dir=tempfile::tempdir().unwrap();
 for speed in [0.5,1.,2.]{
 let dest=dir.path().join(format!("speed{speed}.wav"));
 let fx=Fx{path:path.clone().into(),pro:Pro{pitch:7.,speed,..Default::default()},..Default::default()};
 print_wav(fx,0.,1.,&dest).unwrap();
 let d=Decoder::open(&dest).unwrap();assert!((d.info.metadata.duration-1./speed as f64).abs()<0.01);
 }}

#[test]fn pro_lufs(){
 ACTIVE.store(true,Relaxed);
 let mut meter=LiveMeter::new(48000);
 let mut msg=String::new();
 for i in 0..(4*48000){
 let s=0.1*(std::f32::consts::TAU*1000.*(i%48) as f32/48000.).sin();
 tap(&[s,s],1.);
 if i%4800==4799{msg=meter.read(48000);}
 }
 ACTIVE.store(false,Relaxed);
 assert!(msg.matches("-20.").count()==3,"{msg}");
}

#[cfg(feature = "playback")]
#[test]
fn track_route_roundtrip(){
 let dir=tempfile::tempdir().unwrap();
 let src=dir.path().join("input.wav");
 let mut h=b"RIFF0000WAVEfmt \x10\0\0\0\x01\0\x02\0".to_vec();
 h[4..8].copy_from_slice(&(36u32+48000*4).to_le_bytes());
 h.extend(48000u32.to_le_bytes());h.extend(192000u32.to_le_bytes());h.extend(4u16.to_le_bytes());h.extend(16u16.to_le_bytes());h.extend(b"data");h.extend(192000u32.to_le_bytes());
 for _ in 0..48000{h.extend(16384i16.to_le_bytes());h.extend((-8192i16).to_le_bytes());}
 std::fs::write(&src,&h).unwrap();
 let mut path=src.clone();
 for (i,(track,expected)) in [(1,1),(2,2),(0,2)].into_iter().enumerate(){
 let out=dir.path().join(format!("{i}.wav"));
 if i==2{path=src.clone()}
 let fx=Fx{path,track,..Default::default()};
 print_wav(fx,0.,1.,&out).unwrap();
 let mut d=Decoder::open(&out).unwrap();
 assert_eq!(d.info.metadata.channels,expected);assert_eq!(d.info.metadata.frames,48000);
 let v=d.read(2).unwrap();
 if i==2{assert_eq!(v,vec![0.5,-0.25,0.5,-0.25])}else{assert!(v.iter().all(|&s|s==0.125))}
 path=out;
 }
 assert_eq!(std::fs::read(src).unwrap(),h);
}

#[cfg(feature = "playback")]
/// Project only the requested viewport. Fine mono views use actual summed PCM.
pub fn track_view(data:&crate::WaveformData,path:&Path,start:f64,cancel:&AtomicBool)->Option<crate::WaveformData>{
 let (track,pair)=FX.lock().ok()?.as_ref().filter(|f|f.path==path&&f.track>0).map(|f|(f.track,f.pair))?;
 if track==data.channels||data.peaks.is_empty(){return None}
 let i=if pair*2<data.peaks.len(){pair*2}else{0};
 let l=&data.peaks[i];let r=data.peaks.get(i+1).unwrap_or(l);
 let mut out=crate::WaveformData{sample_rate:data.sample_rate,channels:track,frames:data.frames,samples_per_pixel:data.samples_per_pixel,peaks:vec![l.clone()]};
 if track==2{out.peaks.push(r.clone());return Some(out)}
 let lane=&mut out.peaks[0];
 for (x,y) in lane.iter_mut().zip(r){x.min=(x.min+y.min)*0.5;x.max=(x.max+y.max)*0.5;x.rms=(x.rms+y.rms)*0.5;}
 let n=data.frames;let w=lane.len();
 if n==0||w==0||n*data.channels as u64>6_000_000{return Some(out)}
 let Ok(mut dec)=Decoder::open(path)else{return Some(out)};
 if dec.info.metadata.channels!=data.channels||dec.seek((start*data.sample_rate as f64).round() as u64).is_err(){return Some(out)}
 let mut sums=vec![(f32::INFINITY,f32::NEG_INFINITY,0f64,0usize);w];
 let mut pos=0;
 while pos<n{
 if cancel.load(Relaxed){return None}
 let Ok(buf)=dec.read((n-pos).min(8192) as usize)else{return Some(out)};
 if buf.is_empty(){return Some(out)}
 for f in buf.chunks_exact(data.channels as usize){
 let (x,y)=crate::engine::monitor_pair(f,i/2);let s=(x+y)*0.5;
 let a=&mut sums[(pos*w as u64/n) as usize];
 a.0=a.0.min(s);a.1=a.1.max(s);a.2+=(s as f64).powi(2);a.3+=1;pos+=1;
 }
 }
 for (x,(lo,hi,s,k)) in lane.iter_mut().zip(sums){if k>0{x.min=lo;x.max=hi;x.rms=(s/k as f64).sqrt() as f32;}}
 Some(out)
}

#[test]
fn track_route_cutoff_curve(){
 for (a,b) in [(0.30103_f64,0.861535_f64),(0.1,0.9),(0.7,0.6)]{
 let hp=20.*100f64.powf(a);let lp=500.*40f64.powf(b);
 let bits=hp.round() as u128|((lp.round() as u128)<<16);
 for i in 0..=100{
 let p=i as f64/100.;
 let view=((1.+1000f64.powf(4.*(a*2./3.-p)))*(1.+1000f64.powf(4.*(p-0.46598-0.53402*b)))).powf(-0.5);
 let actual=10f64.powf(curve(bits,20.*1000f64.powf(p)) as f64/20.);
 assert!((view-actual).abs()<0.015);
 }
 }
}
