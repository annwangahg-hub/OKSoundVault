use super::*;
use std::{path::{PathBuf,Path},os::windows::ffi::OsStrExt,sync::mpsc::{self,Receiver},time::Instant};
#[repr(C)]
struct Item {x:f32,y:f32,w:f32,h:f32,color:u32,style:i32,align:i32,text:[u16;160]}
unsafe extern "C"{
 fn okw_fades(job:usize,attack:i32,release:i32);
 fn okw_quick(s:usize,preview:i32,pitch:i32,pan:i32,speed:i32,impact:i32,size:i32,offset:i32,mask:u32,motion:i32)->usize;
 fn okw_take_layers(s:usize)->bool;
 fn okw_lane_path(s:usize,j:i32,path:*mut u16);
 fn okw_timbre(a:usize,out:*mut f64)->bool;
 fn okw_body_timbre(s:usize,out:*mut f64)->bool;
 fn okw_contact_score(a:usize,j:i32)->f64;
 fn okw_match(s:usize,a:usize,j:i32,p:*const u16);
 fn okw_candidate(s:usize,j:i32)->bool;
 fn okw_layer_key(s:usize,path:*mut u16)->u64;
 fn okw_follow(s:usize,a:usize,p:*const u16,first:i32);
 fn okw_new()->usize;
 fn okw_free(s:usize);
 fn okw_sel(s:usize)->i32;
 fn okw_repeat(s:usize)->bool;
 fn okw_linked(s:usize,j:i32)->bool;
 fn okw_locked(s:usize,j:i32)->bool;
 fn okw_wave(s:usize,bins:*const f32,secs:f32);
 fn okw_peak(s:usize,pk:f32,t:f32);
 fn okw_reset(s:usize);
 fn okw_read(p:*const u16)->usize;
 fn okw_release(a:usize);
 fn okw_put(s:usize,a:usize,j:i32,p:*const u16);
 fn okw_snapshot(s:usize,preview:i32)->usize;
 fn okw_render(job:usize,path:*const u16)->i32;
 fn okw_dropjob(job:usize);
 fn okw_draw(s:usize,owner:usize,op:i32,x:i32,y:i32,out:*mut *const Item,count:*mut i32)->i32;
}
fn wide(p:&Path)->Vec<u16>{p.as_os_str().encode_wide().chain(Some(0)).collect()}
struct Audio(usize);
impl Drop for Audio{fn drop(&mut self){unsafe{okw_release(self.0)}}}
struct Snapshot(usize);
impl Drop for Snapshot{fn drop(&mut self){unsafe{okw_dropjob(self.0)}}}
impl Snapshot{fn render(mut self,p:&Path)->i32{unsafe{okw_render(std::mem::take(&mut self.0),wide(p).as_ptr())}}}
#[derive(Clone)]
struct PassWave { peaks: Vec<[f32;2]>, frames: usize }
impl PassWave {
 fn from_mix(data:&[u8])->Self{
  let frames=data.len()/8;
  let mut peaks=vec![[0.0f32;2];frames.min(1536)];
  let width=peaks.len();
  for (i,frame) in data.chunks_exact(8).enumerate(){
   let col=&mut peaks[i*width/frames];
   for (ch,raw) in frame.chunks_exact(4).enumerate(){
    let v=f32::from_le_bytes(raw.try_into().unwrap());
    if v.is_finite(){col[ch]=col[ch].max(v.abs().min(1.));}
   }
  }
  Self{peaks,frames}
 }
 fn show(&self,ui:&AppWindow){
  if self.peaks.is_empty(){ui.set_pass_duration("".into());return}
  let w=self.peaks.len();
  let mut img=slint::SharedPixelBuffer::<slint::Rgb8Pixel>::new(w as u32,124);
  let pixels=img.make_mut_slice();
  let peak=self.peaks.iter().map(|v|v[0].max(v[1])).fold(0.001f32,f32::max);
  let ramp=[[55.,30.,40.],[166.,84.,53.],[231.,205.,72.],[105.,206.,147.],[23.,158.,155.]];
  for (i,col) in self.peaks.iter().enumerate(){
   let t=i as f32/(w-1).max(1) as f32;
   let k=(4.*t).min(3.999);
   let j=k as usize;
   let c=|ch:usize| (ramp[j][ch]+(ramp[j+1][ch]-ramp[j][ch])*k.fract()) as u8;
   let h=((col[0].max(col[1])/peak).powf(0.72)*61.).round() as usize;
   for y in 0usize..124{
    pixels[y*w+i]=if h>0&&y.abs_diff(62)<=h{slint::Rgb8Pixel::new(c(0),c(1),c(2))}else{slint::Rgb8Pixel::new(2,5,4)};
   }
  }
  ui.set_pass_wave(slint::Image::from_rgb8(img));
  ui.set_pass_duration(format!("{:.3} s",self.frames as f64/48000.).into());
 }
}
enum Done{
 Classified(Vec<Pick>,u64),Audition(tempfile::TempDir,f32,u64,f32),
 Quick(Audio,PathBuf,i64,u64,QuickParts),
 Loaded(Audio,i32,PathBuf,i64),
 Matched(Vec<(i32,Audio,PathBuf,i64)>,u64),
 Printed(PathBuf,i32,Option<PassWave>),
 Heard(tempfile::TempDir,f32,Option<f32>,f32,u64,f32,[f32;140],PassWave),
}
type CancelLayers=Arc<std::sync::atomic::AtomicBool>;
struct Session{
 picks:Picks,
 quick_mask:u32,impact_dir:Option<PathBuf>,
 matching:Option<CancelLayers>,
 s:usize,discard:bool,pending:Option<Receiver<Result<Done,String>>>,cache:Option<tempfile::TempDir>,playing:Option<(Instant,f32,f32,u64)>,
 export:Option<PathBuf>,ids:[i64;8],monitor:f32,approved:bool,wait:Option<Instant>,following:bool,started:bool,refresh:Option<Instant>,
}
impl Drop for Session{fn drop(&mut self){self.picks.cancel();if self.s!=0{unsafe{okw_free(self.s)}}}}
fn base()->Result<PathBuf,String>{
 let b=std::env::var_os("LOCALAPPDATA").ok_or("缺少本地目录")?;
 Ok(PathBuf::from(b).join("AudioLibEdits").join("Whoosh"))
}
fn source(fx:Fx,start:f64,end:f64,j:i32,id:i64)->Result<Done,String>{
 use std::hash::{Hash,Hasher};
 let mut key=std::collections::hash_map::DefaultHasher::new();
 let meta=std::fs::metadata(&fx.path).map_err(|e|e.to_string())?;
 (&fx.path,meta.len(),meta.modified().ok(),start.to_bits(),end.to_bits(),fx.pair,fx.reverse,fx.fade,fx.db.to_bits(),fx.cuts,format!("{:?}",fx.pro)).hash(&mut key);
 let dir=base()?.join("Sources").join(format!("wav-{:016x}",key.finish()));
 std::fs::create_dir_all(&dir).map_err(|e|e.to_string())?;
 let name=fx.path.file_stem().unwrap_or_default().to_string_lossy().chars().take(52).collect::<String>();
 let p=dir.join(format!("{name}.wav"));
 if !p.exists(){
 let tmp=dir.join(format!("{}.wav",uuid::Uuid::new_v4()));
 let created=studio::print_wav(fx,start,end,&tmp).and_then(|_|std::fs::rename(&tmp,&p).or_else(|e|if p.exists(){Ok(())}else{Err(e)}).map_err(|e|e.to_string()));
 let _=std::fs::remove_file(&tmp);created?;
 }
 let a=Audio(unsafe{okw_read(wide(&p).as_ptr())});
 if a.0==0{return Err("解码失败，请框选更短的片段".into())}
 Ok(Done::Loaded(a,j,p,id))
}
fn generate(job:Snapshot,preview:bool,volume:f32,ticket:u64)->Result<Done,String>{
 if !preview{
 let dir=base()?.join(format!("Pass-{}-{}",chrono::Local::now().format("%Y%m%d-%H%M%S"),&uuid::Uuid::new_v4().to_string()[..6]));
 std::fs::create_dir_all(dir.parent().unwrap()).map_err(|e|e.to_string())?;
 std::fs::create_dir(&dir).map_err(|e|e.to_string())?;
 let n=job.render(&dir);if n<1{return Err("写入分轨失败，请检查磁盘空间".into())}
 let wave=std::fs::read(dir.join("01_Mix.wav")).ok().and_then(|v|v.get(44..).map(PassWave::from_mix));return Ok(Done::Printed(dir,n,wave))
 }
 let tmp=tempfile::tempdir().map_err(|e|e.to_string())?;
 if job.render(tmp.path())!=1{return Err("试听生成失败".into())}
 let p=tmp.path().join("01_Mix.wav");
 let report=studio::scan(&p,0.,5.)?;
 let rms=report.who_lufs.map(|x|x+20.*volume.max(0.000001).log10());
 let data=std::fs::read(p).map_err(|e|e.to_string())?;
 if data.len()<=44{return Err("没有试听数据".into())}
 let size=((data.len()-44)/2)as u32;
 let mut pcm=Vec::with_capacity(size as usize+44);
 pcm.extend_from_slice(b"RIFF");pcm.extend((36+size).to_le_bytes());pcm.extend_from_slice(b"WAVEfmt ");
 for z in [16u32,131073,48000,192000,1048580,0x61746164,size]{pcm.extend(z.to_le_bytes());}
 let mut pk=0.0f32;
 let mut bins=[0f32;140];
 for (i,part) in data[44..].chunks_exact(4).enumerate(){let raw=f32::from_le_bytes(part.try_into().unwrap());
 let k=i*140/((data.len()-44)/4);bins[k]=bins[k].max(raw.abs());let x=raw*volume;
 pk=pk.max(x.abs());pcm.extend(((x.clamp(-1.,1.)*32767.).round()as i16).to_le_bytes());}
 std::fs::write(tmp.path().join("monitor.wav"),pcm).map_err(|e|e.to_string())?;
 Ok(Done::Heard(tmp,pk,rms,size as f32/192000.,ticket,volume,bins,PassWave::from_mix(&data[44..])))
}
fn info(ui:&AppWindow,t:impl Into<slint::SharedString>){ui.set_who_status(t.into());}
// Bounded FTS lookup on a worker. No folder walk or full table fallback.
fn material_distance(a:&[f64;5],b:&[f64;5])->f64{
 let bands=(0..4).map(|k|(a[k]-b[k]).powi(2)).sum::<f64>();
 (bands+0.24*(a[4]-b[4]).powi(2)).sqrt()
}
// English material tags must not turn "chair", "firewood" or "body" into
// unrelated material hits. Chinese tags can occur inside a compound filename.
fn material_tag(label:&str, word:&str)->bool {
 if !word.is_ascii(){return label.contains(word)}
 label.split(|c:char|!c.is_ascii_alphabetic()).any(|t| {
  t==word || t.strip_suffix('s')==Some(word) ||
  matches!(t.strip_prefix(word),Some("hit"|"impact"|"slam"|"crash"|"drop"|"strike"|"clash"|"whoosh"))
 })
}
fn contact_distance(tone:&[f64;5],sig:&[f64;5],lane:i32)->f64{
 // Compare the useful part of the spectrum of each contact. A bass support
 // should still have weight even when the source is a bright blade.
 let w=match lane{
  4=>[0.08,0.32,1.15,1.55,0.05],
  5=>[1.05,1.1,0.22,0.08,0.08],
  6=>[0.8,1.25,1.2,0.85,0.10],
  _=>[1.,1.,1.,1.,0.24],
 };
 (0..5).map(|k|w[k]*(tone[k]-sig[k]).powi(2)).sum::<f64>().sqrt()
}
type QuickParts=Vec<(i32,Audio,PathBuf)>;
fn quick_wav(path:&Path)->bool{
 path.extension().is_some_and(|e|e.eq_ignore_ascii_case("wav")||e.eq_ignore_ascii_case("bwf"))
}
// Bound directory I/O and avoid following junctions into other libraries.
fn impact_files(root:&Path,random:usize)->Result<Vec<PathBuf>,String>{
 let mut dirs=vec![root.to_owned()];
 let mut files=Vec::new();
 let mut budget=8192usize;
 while let Some(dir)=dirs.pop(){
  if budget==0{break}
  let Ok(entries)=std::fs::read_dir(&dir) else {continue};
  let mut children=Vec::new();
  for entry in entries.take(budget){
   budget-=1;
   let Ok(e)=entry else{continue};
   let Ok(ty)=e.file_type() else{continue};
   if ty.is_dir(){
    use std::os::windows::fs::MetadataExt;
    if e.metadata().is_ok_and(|m|m.file_attributes()&0x400==0){children.push(e.path())}
   }else if ty.is_file()&&quick_wav(&e.path()){files.push(e.path())}
  }
  if !children.is_empty(){let k=random%children.len();children.rotate_left(k);}
  dirs.extend(children);
 }
 if files.is_empty(){return Err("指定的 Impact 库未找到 WAV，请更换目录或停用".into())}
 Ok(files)
}
fn quick_parts(body:&Audio,origin:&Path,mut pool:Vec<PathBuf>,folder:Option<&Path>,random:usize)->Result<QuickParts,String>{
 let mut sig=[0.;5];unsafe{okw_timbre(body.0,sig.as_mut_ptr());}
 let mut candidates=Vec::new();
 let mut seen=std::collections::HashSet::new();
 seen.insert(origin.to_string_lossy().to_lowercase());
 let mut bytes=0;
 for external in [true,false]{
  let mut paths=if external{
   let Some(dir)=folder else{continue};
   impact_files(dir,random)?
  }else{std::mem::take(&mut pool)};
  if paths.is_empty(){continue}
  let n=paths.len();paths.rotate_left(random%n);
  let mut count=0;
  for path in paths.into_iter().take(48){
   if count>=(if external{10}else{14}){break}
   if !quick_wav(&path)||!seen.insert(path.to_string_lossy().to_lowercase()){continue}
   let Ok(meta)=std::fs::metadata(&path) else{continue};
   if !meta.is_file()||meta.len()>16*1024*1024||bytes+meta.len()>80*1024*1024{continue}
   let audio=Audio(unsafe{okw_read(wide(&path).as_ptr())});
   let mut tone=[0.;5];
   if audio.0==0||!unsafe{okw_timbre(audio.0,tone.as_mut_ptr())}{continue}
   bytes+=meta.len();count+=1;
   candidates.push((external,path,audio,tone));
  }
 }
 let mut parts=Vec::new();
 for j in [6,0,5,2,4,3,7]{
  let mut best=None;let mut score=-1e9;
  for (index,(external,path,audio,tone)) in candidates.iter().enumerate(){
   if *external!=(folder.is_some()&&j>=4){continue}
   let quality=unsafe{okw_contact_score(audio.0,j)};
   if !quality.is_finite()||quality<0.05{continue}
   let label=path.file_stem().unwrap_or_default().to_string_lossy().to_lowercase();
   let words=match j{0=>"air wind whoosh 风",2=>"noise cloth scrape 摩擦",3=>"tail reverb rumble 尾",4=>"snap crack click 碎",5=>"sub boom low 重",6=>"punch slam hit impact 撞击",_=>"ring resonance tail 余震"};
   let bonus=if words.split_whitespace().any(|w|material_tag(&label,w)){0.22}else{0.};
   let distance=if j>=4{contact_distance(&sig,tone,j)}else{material_distance(&sig,tone)};
   let merit=quality+bonus-0.28*distance;
   if merit>score{score=merit;best=Some(index);}
  }
  if let Some(index)=best{
   let (_,p,a,_)=candidates.swap_remove(index);
   parts.push((j,a,p));
  }
 }
 if folder.is_some()&&!parts.iter().any(|(j,_,_)|*j>=4){return Err("未找到可用撞击，请选较短的 PCM WAV 或停用独立库".into())}
 Ok(parts)
}

fn find_layers(tone:[f64;5],db:&Path,name:&str,ids:[i64;8],roles:Vec<i32>,key:u64,paths:Vec<String>,cancel:CancelLayers)->Result<Done,String>{
 let conn=rusqlite::Connection::open_with_flags(db,rusqlite::OpenFlags::SQLITE_OPEN_READ_ONLY)
    .map_err(|_|"无法打开本地索引")?;
 conn.busy_timeout(std::time::Duration::from_millis(150)).map_err(|e|e.to_string())?;
 let original=conn.query_row("SELECT file_path FROM audio_files WHERE id=?1",[ids[1]],|r|r.get::<_,String>(0)).ok();
 let name=original.as_deref().unwrap_or(name);
 let name=Path::new(name).file_stem().unwrap_or_default().to_string_lossy().to_lowercase();
 let groups=["metal metallic sword blade armor armour steel brass clang 刀 剑 铁 金属 盔甲 铜","cloth fabric silk leather 布 丝绸 皮革",
 "rock stone debris gravel 石 碎石","water splash liquid 水","fire flame burn 火","wood wooden timber plank 木",
 "animal growl roar beast 兽 吼","machine mech engine servo 机械 引擎","punch flesh fist 拳 肉"];
 let family=groups.iter().find(|g|g.split_whitespace().any(|t|material_tag(&name,t))).copied().unwrap_or("");
 let words=["air OR swish OR wind OR whoosh OR 风声 OR 气流","",
 "scrape OR friction OR rattle OR rustle OR 摩擦 OR 抖动",
 "tail OR passby OR flutter OR trail OR 尾音 OR 掠过",
 "crack OR snap OR click OR clash OR 断裂 OR 碎裂",
 "thud OR boom OR heavy OR stomp OR 重击 OR 低沉",
 "impact OR hit OR slam OR strike OR punch OR crash OR 撞击 OR 打击 OR 碰撞",
 "resonance OR ring OR debris OR decay OR 余音 OR 共振"];
 let mut selected=Vec::new();
 let used=ids.to_vec();
 // Keep a small set of complete combinations, including a skip for shared files.
 struct Choice{lane:i32,a:Option<Arc<Audio>>,p:PathBuf,id:i64,label:String,sig:[f64;5],score:f64}
 let mut options:Vec<Choice>=Vec::new();
 let mut beam=vec![(0.0f64,Vec::<usize>::new())];
 let body=ids[1];
 let mut stmt=conn.prepare("SELECT f.id,f.file_path,f.duration FROM
  (SELECT rowid AS rid FROM audio_search WHERE audio_search MATCH ?1 LIMIT 720) a
  CROSS JOIN audio_files f ON f.id=a.rid WHERE f.missing=0 AND f.duration BETWEEN 0.025 AND 3.0
  AND f.id NOT IN (?2,?3) AND lower(substr(f.file_path,-4))='.wav' LIMIT 120")
  .map_err(|_|"音效库暂无可用的搜索索引")?;
 let started=Instant::now();
 let count=roles.len();
 for (index,j) in roles.into_iter().enumerate(){
  // Reserve time for the last lanes even when an early category has many hits.
  let lane_start=Instant::now();
  let budget=(2400u128.saturating_sub(started.elapsed().as_millis())/(count-index) as u128).clamp(70,580);
  if cancel.load(Ordering::Relaxed){return Err("已取消配层".into())}
  let hits=words[j as usize];let last=ids[j as usize];
  let mut queries=Vec::new();
  if !family.is_empty(){
   queries.push(format!("({}) AND ({hits})",family.split_whitespace().collect::<Vec<_>>().join(" OR ")));
  }
  if j>=4&&!family.is_empty()&&j!=6{
   queries.push(format!("({}) AND ({})",family.split_whitespace().collect::<Vec<_>>().join(" OR "),words[6]));
  }
  queries.push(hits.to_string());
  let mut tested=Vec::new();let start=options.len();
  for q in queries{
  if cancel.load(Ordering::Relaxed){return Err("已取消配层".into())}
  if lane_start.elapsed().as_millis()>=budget{break}
  let rows=stmt.query_map(rusqlite::params![q,body,last],|r|Ok((r.get::<_,i64>(0)?,r.get::<_,String>(1)?,r.get::<_,f64>(2)?))).map_err(|e|e.to_string())?;
  let mut list=rows.flatten().filter_map(|(id,path,d)|{
   let p=PathBuf::from(path);
   let label=p.file_stem()?.to_string_lossy().to_lowercase();
   if used.contains(&id)||paths.contains(&p.to_string_lossy().to_lowercase())||!p.is_absolute()||["loop","ambience","循环"].iter().any(|x|label.contains(*x)){return None}
   let same=family.split_whitespace().any(|t|material_tag(&label,t));
   let conflict=j>=4 && !same && !family.is_empty() &&
    groups.iter().any(|g|g.split_whitespace().any(|t|material_tag(&label,t)));
   let hit=hits.split(" OR ").any(|t|label.contains(t));
   let target=match j{0|3|7=>0.88,4=>0.14,_=>0.36};
   let score=(if j>=4{92}else{40})*i32::from(same)-65*i32::from(conflict)+20*i32::from(hit)-((d-target).abs()*8.)as i32;
   Some((score,id,p))
  }).collect::<Vec<_>>();
  list.sort_by_key(|v|std::cmp::Reverse(v.0));

  // Sample across matching packs, keeping the strongest half of the shortlist.
  if j>=4 && list.len()>20 {
   let floor=list[19].0-6;
   let n=list.iter().take_while(|x|x.0>=floor).count();
   for k in 0..10 {list.swap(10+k,10+k*(n-11)/9);}
  }
  for (prior,id,p) in list{
   if tested.len()>=20{break}
   if tested.contains(&id){continue}
   tested.push(id);
   if cancel.load(Ordering::Relaxed){return Err("已取消配层".into())}
  if lane_start.elapsed().as_millis()>=budget{break}
   // A retained candidate may compete for several roles. Share its decoded
   // audio and fingerprint, but always score the transient for this role.
   let (audio,sig)=if let Some(prev)=options[..start].iter().find(|o|o.id==id && o.p==p){
    (prev.a.as_ref().unwrap().clone(),prev.sig)
   }else{
    let Ok(meta)=std::fs::metadata(&p) else {continue};
    if !meta.is_file() || meta.len()>8*1024*1024{continue}
    let audio=Arc::new(Audio(unsafe{okw_read(wide(&p).as_ptr())}));
    if audio.0==0{continue}
    if cancel.load(Ordering::Relaxed){return Err("已取消配层".into())}
    let mut sig=[0.;5];
    if !unsafe{okw_timbre(audio.0,sig.as_mut_ptr())}{continue}
    (audio,sig)
   };
   let evidence=unsafe{okw_contact_score(audio.0,j)};
   if evidence<0.||!evidence.is_finite(){continue}
   let affinity=if tone==[0.;5]{0.}else{contact_distance(&tone,&sig,j)};
   let importance=match j{2|3|7=>0.85,4=>0.61,6=>0.78,0=>0.38,_=>0.30};
   let score=evidence+0.002*f64::from(prior)-importance*affinity;
   let label=p.to_string_lossy().to_lowercase();
   options.push(Choice{lane:j,a:Some(audio),p,id,label,sig,score});
  }
  if options.len()>=start+4{break}
 }
 // Small packs often share a bass-heavy master. Use a bounded secondary
 // score for relative brightness and concentration within the available pack.
 if j>=4 && tone!=[0.;5] && options.len()-start>=4 {
  let brightness=|v:&[f64;5]|0.30*v[2]+0.70*v[3];
  let range=|f:fn(&[f64;5])->f64|options[start..].iter().map(|c|f(&c.sig))
    .fold((f64::INFINITY,f64::NEG_INFINITY),|(lo,hi),x|(lo.min(x),hi.max(x)));
  let (lo,hi)=range(brightness);
  let (min_d,max_d)=range(|v|v[4]);
  let target=((brightness(&tone)-0.08)/0.50).clamp(0.,1.);
  let density=((tone[4]-0.17)/0.40).clamp(0.,1.);
  let weight=match j{6=>0.22,4=>0.13,7=>0.09,_=>0.04};
  for c in &mut options[start..] {
   let delta=|x:f64,a:f64,b:f64,t:f64,floor:f64|
    (x-a-(b-a)*t).abs()/(b-a).max(floor);
   c.score-=weight*(delta(brightness(&c.sig),lo,hi,target,0.04)
    +0.55*delta(c.sig[4],min_d,max_d,density,0.10));
  }
 }
 options[start..].sort_by(|a,b|b.score.total_cmp(&a.score));
 options.truncate((start+5).min(options.len()));
 let mut next=Vec::new();
 for (base,set) in &beam{
  next.push((*base-2.,set.clone()));
  for idx in start..options.len(){
   let c=&options[idx];let mut score=base+c.score;
   if set.iter().any(|&k|options[k].id==c.id||options[k].label==c.label){continue}
   for &k in set{
    let prev=&options[k];
    let dist=material_distance(&prev.sig,&c.sig);
    // Reject redundant spectra, but keep a common material across the contact and decay.
    if (prev.lane<4)==(j<4){score-=0.10*(1.-dist/0.18).max(0.);}
    if matches!((prev.lane,j),(6,7)|(6,4)|(2,3)){score-=0.08*dist;}
   }
   let mut combo=set.clone();combo.push(idx);next.push((score,combo));
  }
 }
 next.sort_by(|a,b|b.0.total_cmp(&a.0));next.truncate(18);beam=next;
 }
 if cancel.load(Ordering::Relaxed){return Err("已取消匹配".into())}
 for &idx in &beam[0].1{
  let c=&mut options[idx];
  if let Some(audio)=c.a.take(){selected.push((c.lane,audio,c.p.clone(),c.id));}
 }
 drop(options);
 // The beam excludes duplicate IDs and paths, so each winner is now unique.
 let selected=selected.into_iter().map(|(lane,a,p,id)|{
  Arc::try_unwrap(a).map(|audio|(lane,audio,p,id)).map_err(|_|"配层素材重复".to_string())
 }).collect::<Result<Vec<_>,String>>()?;
 Ok(Done::Matched(selected,key))
}
impl Session{
 fn cancel_layers(&mut self){
  if let Some(flag)=self.matching.take(){
   flag.store(true,Ordering::Relaxed);
   self.pending=None;
  }
 }
 fn match_layers(&mut self,c:&Arc<Controller>,ui:&AppWindow,manual:bool)->bool{
  if self.pending.is_some()||self.wait.is_some()||c.remote_read_only()||!ui.get_who_visible(){return false}
  let mut buf=[0u16;1024];
  let key=unsafe{okw_layer_key(self.s,buf.as_mut_ptr())};
  if key==0{return false}
  let name=String::from_utf16_lossy(&buf[..buf.iter().position(|&x|x==0).unwrap_or(buf.len())]);
  let db=c.provider().database_path().to_owned();
  let mut ids=self.ids;
  let mut paths=Vec::new();
  for j in 0..8{
   unsafe{okw_lane_path(self.s,j,buf.as_mut_ptr())}
   let path=String::from_utf16_lossy(&buf[..buf.iter().position(|&x|x==0).unwrap_or(buf.len())]);
   if !path.is_empty(){paths.push(path.to_lowercase());}
   if j!=1&&unsafe{okw_linked(self.s,j)}{ids[j as usize]=ids[1];}
  }
  let roles:Vec<i32>=[6,4,5,7,0,2,3].into_iter().filter(|&j|unsafe{okw_candidate(self.s,j)}&&(manual||unsafe{okw_linked(self.s,j)})).collect();
  if roles.is_empty(){return false}
  self.stop();self.refresh=None;self.approved=false;self.export=None;
  let(tx,rx)=mpsc::channel();
  let flag=Arc::new(std::sync::atomic::AtomicBool::new(false));
  self.matching=Some(flag.clone());self.pending=Some(rx);ui.set_who_running(true);
  info(ui,format!("正在为 {} 个声部筛选独立 WAV…",roles.len()));
  let mut tone=[0.;5];unsafe{okw_body_timbre(self.s,tone.as_mut_ptr());}
  std::thread::spawn(move||{
   let result=find_layers(tone,&db,&name,ids,roles,key,paths,flag);
   let _=tx.send(result);
  });
  true
 }
 fn draw(&mut self,ui:&AppWindow,op:i32,x:i32,y:i32)->i32{
 if ui.get_who_simple(){return 0}
 let mut ptr=std::ptr::null();let mut n=0;
 let result=unsafe{okw_draw(self.s,crate::dialogs::owner_handle(ui.window()),op,x,y,&mut ptr,&mut n)};
 if !ptr.is_null() && n>0 {
 let items=unsafe{std::slice::from_raw_parts(ptr,n as usize)}.iter().map(|v|{
 let c=v.color;
 crate::WhoItem{left:v.x,top:v.y,span:v.w,tall:v.h,tint:slint::Color::from_rgb_u8(c as u8,(c>>8) as u8,(c>>16) as u8),style:v.style,alignment:v.align,label:String::from_utf16_lossy(&v.text[..v.text.iter().position(|x|*x==0).unwrap_or(160)]).into()}
 }).collect::<Vec<_>>();
 ui.set_who_items(std::rc::Rc::new(slint::VecModel::from(items)).into());}
 result
 }
 fn stop(&mut self){MIX_JOB.fetch_add(1,Ordering::SeqCst);play_mix(None);self.cache=None;self.playing=None;unsafe{okw_reset(self.s)}}
 fn poll(&mut self,c:&Arc<Controller>,ui:&AppWindow){
 if let Some(progress)=&self.picks.progress{
  info(ui,format!("分析中 · {} / {} · 最长 30 秒，单文件不超过 32 MiB",progress.load(Ordering::Acquire),self.picks.total));
 }
 if let Some(rx)=&self.pending{
 let done=match rx.try_recv(){Ok(res)=>res,Err(mpsc::TryRecvError::Empty)=>return,Err(_)=>Err("任务已停止".into())};
 self.pending=None;
 self.picks.listen=false;self.picks.progress=None;ui.set_pick_busy(false);
 let cancelled=self.picks.cancel.take().is_some_and(|t|t.load(Ordering::Acquire));
 let was_matching=self.matching.take().is_some();
 let automatic=std::mem::take(&mut self.following);
 if std::mem::take(&mut self.discard){
  ui.set_who_running(self.refresh.is_some());
  if let Ok(Done::Printed(dir,n,_))=done{info(ui,format!("上次导出 {n} 组 · {}",dir.display()));}else{info(ui,"就绪，请重新生成");}
  return
 }
 match done{
 Ok(Done::Classified(mut rows,generation))=>{
  if cancelled||generation!=c.search_generation.load(Ordering::Acquire){info(ui,"已取消或筛选已变化，保留上次结果");}
  else{
   for row in &mut rows{if let Some(&j)=self.picks.kept.get(&row.path){row.lane=j;}}
   info(ui,format!("分析完成 · 可用 {} · 跳过 {}（时长、大小、格式或静音）",rows.len(),self.picks.total.saturating_sub(rows.len())));
   self.picks.rows=rows;self.picks.tab=0;self.picks.page=0;self.picks.draw(ui);
  }
 }
 Ok(Done::Audition(tmp,secs,ticket,gain))=>{
  if ui.get_picks_open()&&MIX_JOB.load(Ordering::SeqCst)==ticket&&(gain-ui.get_volume()).abs()<0.001{
   c.command(AudioCommand::Pause);
   if play_mix(Some(&tmp.path().join("monitor.wav"))){self.cache=Some(tmp);self.playing=Some((Instant::now(),secs,0.,ticket));self.monitor=gain;}
   else{info(ui,"播放失败，请检查默认设备");}
  }
 }

 Ok(Done::Quick(audio,path,id,generation,parts))=>{
  if !ui.get_who_visible()||!ui.get_who_simple()||generation!=c.search_generation.load(Ordering::Acquire){
   info(ui,"筛选条件已改变，请重新生成");return
  }
  if id== -1{ui.set_picks_open(false);}
  unsafe{okw_put(self.s,audio.0,1,wide(&path).as_ptr())}
  let hits=parts.iter().filter(|p|p.0>=4).count();
  ui.set_pass_layers(format!("运动素材 {}   ·   独立撞击 {}",1+parts.len()-hits,hits).into());
  self.quick_mask=if id== -1{1u32<<31}else{0};
  for (j,a,p) in parts{
   unsafe{okw_put(self.s,a.0,j,wide(&p).as_ptr())}
   self.quick_mask|=1u32<<j;
  }
  ui.set_pass_duration("".into());ui.set_pass_position(-1.);self.ids[1]=id;self.started=true;self.export=None;self.refresh=None;
  ui.set_pass_source(path.file_name().unwrap_or_default().to_string_lossy().to_string().into());
  self.run(c,ui,7,0,0);return
 }
 Ok(Done::Matched(layers,key))=>{
 if ui.get_who_visible()&&self.wait.is_none()&&unsafe{okw_layer_key(self.s,std::ptr::null_mut())}==key{
  let count=layers.len();
  for (j,a,path,id) in layers{
   if unsafe{okw_candidate(self.s,j)}{
    unsafe{okw_match(self.s,a.0,j,wide(&path).as_ptr())}
    self.ids[j as usize]=id;
   }
  }
  self.approved=false;self.export=None;
  self.draw(ui,0,0,0);self.run(c,ui,7,0,0);
  info(ui,format!("已匹配 {count} 层，其他声部保留原素材 · 正在试听"));return
 }else{info(ui,"素材或分层已改变，已忽略本次匹配");}
 }
 Ok(Done::Loaded(a,j,path,id))=>{
 if automatic {
 if self.wait.is_none() && ui.get_who_follow() && ui.get_who_visible() && c.selected.lock().unwrap().as_ref().map(|r|r.id)==Some(id) && !unsafe{okw_locked(self.s,1)}{
 unsafe{okw_follow(self.s,a.0,wide(&path).as_ptr(),(!self.started) as i32)};
 self.started=true;self.export=None;self.ids[1]=id;for j in [0,2,3,4,5,6,7]{if unsafe{okw_linked(self.s,j)}{self.ids[j as usize]=id;}}self.draw(ui,0,0,0);if unsafe{okw_take_layers(self.s)}&&self.match_layers(c,ui,false){return}self.run(c,ui,7,0,0);return
 }
 }else if unsafe{okw_locked(self.s,j)}{info(ui,"此层已锁定");}else{
 unsafe{okw_put(self.s,a.0,j,wide(&path).as_ptr())};self.ids[j as usize]=id;
 if j==1{
  self.started=true;self.export=None;
  for k in [0,2,3,4,5,6,7]{if unsafe{okw_linked(self.s,k)}{self.ids[k as usize]=id;}}
  self.draw(ui,0,0,0);
  if unsafe{okw_take_layers(self.s)}{
   if !self.match_layers(c,ui,false){self.run(c,ui,7,0,0);}
   return
  }
 }
 info(ui,format!("已加入 {} · 点「试听」 试听，Grain 可切换颗粒模式",path.file_name().unwrap().to_string_lossy()));}}
 Ok(Done::Printed(dir,n,wave))=>{if self.refresh.is_none(){if ui.get_who_simple(){if let Some(v)=wave{v.show(ui);}}self.export=Some(dir);}info(ui,format!("已导出 {n} 组 · 拖出第 1 组，或点击「开 RPP」查看全部。「打开目录」 打开目录。"));}
 Ok(Done::Heard(tmp,pk,lufs,secs,job,volume,bins,wave))=>{
 if ui.get_who_simple() && self.refresh.is_none() && MIX_JOB.load(Ordering::SeqCst)==job{wave.show(ui);}
 if self.refresh.is_some(){info(ui,"参数已更新，正在准备新的试听…");}
 else if MIX_JOB.load(Ordering::SeqCst)!=job||(ui.get_volume()-volume).abs()>0.001{info(ui,"素材或音量已改变，请重新试听");}
 else if lufs.is_some_and(|l|l> -9.)&&!self.approved{
 self.approved=true;info(ui,format!("预计 {:.1} LUFS-I，超过 −9。请调低试听推子，或再次点击「试听」 确认。",lufs.unwrap()));}
 else if play_mix(Some(&tmp.path().join("monitor.wav"))){
 unsafe{okw_wave(self.s,bins.as_ptr(),secs)}
 self.monitor=volume;self.approved=false;self.cache=Some(tmp);self.playing=Some((Instant::now(),secs,pk,job));
 info(ui,format!("当前合成 · {:.1} dB 监听 · {} · 可在 Whoosh 预设页开启调参自动试听",ui.get_volume_db(),lufs.map_or("短音".to_string(),|l|format!("{l:.1} LUFS-I"))));}
 else{info(ui,"播放失败，请检查 Windows 默认设备");}}
 Err(msg) if was_matching && self.wait.is_none() && ui.get_who_visible()=>{
  self.run(c,ui,7,0,0);info(ui,format!("配层未完成，保留当前声音 · {msg}"));return
 }
 Err(msg)=>info(ui,msg)}
 self.draw(ui,0,0,0);
 }
 if let Some((start,dur,pk,job))=self.playing{
 let t=start.elapsed().as_secs_f32()/dur;
 if t>=1. && MIX_JOB.load(Ordering::SeqCst)==job && !ui.get_picks_open() && unsafe{okw_repeat(self.s)} &&
 self.wait.is_none() && self.pending.is_none() && ui.get_who_visible() && (ui.get_volume()-self.monitor).abs()<0.001 &&
 self.cache.as_ref().is_some_and(|tmp|play_mix(Some(&tmp.path().join("monitor.wav")))){
 self.playing=Some((Instant::now(),dur,pk,job));unsafe{okw_peak(self.s,pk,0.)}
 }else if t>=1. || MIX_JOB.load(Ordering::SeqCst)!=job{self.playing=None;unsafe{okw_reset(self.s)}}else{unsafe{okw_peak(self.s,pk,t)}}
 if ui.get_who_simple()&&!ui.get_picks_open(){ui.set_pass_position(if self.playing.is_none(){-1.}else if t>=1.{0.}else{t});}
 self.draw(ui,0,0,0);
 }
 if let Some(t)=self.wait {
 if !ui.get_who_follow() {self.wait=None;}
 else if self.pending.is_none() && t.elapsed().as_millis()>=260 && (ui.get_waveform_ready() || t.elapsed().as_secs()>15) {
 self.wait=None;self.run(c,ui,18,0,0);
 }}
 if let Some(t)=self.refresh{
 if !ui.get_who_visible() || self.wait.is_some(){self.refresh=None;}
 else if self.pending.is_none()&&t.elapsed().as_millis()>=135{
 self.refresh=None;self.stop();self.run(c,ui,7,0,0);
 }}
 ui.set_who_running(self.refresh.is_some()||self.wait.is_some()||self.pending.is_some()||self.playing.is_some());
 }
 fn run(&mut self,c:&Arc<Controller>,ui:&AppWindow,op:i32,x:i32,y:i32){
 if self.s==0{self.s=unsafe{okw_new()};if self.s==0{info(ui,"初始化失败");return}}
 if matches!(op,0|7|8|10|14|16|17){self.refresh=None;}
 if matches!(op,0|10|14)||matches!(op,16|17)&&ui.get_who_follow(){self.cancel_layers();}
 if ui.get_who_simple() && matches!(op,0|7|10|14|23){ui.set_pass_position(-1.);}
 if ui.get_who_simple()&&(30..=39).contains(&op){
  if let Err(e)=self.pick_action(c,ui,op,x){info(ui,e)}return
 }
 if op==10&&ui.get_who_simple(){self.picks.cancel();self.discard=self.pending.is_some();}
 if op==10{self.wait=None;self.stop();ui.set_who_running(self.pending.is_some());ui.set_who_items(Default::default());return}
 if op==11{self.poll(c,ui);return}
 if ui.get_who_simple(){
  if op==0{if ui.get_picks_open(){self.picks.draw(ui);}ui.set_who_running(self.pending.is_some());info(ui,"智能生成自动组合素材 · 落点以最近点为零 · 松开推子自动试听");return}
  if op==23{if ui.get_picks_open(){ui.set_picks_open(false);self.picks.cancel();if self.picks.listen{self.discard=true;}}ui.set_pass_duration("".into());
   self.approved=false;self.export=None;
   if self.started{self.stop();self.refresh=Some(Instant::now());ui.set_who_running(true);}
   return
  }
  if matches!(op,24|25){
   if self.pending.is_some(){info(ui,"请等待本次生成结束");return}
   if op==24{
    match crate::dialogs::choose_folder(true,crate::dialogs::owner_handle(ui.window())){
     Ok(Some(path))=>{ui.set_impact_folder(path.to_string_lossy().to_string().into());self.impact_dir=Some(path);}
     Ok(None)=>return,Err(msg)=>{info(ui,msg);return}
    }
   }else{self.impact_dir=None;ui.set_impact_folder("".into());}
   info(ui,"取材范围已更新，下次生成生效");return
  }
  if op==22 && self.quick_mask>>31!=0{
   if let Err(e)=self.pick_action(c,ui,38,0){info(ui,e)}return
  }
  if matches!(op,20|21|22){
   let folder=if ui.get_pass_impact()>0{self.impact_dir.clone()}else{None};
   let op=if op==22{21}else{op};
   if c.remote_read_only(){info(ui,"请先切换到本地音效库");return}
   if self.pending.is_some(){info(ui,"正在生成，请稍候");return}
   if op==21 && ui.get_ai_batch_searching(){info(ui,"请等筛选完成后再生成");return}
   let generation=c.search_generation.load(Ordering::Acquire);
   let picked=if op==20{
    let state=c.slice.lock().unwrap();
    let Some(s)=state.source.as_ref().filter(|s|!s.remote&&ui.get_waveform_ready())else{info(ui,"请选中音效并等待波形载入");return};
    if c.selected.lock().unwrap().as_ref().map(|f|f.id)!=Some(s.file.id){info(ui,"波形切换中");return}
    let (a,b)=state.selection.as_ref().filter(|k|k.source.file.id==s.file.id).map(|k|(k.range.start_seconds(),k.range.end_seconds())).unwrap_or((0.,s.file.duration));
    Some((PathBuf::from(&s.file.file_path),s.file.id,a,b.min(a+30.)))
   }else{None};
   let mut req=c.request.lock().unwrap().clone();
   if op==21&&!c.result_pages.lock().unwrap().matches_current_request(&req){info(ui,"正在更新筛选结果，请稍候");return}
   let provider=c.provider();
   let previous=self.ids[1];
   let checked=c.multi_selection.lock().unwrap().clone();
   let use_checked=checked.len()>1;
   let visible_only=use_checked||ui.get_timbre_visible()||ui.get_ai_batch_searching()||c.window_coverage.lock().unwrap().is_none();
   let visible=if picked.is_none(){
    c.records.lock().unwrap().iter().filter(|f|!use_checked||checked.contains(&f.id)).cloned().collect::<Vec<_>>()
   }else{Vec::new()};
   if picked.is_none()&&visible.is_empty(){info(ui,"当前筛选结果为空");return}
   self.stop();self.refresh=None;self.approved=false;self.export=None;
   let(tx,rx)=mpsc::channel();self.pending=Some(rx);ui.set_who_running(true);
   info(ui,if op==20{"正在生成选中片段…"}else if use_checked{"正在从多选素材中生成…"}else{"正在从筛选结果中生成…"});
   std::thread::spawn(move||{
    let result=(||->Result<Done,String>{
     let mut pool=Vec::new();
     let random=uuid::Uuid::new_v4().as_u128();
     let (path,id,a,b)=if let Some(p)=picked{p}else{
      let mut rows=visible;
      if !visible_only{
       req.cursor=None;req.page=None;req.offset=0;req.limit=64;req.filters.wav_only=true;
       let page=provider.search(&req).map_err(|e|e.to_string())?;
       if page.total_count_exact{
        let count=page.total_count as usize;
        if count>req.limit{
         req.offset=(random as usize%count)/req.limit*req.limit;
         rows=provider.search(&req).map_err(|e|e.to_string())?.results;
        }else{rows=page.results;}
       }
      }
      rows.retain(|f|!f.missing&&f.duration>0.&&Path::new(&f.file_path).extension().is_some_and(|e|e.eq_ignore_ascii_case("wav")||e.eq_ignore_ascii_case("bwf")));
      pool=rows.iter().map(|f|PathBuf::from(&f.file_path)).collect();
      if rows.len()>1{rows.retain(|f|f.id!=previous);}
      if rows.is_empty(){return Err("抽取范围内没有可用 WAV，请筛选 WAV 或使用选中生成".into())}
      let f=&rows[(random>>64) as usize%rows.len()];
      (PathBuf::from(&f.file_path),f.id,0.,f.duration.min(30.))
     };
     if b<=a{return Err("片段为空".into())}
     let fx=Fx{path:path.clone(),track:2,..Default::default()};
     match source(fx,a,b,1,id)?{Done::Loaded(audio,_,p,id)=>{
      let parts=quick_parts(&audio,&path,pool,folder.as_deref(),random as usize)?;
      let _=p;
      Ok(Done::Quick(audio,path,id,generation,parts))
     },_=>unreachable!()}
    })();
    let _=tx.send(result);
   });
   return
  }
  if matches!(op,7|8)&&!self.started{info(ui,"请先用选中音效或筛选结果生成");return}
 }
 if matches!(op,0|16|17) && ui.get_who_follow(){
 self.stop();self.approved=false;self.wait=Some(Instant::now());ui.set_who_running(true);
 if op==0{self.draw(ui,0,0,0);}
 info(ui,"正在读取选中的 WAV 或波形选区…");return
 }
 if self.wait.is_some() && matches!(op,7|8){return}
 let mut cmd=op;
 if op<=3{
 let req=self.draw(ui,op,x,y);
 if op==0 {ui.set_who_running(self.pending.is_some());}
 if req==9{
 self.approved=false;
 if self.wait.is_none()&&self.matching.is_none(){self.refresh=Some(Instant::now());ui.set_who_running(true);}
 return}
 if req!=0{self.refresh=None;}
 if req==11{self.cancel_layers();ui.set_who_running(self.pending.is_some()||self.playing.is_some()||self.wait.is_some());info(ui,"已关闭自动配层，保留当前声音");return}
 if req==12{self.ids=[0;8];}
 if req==10||matches!(req,7|12)&&unsafe{okw_take_layers(self.s)}{
  if req==10{unsafe{okw_take_layers(self.s)};}
  self.cancel_layers();
  if self.match_layers(c,ui,req==10){return}
  if req==10{info(ui,"当前无可替换声部，或素材仍在加载");return}
 }
 if matches!(req,3|5|7|12){self.cancel_layers();}
 cmd=match req{1=>7,2=>8,3=>14,4=>15,5=>{self.stop();for j in [0,2,3,4,5,6,7]{if unsafe{okw_linked(self.s,j)}{self.ids[j as usize]=self.ids[1];}}self.approved=false;info(ui,"已为可用层分配 Body 素材 · 保留独立 WAV 与锁定层");7},
 7|12=>{self.stop();self.approved=false;7},8=>{info(ui,"请先解锁 Body 层");return},
 6=>{info(ui,"请先选中一条 WAV 加载到 Body 层");return},_=>{if op==1||op==2{self.approved=false;}return}};
 }
 if matches!(cmd,4|5|14){self.cancel_layers();}
 if cmd==14||cmd==7&&self.playing.is_some(){self.stop();self.draw(ui,0,0,0);info(ui,"已停止试听");return}
 if self.pending.is_some(){info(ui,"正在处理，请稍候");return}
 if matches!(cmd,9|12|13|15){
 let Some(dir)=&self.export else{info(ui,"请先导出分轨");return};
 if cmd==15{let _=std::process::Command::new("explorer.exe").arg(dir).spawn();return}
 if cmd==9{let exe=Path::new(r"C:\Program Files\REAPER (x64)\reaper.exe");
 if std::process::Command::new(exe).arg("-newtab").arg(dir.join("Whoosh.rpp")).spawn().is_err(){info(ui,"请从 「打开目录」 打开 Whoosh.rpp");}return}
 let mut paths=if cmd==12{vec![dir.join("01_Mix.wav")]}else{
 std::fs::read_dir(dir).into_iter().flatten().flatten().map(|e|e.path()).filter(|p|p.file_name().is_some_and(|x|x.to_string_lossy().starts_with("01_")&&x!="01_Mix.wav"&&x.to_string_lossy().ends_with(".wav"))).collect::<Vec<_>>()};
 paths.sort();if !paths.is_empty(){let _=audiolib_windows::drag_files(&paths);crate::window_repaint::finish_native_drag(ui.window());}return
 }
 let j=if cmd==18{1}else{unsafe{okw_sel(self.s)}};
 if cmd==6{
 let id=self.ids[j as usize];
 if id<=0||!c.records.lock().unwrap().iter().any(|f|f.id==id){info(ui,"请先从当前结果页加入该层的参考素材");return}
 ui.set_who_visible(false);c.find_similar_row(ui,id);return
 }
 let (tx,rx)=mpsc::channel();
 if cmd==4||cmd==5||cmd==18{
 if unsafe{okw_locked(self.s,j)}{info(ui,"请先解除当前层的 L 锁定");return}
 if c.remote_read_only(){info(ui,"仅支持本地素材");return}
 let (path,id,a,b)=if cmd==5{
 let records=c.records.lock().unwrap();let list=records.iter().filter(|f|!f.missing&&f.id!=self.ids[j as usize]&&f.duration>0.).collect::<Vec<_>>();
 if list.is_empty(){info(ui,"当前结果页没有其它素材");return}
 let f=list[uuid::Uuid::new_v4().as_u128() as usize%list.len()];(PathBuf::from(&f.file_path),f.id,0.,f.duration.min(10.))
 }else{
 let state=c.slice.lock().unwrap();let Some(s)=state.source.as_ref().filter(|s|!s.remote&&ui.get_waveform_ready())else{info(ui,"请选择本地素材并等待波形就绪");return};
 if c.selected.lock().unwrap().as_ref().map(|f|f.id)!=Some(s.file.id){info(ui,"波形切换中，请稍后再试");return}
 let (a,b)=state.selection.as_ref().filter(|k|k.source.file.id==s.file.id).map(|k|(k.range.start_seconds(),k.range.end_seconds())).unwrap_or((0.,s.file.duration));
 (PathBuf::from(&s.file.file_path),s.file.id,a,b)};
 let b=if cmd==18{b.min(a+30.)}else{b};if b-a>30.||b<=a{info(ui,"请框选 30 秒以内的非空片段");return}
 let mut fx=FX.lock().unwrap().clone().filter(|v|cmd!=5&&v.path==path).unwrap_or(Fx{path,..Default::default()});
 if cmd!=5{fx.cuts=studio::cuts();}
 fx.pro.chain=None;fx.track=2;
 self.following=cmd==18;self.approved=false;info(ui,"正在准备所选片段…");
 std::thread::spawn(move||{let _=tx.send(source(fx,a,b,j,id));});
 }else if cmd==7||cmd==8{
 let preview=cmd==7;let job=Snapshot(unsafe{if ui.get_who_simple(){okw_quick(self.s,preview as i32,ui.get_pass_pitch(),ui.get_pass_pan(),ui.get_pass_speed(),ui.get_pass_impact(),ui.get_pass_size(),ui.get_pass_offset(),self.quick_mask,ui.get_pass_motion())}else{okw_snapshot(self.s,preview as i32)}});
 if job.0==0{info(ui,"请启用至少一层，并检查 WAV / Grain 层是否已加载");return}
 if ui.get_who_simple(){unsafe{okw_fades(job.0,ui.get_pass_in(),ui.get_pass_out())}}
 if preview{self.stop();c.command(AudioCommand::Pause);}
 let ticket=MIX_JOB.load(Ordering::SeqCst);let gain=ui.get_volume().clamp(0.,1.);
 info(ui,if preview{"正在生成试听…"}else{"后台导出 WAV、分轨和 REAPER 工程…"});
 std::thread::spawn(move||{let _=tx.send(generate(job,preview,gain,ticket));});
 }else{return}
 self.pending=Some(rx);ui.set_who_running(true);
 }
}
pub(super) fn bind(c:Arc<Controller>,ui:&AppWindow){
 let make_session=||std::cell::RefCell::new(Session{picks:Picks::default(),quick_mask:0,impact_dir:None,matching:None,s:0,discard:false,pending:None,cache:None,playing:None,export:None,ids:[0;8],monitor:0.,approved:false,wait:None,following:false,started:false,refresh:None});
 let session=make_session();let simple=make_session();
 ui.on_who_action(move|op,x,y|{if let Some(ui)=c.ui.upgrade(){let current=if ui.get_who_simple(){&simple}else{&session};if let Ok(mut s)=current.try_borrow_mut(){s.run(&c,&ui,op,x,y)}}});
}

unsafe extern "C" {
 fn okw_profile(a:usize,out:*mut f64)->bool;
 fn okw_listen(a:usize,pcm:*mut i16,capacity:i32,rate:*mut i32,gain:f64)->i32;
}
const ROLES:[&str;8]=["空气 Air","主体 Body","摩擦 Texture","尾流 Wake","起音 Crack","重量 Weight","撞击 Punch","余震 Resonance"];
#[derive(Clone,Debug)]
struct Pick { path:PathBuf, lane:usize, detail:String }
fn read_pick(p:&Path)->Option<Audio>{
 if !quick_wav(p)||std::fs::metadata(p).ok()?.len()>32*1024*1024{return None}
 let a=Audio(unsafe{okw_read(wide(p).as_ptr())});
 (a.0!=0).then_some(a)
}
fn analyze_pick(p:&Path)->Option<Pick>{
 let a=read_pick(p)?;
 let mut f=[0f64;9];if !unsafe{okw_profile(a.0,f.as_mut_ptr())}||!f.iter().all(|v|v.is_finite()){return None}
 let [low,mid,upper,high,_,secs,attack,tail,flux]=f;
 let bright=upper.hypot(high);
 let label=p.file_stem()?.to_string_lossy().to_lowercase();
 let tags=["air wind breeze 风 气流","swing pass by whoosh swish 挥 掠","cloth scrape rustle friction 衣 摩擦","wake trail stream 尾流","snap crack click pop 碎 脆","sub boom rumble low 低频 重低","impact punch hit slam stone wood 撞 击","ring resonance reverb bell metal 金属 余震 共鸣"];
 let mut score=[bright+tail*0.5-flux,0.47+0.43*mid+0.36*tail-0.3*attack,0.4+flux+bright*0.36,tail*0.78+0.3*secs.min(2.)-0.3*flux,
  attack+bright*0.62+flux*0.5,low*0.95+attack*0.55+flux*0.3,attack*0.95+flux*0.7+mid*0.52,tail*0.54+attack*0.69+mid*0.42];
 for (j,words) in tags.iter().enumerate(){
  if words.split_whitespace().any(|t|label.split(|c:char|!c.is_alphabetic()).any(|s|s==t)||(!t.is_ascii()&&label.contains(t))){score[j]+=1.3;}
 }
 let lane=(0..8).max_by(|&i,&j|score[i].total_cmp(&score[j]))?;
 let band=if low>0.70{"低频"}else if bright>0.70{"高频"}else{"中频"};
 Some(Pick{path:p.to_owned(),lane,detail:format!("{secs:.2} s · {band}")})
}
type PickMap=std::collections::BTreeMap<PathBuf,usize>;
fn pick_file()->Result<PathBuf,String>{Ok(base()?.join("curated-v1.json"))}
fn load_picks(path:&Path)->Result<PickMap,String>{
 let data=match std::fs::read(path){Ok(v)=>v,Err(e) if e.kind()==std::io::ErrorKind::NotFound=>return Ok(PickMap::new()),Err(e)=>return Err(e.to_string())};
 let m:PickMap=serde_json::from_slice(&data).map_err(|e|format!("精选记录读取失败 · {e}"))?;
 if m.values().any(|&x|x>7){return Err("精选角色无效".into())}Ok(m)
}
fn save_pick(file:&Path,path:&Path,lane:Option<usize>)->Result<PickMap,String>{
 let parent=file.parent().ok_or("目录无效")?;
 std::fs::create_dir_all(parent).map_err(|e|e.to_string())?;
 let mut m=load_picks(file)?;
 if let Some(j)=lane{m.insert(path.to_owned(),j);}else{m.remove(path);}
 let mut t=tempfile::NamedTempFile::new_in(parent).map_err(|e|e.to_string())?;
 serde_json::to_writer(t.as_file_mut(),&m).map_err(|e|e.to_string())?;
 t.as_file().sync_all().map_err(|e|e.to_string())?;
 t.persist(file).map_err(|e|e.to_string())?;
 Ok(m)
}
fn curated(m:PickMap,seed:usize,generation:u64)->Result<Done,String>{
 let mut groups:[Vec<PathBuf>;8]=Default::default();
 for(p,j)in m{groups[j].push(p);}
 let mut parts=Vec::new();let mut body=None;
 for j in [1,0,2,3,6,5,4,7]{
  let g=&groups[j];if g.is_empty(){continue}
  for k in 0..g.len().min(16){
   let p=&g[(seed.rotate_left(j as u32*7)%g.len()+k)%g.len()];
   let Some(a)=read_pick(p)else{continue};
   let mut profile=[0.;9];if !unsafe{okw_profile(a.0,profile.as_mut_ptr())}{continue}
   if j<4&&body.is_none(){body=Some((a,p.clone()));}else{parts.push((j as i32,a,p.clone()));}
   break
  }
 }
 let (a,p)=body.ok_or("请先精选至少一条可用的运动素材，优先使用 Body")?;
 Ok(Done::Quick(a,p,-1,generation,parts))
}
fn listen_pick(p:&Path,gain:f32)->Result<(tempfile::TempDir,f32),String>{
 let a=read_pick(p).ok_or("文件不可读或已移动")?;
 let mut profile=[0.;9];if !unsafe{okw_profile(a.0,profile.as_mut_ptr())}{return Err("素材过长或无有效声音".into())}
 let mut pcm=vec![0i16;2*384000*6];let mut rate=0;
 let n=unsafe{okw_listen(a.0,pcm.as_mut_ptr(),(pcm.len()/2)as i32,&mut rate,gain.clamp(0.,0.30) as f64)};
 if n<=0||rate<8000{return Err("无法试听该文件".into())}
 let size=n as u32*4;let mut data=Vec::with_capacity(size as usize+44);
 data.extend_from_slice(b"RIFF");data.extend((36+size).to_le_bytes());data.extend_from_slice(b"WAVEfmt ");
 for z in [16u32,131073,rate as u32,rate as u32*4,1048580,0x61746164,size]{data.extend(z.to_le_bytes());}
 for x in &pcm[..2*n as usize]{data.extend(x.to_le_bytes());}
 let dir=tempfile::tempdir().map_err(|e|e.to_string())?;
 std::fs::write(dir.path().join("monitor.wav"),data).map_err(|e|e.to_string())?;
 Ok((dir,n as f32/rate as f32))
}
#[derive(Default)]
struct Picks{
 rows:Vec<Pick>,kept:PickMap,page:usize,tab:i32,shown:Vec<Pick>,cancel:Option<CancelLayers>,progress:Option<Arc<std::sync::atomic::AtomicUsize>>,total:usize,listen:bool
}
impl Picks{
 fn draw(&mut self,ui:&AppWindow){
  let mut items=if self.tab==3{self.kept.iter().map(|(p,&lane)|Pick{path:p.clone(),lane,detail:if lane<4{"运动"}else{"撞击"}.into()}).collect::<Vec<_>>()}else{self.rows.iter().filter(|p|self.tab==0||(self.tab==1)==(p.lane<4)).cloned().collect()};
  let pages=items.len().div_ceil(5).max(1);self.page=self.page.min(pages-1);
  self.shown=items.drain(self.page*5..).take(5).collect();
  let rows:Vec<_>=self.shown.iter().map(|p|crate::PickRow{name:p.path.file_name().unwrap_or_default().to_string_lossy().to_string().into(),lane:p.lane as i32,role:ROLES[p.lane].into(),detail:p.detail.clone().into(),kept:self.kept.contains_key(&p.path)}).collect();
  ui.set_pick_rows(std::rc::Rc::new(slint::VecModel::from(rows)).into());
  ui.set_pick_page(format!("{} / {pages}",self.page+1).into());
  ui.set_pick_tab(self.tab);
  let n=self.rows.iter().filter(|p|p.lane<4).count();
  ui.set_pick_count(format!("运动 {n}   撞击 {}   已精选 {}",self.rows.len()-n,self.kept.len()).into());
 }
 fn cancel(&self){if let Some(t)=&self.cancel{t.store(true,Ordering::Release)}}
}
impl Session{
 fn pick_action(&mut self,c:&Arc<Controller>,ui:&AppWindow,op:i32,x:i32)->Result<(),String>{
  if op==30&&self.pending.is_some()&&self.picks.cancel.is_none(){ui.set_picks_open(false);return Err("请等待生成完成".into())}
  if op==39||op==36||op==30{
   self.refresh=None;self.stop();ui.set_pass_position(-1.);
   if self.picks.listen{self.discard=self.pending.is_some();}
   if op==39{self.picks.cancel();}
   if op==30{
    self.picks.kept=load_picks(&pick_file()?)?;
    if self.picks.rows.is_empty()&&!self.picks.kept.is_empty(){self.picks.tab=3;}
    self.picks.draw(ui);info(ui,"分析本页或多选的短 WAV · 最多 200 条 · 点击角色可切换");
   }else{info(ui,if op==36{"已停止试听"}else{"已返回合成"});}
   return Ok(())
  }
  if op==31&&self.picks.cancel.is_some(){self.picks.cancel();info(ui,"正在取消…");return Ok(())}
  if op==32||op==37{
   if op==32{self.picks.tab=x.clamp(0,3);self.picks.page=0;}else{self.picks.page=self.picks.page.saturating_add_signed(x as isize);}
   self.picks.draw(ui);return Ok(())
  }
  if self.pending.is_some(){return Err("请等当前任务完成".into())}
  if c.remote_read_only(){return Err("请先切换到本地音效库".into())}
  if matches!(op,34|35){
   let p=self.picks.shown.get(x as usize).ok_or("请重新选择素材")?.clone();
   let lane=if op==34{(p.lane+1)%8}else{p.lane};
   let kept=self.picks.kept.contains_key(&p.path);
   if op==35||kept{self.picks.kept=save_pick(&pick_file()?,&p.path,if op==35&&kept{None}else{Some(lane)})?;}
   for row in &mut self.picks.rows{if row.path==p.path{row.lane=lane;}}
   self.picks.draw(ui);info(ui,format!("{} · {}",if op==34{ROLES[lane]}else if kept{"已取消精选"}else{"已精选"},p.path.display()));return Ok(())
  }
  self.stop();ui.set_pass_position(-1.);self.refresh=None;
  let(tx,rx)=mpsc::channel();
  if op==31{
   if ui.get_ai_batch_searching(){return Err("请等待搜索完成".into())}
   let ids=c.multi_selection.lock().unwrap().clone();
   let paths=c.records.lock().unwrap().iter().filter(|f|!f.missing&&(ids.len()<2||ids.contains(&f.id))&&quick_wav(Path::new(&f.file_path))).take(200).map(|f|PathBuf::from(&f.file_path)).collect::<Vec<_>>();
   if paths.is_empty(){return Err("当前页或多选范围没有 WAV".into())}
   let generation=c.search_generation.load(Ordering::Acquire);
   let cancel=Arc::new(std::sync::atomic::AtomicBool::new(false));self.picks.cancel=Some(cancel.clone());
   let progress=Arc::new(std::sync::atomic::AtomicUsize::new(0));self.picks.progress=Some(progress.clone());self.picks.total=paths.len();
   ui.set_pick_busy(true);info(ui,"正在分析…");
   std::thread::spawn(move||{
    let mut picks=Vec::new();
    for p in paths{
     if cancel.load(Ordering::Acquire){break}
     if let Some(r)=analyze_pick(&p){picks.push(r);}
     progress.fetch_add(1,Ordering::Release);
    }
    let _=tx.send(Ok(Done::Classified(picks,generation)));
   });
  }else if op==33{
   let p=self.picks.shown.get(x as usize).ok_or("请选择素材")?.path.clone();
   let gain=ui.get_volume();let ticket=MIX_JOB.load(Ordering::SeqCst);
   self.picks.listen=true;info(ui,format!("原声试听 · {}",p.display()));
   std::thread::spawn(move||{let _=tx.send(listen_pick(&p,gain).map(|(tmp,sec)|Done::Audition(tmp,sec,ticket,gain)));});
  }else if op==38{
   let m=load_picks(&pick_file()?)?;
   if !m.values().any(|&j|j<4){return Err("请先精选至少一个运动素材".into())}
   let generation=c.search_generation.load(Ordering::Acquire);
   self.approved=false;self.export=None;info(ui,"正在用精选素材生成…");
   std::thread::spawn(move||{let _=tx.send(curated(m,uuid::Uuid::new_v4().as_u128() as usize,generation));});
  }else{return Ok(())}
  self.pending=Some(rx);ui.set_who_running(true);Ok(())
 }
}
