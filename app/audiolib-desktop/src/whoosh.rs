use super::*;
#[path="whoosh_takes.rs"] mod takes;
use takes::Settings as PassSettings;
#[path="whoosh_source.rs"] mod selection;
use selection::{Change,View};
#[path="whoosh_bank.rs"] mod bank;
#[path="whoosh_browser.rs"] mod browser;
type Preview = (Arc<tempfile::TempDir>,f32);

fn settings(ui:&AppWindow)->PassSettings {
 PassSettings{pitch:ui.get_pass_pitch(),pan:ui.get_pass_pan(),speed:ui.get_pass_speed(),
  size:ui.get_pass_size(),motion:ui.get_pass_motion(),impact:ui.get_pass_impact(),offset:ui.get_pass_offset(),
  direction:ui.get_pass_direction(),distance:ui.get_pass_distance(),doppler:ui.get_pass_doppler(),
  curve:ui.get_pass_curve(),duration:ui.get_pass_duration(),fps:ui.get_pass_fps()}
}
fn apply_take(ui:&AppWindow,t:PassSettings){
 ui.set_pass_pitch(t.pitch);ui.set_pass_pan(t.pan);ui.set_pass_speed(t.speed);
 ui.set_pass_size(t.size);ui.set_pass_motion(t.motion);ui.set_pass_impact(t.impact);
 ui.set_pass_direction(t.direction);ui.set_pass_distance(t.distance);ui.set_pass_doppler(t.doppler);
 ui.set_pass_curve(t.curve);ui.set_pass_fps(t.fps);ui.set_pass_duration(t.duration);
 ui.set_pass_offset(t.offset);
 if t.motion==0||t.impact==0{ui.set_pass_solo(0);}
}
fn open_project(ui:&AppWindow,dir:&Path){
 match oklayer::open_reaper(&dir.join("Whoosh.rpp")){
  Ok(())=>info(ui,"已请求 REAPER 在新标签页打开分轨工程"),
  Err(e)=>info(ui,format!("已保留分轨 · {e}"))
 }
}
#[path="whoosh_scope.rs"] mod scope;
use std::{path::{PathBuf,Path},os::windows::ffi::OsStrExt,sync::mpsc::{self,Receiver},time::Instant};
#[repr(C)]
struct Item {x:f32,y:f32,w:f32,h:f32,color:u32,style:i32,align:i32,text:[u16;160]}
unsafe extern "C"{
 fn okw_quick(s:usize,preview:i32,pitch:i32,pan:i32,speed:i32,impact:i32,size:i32,offset:i32,mask:u32,
  motion:i32,duck:i32,direction:i32,distance:i32,doppler:i32,curve:i32,duration:i32,fps:i32)->usize;
 fn okw_strike_source(s:usize,j:i32,a:usize);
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
 fn okw_contact(job:usize)->f32;
 fn okw_dropjob(job:usize);
 fn okw_draw(s:usize,owner:usize,op:i32,x:i32,y:i32,out:*mut *const Item,count:*mut i32)->i32;
}
fn wide(p:&Path)->Vec<u16>{p.as_os_str().encode_wide().chain(Some(0)).collect()}
struct Audio(usize);
impl Drop for Audio{fn drop(&mut self){unsafe{okw_release(self.0)}}}
struct Snapshot(usize);
impl Drop for Snapshot{fn drop(&mut self){unsafe{okw_dropjob(self.0)}}}
impl Snapshot{fn render(mut self,p:&Path)->i32{unsafe{okw_render(std::mem::take(&mut self.0),wide(p).as_ptr())}}}
enum Done{
 Quick(Audio,PathBuf,i64,u64,QuickParts),
 Loaded(Audio,i32,PathBuf,i64),
 Matched(Vec<(i32,Audio,PathBuf,i64)>,u64),
 Printed(PathBuf,i32,bool),
 Heard(Arc<tempfile::TempDir>,f32,Option<f32>,f32,u64,f32,[f32;140],Vec<u8>,f32),
}
type CancelLayers=Arc<std::sync::atomic::AtomicBool>;
struct Session{
 saving:[Arc<AtomicBool>;2],bank:browser::Browser,origins:[Option<PathBuf>;2],
 takes:[PassSettings;4], previews:[Option<Preview>;4],active:usize,
 stems:Option<Preview>,hit_id:i64,
 quick_view:Option<View>,from_pool:bool,
 quick_mask:u32,impact_dir:Option<PathBuf>,
 matching:Option<CancelLayers>,
 s:usize,discard:bool,pending:Option<Receiver<Result<Done,String>>>,cache:Option<Arc<tempfile::TempDir>>,playing:Option<(Instant,f32,f32,u64)>,
 export:Option<PathBuf>,stale_export:bool,ids:[i64;8],monitor:f32,approved:bool,wait:Option<Instant>,following:bool,started:bool,refresh:Option<Instant>,
}
impl Drop for Session{fn drop(&mut self){if self.s!=0{unsafe{okw_free(self.s)}}}}
fn base()->Result<PathBuf,String>{
 let b=std::env::var_os("LOCALAPPDATA").ok_or("缺少本地目录")?;
 Ok(PathBuf::from(b).join("AudioLibEdits").join("Whoosh"))
}
// Only accept a range belonging to the same published file as the current row.
// Selection admission uses the same lock order as publish_wave_source.
fn current_view(c:&Controller,ui:&AppWindow)->Option<View>{
 let latest=c.latest_selection.try_lock().ok()?;
 let library=c.library_generation.load(Ordering::Acquire);
 let provider=c.source_generation.load(Ordering::Acquire);
 let row=c.selected.lock().unwrap().as_ref().map(|f|(f.id,PathBuf::from(&f.file_path)));
 let row=row.filter(|(id,_)|!latest.as_ref().is_some_and(|job|job.id!=*id));
 let mut view=View{library,provider,row,clip:None};
 if let Some((id,path))=&view.row{
  let state=c.slice.lock().unwrap();
  if let Some(s)=state.source.as_ref()
   && !s.remote && ui.get_waveform_ready() && !s.file.missing
   && s.file.id==*id && path==Path::new(&s.file.file_path)
   && s.library_generation==library && s.source_generation==provider
   && ui.get_wave_selection_identity().as_str()==s.request_key()
  {
   let (a,b)=match &state.selection{
    Some(k) if k.source.request_key()==s.request_key()=>(k.range.start_seconds(),k.range.end_seconds()),
    Some(_)=>return Some(view),
    None=>(0.,s.file.duration),
   };
   view.clip=Some((s.request_key().to_owned(),a,b));
  }
 }
 Some(view)
}

// A quick take owns its in-memory audio. Re-read the chosen range even if an
// asset was replaced in place with the same byte length and file timestamps.
fn quick_audio(fx:Fx,start:f64,end:f64)->Result<Audio,String>{
 let tmp=tempfile::tempdir().map_err(|e|e.to_string())?;
 let wav=tmp.path().join("source.wav");
 studio::print_wav(fx,start,end,&wav)?;
 let decoded=Audio(unsafe{okw_read(wide(&wav).as_ptr())});
 if decoded.0==0{return Err("解码失败，请框选更短的片段".into())}
 Ok(decoded)
}

fn source(fx:Fx,start:f64,end:f64,j:i32,id:i64)->Result<Done,String>{
 // Advanced presets refer to persistent paths. Keep those paths stable for
 // identical audio, but never serve stale samples from a metadata-only cache.
 use std::{hash::{Hash,Hasher},io::Read};
 let root=base()?.join("Sources");
 std::fs::create_dir_all(&root).map_err(|e|e.to_string())?;
 let scratch=tempfile::tempdir_in(&root).map_err(|e|e.to_string())?;
 let wav=scratch.path().join("source.wav");
 let name=fx.path.file_stem().unwrap_or_default().to_string_lossy().chars().take(52).collect::<String>();
 let mut key=std::collections::hash_map::DefaultHasher::new();
 fx.path.hash(&mut key);
 studio::print_wav(fx,start,end,&wav)?;
 {
  let mut file=std::fs::File::open(&wav).map_err(|e|e.to_string())?;
  let mut buf=[0u8;32768];
  loop{
   let n=file.read(&mut buf).map_err(|e|e.to_string())?;
   if n==0{break}
   key.write(&buf[..n]);
  }
 }
 let dir=root.join(format!("wav-{:016x}",key.finish()));
 std::fs::create_dir_all(&dir).map_err(|e|e.to_string())?;
 let p=dir.join(format!("{name}.wav"));
 if !p.is_file(){
  std::fs::rename(&wav,&p).or_else(|e|if p.is_file(){Ok(())}else{Err(e)}).map_err(|e|e.to_string())?;
 }
 let a=Audio(unsafe{okw_read(wide(&p).as_ptr())});
 if a.0==0{return Err("解码失败，请框选更短的片段".into())}
 Ok(Done::Loaded(a,j,p,id))
}
fn generate(job:Snapshot,preview:bool,volume:f32,ticket:u64,solo:i32,cached:Option<Preview>,send_to_reaper:bool)->Result<Done,String>{
 if !preview{
 let dir=base()?.join(format!("Pass-{}-{}",chrono::Local::now().format("%Y%m%d-%H%M%S"),&uuid::Uuid::new_v4().to_string()[..6]));
 std::fs::create_dir_all(dir.parent().unwrap()).map_err(|e|e.to_string())?;
 std::fs::create_dir(&dir).map_err(|e|e.to_string())?;
 let n=job.render(&dir);if n<1{return Err("写入分轨失败，请检查磁盘空间".into())}
 return Ok(Done::Printed(dir,n,send_to_reaper))
 }
 let (tmp,contact)=if let Some(pair)=cached {pair} else {
  let tmp=Arc::new(tempfile::tempdir().map_err(|e|e.to_string())?);
  let contact=unsafe{okw_contact(job.0)};
  if job.render(tmp.path())!=1{return Err("试听生成失败".into())}
  (tmp,contact)
 };
 let p=tmp.path().join(match solo{1=>"01_SoloWhoosh.wav",2=>"01_SoloImpact.wav",_=>"01_Mix.wav"});
 monitor_file(&p,tmp,contact,volume,ticket,None)
}
fn monitor_file(p:&Path,tmp:Arc<tempfile::TempDir>,contact:f32,volume:f32,ticket:u64,seek:Option<i32>)->Result<Done,String>{
 let data=if seek.is_some(){bank::audio(p)?}else{std::fs::read(p).map_err(|e|e.to_string())?};
 // Seek only in the temporary monitor stream. A drag always uses the complete original WAV.
 let first=bank::seek_frame(data.len().saturating_sub(44)/8,seek.unwrap_or(0));
 let report=studio::scan(p,first as f64/48000.,first as f64/48000.+5.)?;
 let rms=report.who_lufs.map(|x|x+20.*volume.max(0.000001).log10());
 if data.len()<=44{return Err("没有试听数据".into())}
 let samples=&data[44+8*first..];
 let size=(samples.len()/2)as u32;
 let mut pcm=Vec::with_capacity(size as usize+44);
 pcm.extend_from_slice(b"RIFF");pcm.extend((36+size).to_le_bytes());pcm.extend_from_slice(b"WAVEfmt ");
 for z in [16u32,131073,48000,192000,1048580,0x61746164,size]{pcm.extend(z.to_le_bytes());}
 let mut pk=0.0f32;
 let mut bins=[0f32;140];
 for (i,part) in samples.chunks_exact(4).enumerate(){let raw=f32::from_le_bytes(part.try_into().unwrap());
 let k=i*140/(samples.len()/4);bins[k]=bins[k].max(raw.abs());let x=raw*volume;
 pk=pk.max(x.abs());pcm.extend(((x.clamp(-1.,1.)*32767.).round()as i16).to_le_bytes());}
 std::fs::write(tmp.path().join("monitor.wav"),pcm).map_err(|e|e.to_string())?;
 Ok(Done::Heard(tmp,pk,rms,size as f32/192000.,ticket,volume,bins,if seek.is_some(){Vec::new()}else{scope::stereo(samples)},contact))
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
fn quick_parts(body:&Audio,origin:&Path,mut pool:Vec<PathBuf>,folder:Option<&Path>,random:usize,previous_hit:Option<&Path>,skip_hits:bool)->Result<QuickParts,String>{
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
  if skip_hits&&j>=4{continue}
  let mut best=None;let mut score=-1e9;
  for (index,(external,path,audio,tone)) in candidates.iter().enumerate(){
   if *external!=(folder.is_some()&&j>=4){continue}
   let quality=unsafe{okw_contact_score(audio.0,j)};
   if !quality.is_finite()||quality<0.05{continue}
   let label=path.file_stem().unwrap_or_default().to_string_lossy().to_lowercase();
   let words=match j{0=>"air wind whoosh 风",2=>"noise cloth scrape 摩擦",3=>"tail reverb rumble 尾",4=>"snap crack click 碎",5=>"sub boom low 重",6=>"punch slam hit impact 撞击",_=>"ring resonance tail 余震"};
   let bonus=if words.split_whitespace().any(|w|material_tag(&label,w)){0.22}else{0.};
   let distance=if j>=4{contact_distance(&sig,tone,j)}else{material_distance(&sig,tone)};
   // Prefer a fresh Punch on reroll, but allow a one-file bank.
   let repeat=if j==6&&previous_hit==Some(path.as_path()){10.}else{0.};
   let merit=quality+bonus-0.28*distance-repeat;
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
 if let Some(rx)=&self.pending{
 let done=match rx.try_recv(){Ok(res)=>res,Err(mpsc::TryRecvError::Empty)=>return,Err(_)=>Err("任务已停止".into())};
 self.pending=None;
 let was_matching=self.matching.take().is_some();
 let automatic=std::mem::take(&mut self.following);
 if std::mem::take(&mut self.discard){
  ui.set_who_running(self.refresh.is_some());
  if let Ok(Done::Printed(dir,n,_))=done{info(ui,format!("上次导出 {n} 组 · {}",dir.display()));}else{info(ui,"就绪，请重新生成");}
  return
 }
 match done{
 Ok(Done::Quick(audio,path,id,generation,parts))=>{
  if !ui.get_who_visible()||!ui.get_who_simple()||generation!=c.search_generation.load(Ordering::Acquire){
   info(ui,"筛选条件已改变，请重新生成");return
  }
  let keep_wind=ui.get_pass_lock_wind();
  let keep_hit=ui.get_pass_lock_hit();
  if !keep_wind{
   self.quick_mask&=0xf0;
   unsafe{okw_put(self.s,audio.0,1,wide(&path).as_ptr())}
   self.ids[1]=id;self.origins[0]=Some(path.clone());
   ui.set_pass_source(path.file_name().unwrap_or_default().to_string_lossy().to_string().into());
  }
  if !keep_hit{
   self.quick_mask&=0x0f;
   self.hit_id=id;self.origins[1]=Some(path.clone());
   unsafe{okw_strike_source(self.s,1,audio.0)}
  }
  for (j,a,p) in parts{
   // Derived strikes need their own source references even with no external library.
   if j<4&&!keep_hit{unsafe{okw_strike_source(self.s,j,a.0)}}
   if (j<4&&keep_wind)||(j>=4&&keep_hit){continue}
   unsafe{okw_put(self.s,a.0,j,wide(&p).as_ptr())}
   self.quick_mask|=1u32<<j;
  }
  let hits=(self.quick_mask&0xf0).count_ones();
  ui.set_pass_layers(format!("运动 {} · 撞击 {}",1+(self.quick_mask&0x0d).count_ones(),if hits==0{"合成".to_string()}else{hits.to_string()}).into());
  self.active=0;ui.set_pass_take(0);
  self.takes=settings(ui).variants();self.previews=Default::default();
  self.started=true;self.stems=None;self.export=None;self.refresh=None;
  ui.set_pass_ms(0);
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
 Ok(Done::Printed(dir,n,open))=>{
  if !self.stale_export&&self.refresh.is_none(){
   if open{open_project(ui,&dir)}else{info(ui,format!("已导出 {n} 组 WAV 分轨和 REAPER 工程"));}
   self.export=Some(dir);
  }else{info(ui,"已保留上一版导出，当前参数已变更");}
 }
 Ok(Done::Heard(tmp,pk,lufs,secs,job,volume,bins,rgb,contact))=>{
 if ui.get_who_simple() && self.refresh.is_none() && MIX_JOB.load(Ordering::SeqCst)==job{
  self.stems=Some((tmp.clone(),contact));
 }
 if self.refresh.is_some(){info(ui,"参数已更新，正在准备新的试听…");}
 else if MIX_JOB.load(Ordering::SeqCst)!=job||(ui.get_volume()-volume).abs()>0.001{info(ui,"素材或音量已改变，请重新试听");}
 else if lufs.is_some_and(|l|l> -9.)&&!self.approved{
 self.approved=true;info(ui,format!("预计 {:.1} LUFS-I，超过 −9。请调低试听推子，或再次点击「试听」 确认。",lufs.unwrap()));}
 else if play_mix(Some(&tmp.path().join("monitor.wav"))){
 if ui.get_who_simple(){
  let pixels=slint::SharedPixelBuffer::<slint::Rgb8Pixel>::clone_from_slice(&rgb,scope::WIDTH as u32,scope::HEIGHT as u32);
  ui.set_pass_wave(slint::Image::from_rgb8(pixels));
  ui.set_pass_contact(contact);
  ui.set_pass_ms((secs*1000.).round() as i32);
 }
 unsafe{okw_wave(self.s,bins.as_ptr(),secs)}
 self.monitor=volume;self.approved=false;self.cache=Some(tmp);self.playing=Some((Instant::now(),secs,pk,job));
 let bus=if ui.get_who_simple(){match ui.get_pass_solo(){1=>"Solo Whoosh · 导出仍为完整混音",2=>"Solo Impact · 导出仍为完整混音",_=>"Mix"}}else{"当前合成"};
 info(ui,format!("{bus} · {:.1} dB 监听 · {}",ui.get_volume_db(),lufs.map_or("短音".to_string(),|l|format!("{l:.1} LUFS-I"))));}
 else{info(ui,"播放失败，请检查 Windows 默认设备");}}
 Err(msg) if was_matching && self.wait.is_none() && ui.get_who_visible()=>{
  self.run(c,ui,7,0,0);info(ui,format!("配层未完成，保留当前声音 · {msg}"));return
 }
 Err(msg)=>info(ui,msg)}
 self.draw(ui,0,0,0);
 }
 if let Some((start,dur,pk,job))=self.playing{
 let t=start.elapsed().as_secs_f32()/dur;
 if ui.get_who_simple(){ui.set_pass_cursor(if t<1. && MIX_JOB.load(Ordering::SeqCst)==job {t}else{-1.});}
 if t>=1. && MIX_JOB.load(Ordering::SeqCst)==job && unsafe{okw_repeat(self.s)} &&
 self.wait.is_none() && self.pending.is_none() && ui.get_who_visible() && (ui.get_volume()-self.monitor).abs()<0.001 &&
 self.cache.as_ref().is_some_and(|tmp|play_mix(Some(&tmp.path().join("monitor.wav")))){
 self.playing=Some((Instant::now(),dur,pk,job));unsafe{okw_peak(self.s,pk,0.)}
 }else if t>=1. || MIX_JOB.load(Ordering::SeqCst)!=job{self.playing=None;unsafe{okw_reset(self.s)}}else{unsafe{okw_peak(self.s,pk,t)}}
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
 // Workers own their audio/snapshot. Dropping the receiver prevents an old
 // preview or an already-running export from becoming the new selection.
 fn clear_quick(&mut self,ui:&AppWindow,library:bool){
  if self.s!=0{self.stop();}
  self.pending=None;self.discard=false;self.refresh=None;
  // A pending write still owns its audio, but must never lock a replacement source.
  for flag in &self.saving { flag.store(false, Ordering::Release); }
  self.started=false;self.approved=false;self.stale_export=true;self.export=None;
  self.previews=Default::default();self.stems=None;self.active=0;
  if library{
   ui.set_pass_lock_wind(false);ui.set_pass_lock_hit(false);
   self.impact_dir=None;ui.set_impact_folder("".into());
   self.ids=[0;8];self.hit_id=0;self.quick_mask=0;
   unsafe{okw_free(self.s)};self.s=0;
  }
  if !ui.get_pass_lock_wind(){ui.set_pass_source("".into());self.origins[0]=None;}
  if !ui.get_pass_lock_hit(){self.origins[1]=None;}
  ui.set_pass_layers("".into());ui.set_pass_ms(0);ui.set_pass_cursor(-1.);
  ui.set_pass_wave(slint::Image::default());ui.set_pass_take(-1);
  ui.set_who_running(false);
 }
 fn quick_job(&self,ui:&AppWindow,preview:bool)->Snapshot{
  let t=settings(ui);
  Snapshot(unsafe{okw_quick(self.s,preview as i32,t.pitch,t.pan,t.speed,t.impact,t.size,t.offset,
   self.quick_mask,t.motion,ui.get_pass_duck(),t.direction,t.distance,t.doppler,t.curve,t.duration,t.fps)})
 }
 fn run(&mut self,c:&Arc<Controller>,ui:&AppWindow,op:i32,x:i32,y:i32){
 if ui.get_who_simple(){
  if op==38 || op==10 && self.bank.open {
   self.bank.clear(ui);
   if op==38{self.run(c,ui,32,0,0);return}
  }
  if op==33 && !self.bank.open {
   if self.pending.is_some(){
    ui.set_pass_bank(false);info(ui,"请等本次生成结束后再打开生成库");return
   }
   if self.s!=0{self.stop();}
   self.refresh=None;ui.set_pass_cursor(-1.);
  }
  if matches!(op,33..=37|39|40) || self.bank.open && op==11 {
   self.bank.handle(c,ui,op,x,y);return
  }
  if self.bank.open && op==32{self.bank.handle(c,ui,op,x,y);return}
 }
 // Recheck on every operation (including completion and reopen), even when
 // Slint has not delivered the deferred selection-changed signal yet.
 let mut picked_view=None;
 if ui.get_who_simple()&&op!=10{
  let Some(view)=current_view(c,ui)else{
   if !matches!(op,11|32){info(ui,"素材切换中，请稍候");}
   return
  };
  if let Some(old)=&self.quick_view{
   let change=old.change(&view,self.from_pool,ui.get_pass_lock_wind()&&ui.get_pass_lock_hit());
   if change!=Change::None{
    let library=change==Change::Library;
    self.clear_quick(ui,library);
    self.quick_view=Some(view.clone());
    self.from_pool=false;
    ui.set_pass_solo(0);
    info(ui,if library{"资源库已更新，请重新生成"}else if ui.get_pass_lock_wind(){
     "Whoosh 已锁定，生成时只换撞击素材"
    }else if ui.get_pass_lock_hit(){"Impact 已锁定，生成时只换掠过素材"}else{"选中素材已变更，点试听或选中生成"});
   }
  }
  if op==32{return}
  picked_view=Some(view);
 }
 if self.s==0{self.s=unsafe{okw_new()};if self.s==0{info(ui,"初始化失败");return}}
 if matches!(op,0|7|8|10|14|16|17){self.refresh=None;}
 if matches!(op,0|10|14)||matches!(op,16|17)&&ui.get_who_follow(){self.cancel_layers();}
 if op==10&&ui.get_who_simple(){self.discard=self.pending.is_some();}
 if op==10{self.wait=None;self.stop();ui.set_who_running(self.pending.is_some());ui.set_who_items(Default::default());return}
 if op==11{self.poll(c,ui);return}
 if let Some(view)=picked_view{
  let op=if !self.started && self.pending.is_none() && matches!(op,7|22) && self.quick_view.is_some(){20}else{op};
  if op==0{ui.set_who_running(self.pending.is_some());info(ui,"选中或筛选素材生成 · A/B/C/D 同源对比 · 发送当前版本到 REAPER");return}
  if op==29{
   self.stale_export=true;
   self.export=None;
   info(ui,"避让只写入 REAPER 音量包络，试听与 WAV 不受影响");return
  }
  if op==30{
   if !self.started{info(ui,"请先从选中片段或搜索结果生成");return}
   if self.pending.is_some(){info(ui,"请等待当前任务完成");return}
   let next=x.clamp(0,3) as usize;
   self.stop();self.refresh=None;self.approved=false;
   self.takes[self.active]=settings(ui);
   self.previews[self.active]=self.stems.take();
   self.active=next;ui.set_pass_take(next as i32);
   apply_take(ui,self.takes[next]);self.stems=self.previews[next].take();
   self.export=None;ui.set_pass_ms(0);
   self.run(c,ui,7,0,0);return
  }
  if matches!(op,20|21|22|27|28|31) && self.saving.iter().enumerate().any(|(i,flag)|
      (!matches!(op,27|28) || i==(op-27) as usize) && flag.load(Ordering::Acquire)){
   info(ui,"正在保存声部，请稍候");return
  }
  if matches!(op,26|27|28){
   if self.pending.is_some(){info(ui,"请等待当前任务完成");return}
   let unlock=op==27&&ui.get_pass_lock_wind()||op==28&&ui.get_pass_lock_hit();
   if !self.started&&!unlock{info(ui,"请先生成一组声音");return}
   if op==27||op==28{
    if !unlock{
     let kind=if op==27{bank::Kind::Whoosh}else{bank::Kind::Impact};
     let Some(bus)=kind.bus(ui.get_pass_motion(),ui.get_pass_impact())else{
      info(ui,format!("{} 当前静音，请先启用该声部再锁定",kind.label()));return
     };
     let Some(origin)=self.origins[(op-27) as usize].clone()else{
      info(ui,"原声已改变，请重新生成后再锁定");return
     };
     // Freeze the actual active take, independent of future parameter, source or tab changes.
     let preview=self.stems.as_ref().map(|(dir,_)|dir.clone());
     // Keep the same take available if a temporary preview was lost.
     let job=self.quick_job(ui,true);
     let saving=Arc::new(AtomicBool::new(true));
     self.saving[(op-27) as usize]=saving.clone();
     browser::save(ui,c.provider().database_path().to_owned(),kind,origin,bus,preview,job,saving);
     info(ui,format!("正在保存 {} 到生成库…",kind.label()));
     return
    }else{
     info(ui,"已解除该声部锁定，生成库中的文件会保留");
    }
    if op==27{ui.set_pass_lock_wind(false)}else{ui.set_pass_lock_hit(false)}
    self.run(c,ui,32,0,0);
    return
   }
   if x!=0&&(ui.get_pass_motion()==0||ui.get_pass_impact()==0){info(ui,"请在 Hybrid 下独听分层");return}
   ui.set_pass_solo(x.clamp(0,2));ui.set_pass_ms(0);
   self.stop();self.approved=false;
   self.run(c,ui,7,0,0);return
  }
  if op==23{
   self.stale_export=true;
   self.stems=None;
   if ui.get_pass_motion()==0||ui.get_pass_impact()==0{ui.set_pass_solo(0);}
   ui.set_pass_offset(ui.get_pass_offset().clamp(ui.get_pass_min_offset(),ui.get_pass_max_offset()));
   ui.set_pass_ms(0);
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
   if !ui.get_pass_lock_hit(){self.clear_quick(ui,false);self.quick_view=Some(view);}
   info(ui,if ui.get_pass_lock_hit(){"Impact 已锁定，解锁后再生成可换库"}else{"取材范围已更新，请重新生成"});return
  }
  if matches!(op,20|21|22|31){
   let keep_wind=ui.get_pass_lock_wind();
   let keep_hit=ui.get_pass_lock_hit();
   if keep_wind&&keep_hit{info(ui,"两组素材都已锁定，请先解锁一组");return}
   if op==31&&keep_wind{info(ui,"请先解锁 Whoosh，才能用选中片段替换主体");return}
   if keep_wind&&ui.get_pass_impact()==0||keep_hit&&ui.get_pass_motion()==0{
    info(ui,"当前发声的素材已锁定，请先解锁或切换 Hybrid");return
   }
   let folder=if !keep_hit && ui.get_pass_motion()>0 && ui.get_pass_impact()>0{self.impact_dir.clone()}else{None};
   let previous_hit=if op==22&&!keep_hit&&self.quick_mask&64!=0{
    let mut buf=[0u16;1024];
    unsafe{okw_lane_path(self.s,6,buf.as_mut_ptr())}
    Some(PathBuf::from(String::from_utf16_lossy(&buf[..buf.iter().position(|&c|c==0).unwrap_or(buf.len())])))
   }else{None};
   let op=if op==22{21}else{op};
   if c.remote_read_only(){info(ui,"请先切换到本地音效库");return}
   if self.pending.is_some(){info(ui,"正在生成，请稍候");return}
   if op!=20 && ui.get_ai_batch_searching(){info(ui,"请等筛选完成后再生成");return}
   let generation=c.search_generation.load(Ordering::Acquire);
   let picked=if op==20||op==31{
    let Some(selected)=view.selected()else{info(ui,"请选中本地音效并等待对应波形载入");return};
    Some(selected)
   }else{None};
   let mut req=c.request.lock().unwrap().clone();
   if op!=20&&!c.result_pages.lock().unwrap().matches_current_request(&req){info(ui,"正在更新筛选结果，请稍候");return}
   let provider=c.provider();
   let previous=if keep_wind{self.hit_id}else{self.ids[1]};
   let checked=c.multi_selection.lock().unwrap().clone();
   let use_checked=checked.len()>1;
   let visible_only=use_checked||ui.get_timbre_visible()||ui.get_ai_batch_searching()||c.window_coverage.lock().unwrap().is_none();
   let visible=if op!=20{
    c.records.lock().unwrap().iter().filter(|f|!use_checked||checked.contains(&f.id)).cloned().collect::<Vec<_>>()
   }else{Vec::new()};
   if op!=20&&visible.is_empty(){info(ui,"当前筛选结果为空");return}
   self.clear_quick(ui,false);
   self.quick_view=Some(view);self.from_pool=op==21;
   let(tx,rx)=mpsc::channel();self.pending=Some(rx);ui.set_who_running(true);
   info(ui,if op==20{"正在生成选中片段…"}else if op==31{"正在为选中片段匹配筛选素材…"}else if use_checked{"正在从多选素材中生成…"}else{"正在从筛选结果中生成…"});
   std::thread::spawn(move||{
    let result=(||->Result<Done,String>{
     let mut pool=Vec::new();
     let random=uuid::Uuid::new_v4().as_u128();
     let mut rows=visible;
     if op!=20{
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
     }
     let (path,id,a,b)=if let Some(p)=picked{p}else{
      if rows.len()>1{rows.retain(|f|f.id!=previous);}
      if rows.is_empty(){return Err("抽取范围内没有可用 WAV，请筛选 WAV 或使用选中生成".into())}
      let f=&rows[(random>>64) as usize%rows.len()];
      (PathBuf::from(&f.file_path),f.id,0.,f.duration.min(30.))
     };
     if b<=a{return Err("片段为空".into())}
     let fx=Fx{path:path.clone(),track:2,..Default::default()};
     let audio=quick_audio(fx,a,b)?;
     let parts=quick_parts(&audio,&path,pool,folder.as_deref(),random as usize,previous_hit.as_deref(),keep_hit)?;
     if op==31&&parts.is_empty(){return Err("筛选范围内没有合适的配层 WAV，请扩大范围或改用选中生成".into())}
     Ok(Done::Quick(audio,path,id,generation,parts))
    })();
    let _=tx.send(result);
   });
   return
  }
  if matches!(op,7|8|9)&&!self.started{info(ui,"请先用选中音效或筛选结果生成");return}
 }
 if matches!(op,0|16|17) && ui.get_who_follow(){
 self.stop();self.approved=false;self.wait=Some(Instant::now());ui.set_who_running(true);
 if op==0{self.draw(ui,0,0,0);}
 info(ui,"正在读取选中的 WAV 或波形选区…");return
 }
 if self.wait.is_some() && matches!(op,7|8|9|12|13|15){info(ui,"正在切换素材，请稍候");return}
 let send_to_reaper=op==9&&ui.get_who_simple()&&self.export.is_none();
 let mut cmd=if send_to_reaper{8}else{op};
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
 if cmd==14||cmd==7&&self.playing.is_some(){self.stop();ui.set_pass_cursor(-1.);self.draw(ui,0,0,0);info(ui,"已停止试听");return}
 if self.pending.is_some(){info(ui,"正在处理，请稍候");return}
 if matches!(cmd,9|12|13|15){
 let Some(dir)=&self.export else{info(ui,"请先导出分轨");return};
 if cmd==15{let _=std::process::Command::new("explorer.exe").arg(dir).spawn();return}
 if cmd==9{open_project(ui,dir);return}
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
 let Some(View{row:Some((id,path)),clip:Some((_,a,b)),..})=current_view(c,ui)else{
  info(ui,"请选择本地素材并等待对应波形就绪");return
 };
 (path,id,a,b)};
 let b=if cmd==18{b.min(a+30.)}else{b};if b-a>30.||b<=a{info(ui,"请框选 30 秒以内的非空片段");return}
 let mut fx=FX.lock().unwrap().clone().filter(|v|cmd!=5&&v.path==path).unwrap_or(Fx{path,..Default::default()});
 if cmd!=5{fx.cuts=studio::cuts();}
 fx.pro.chain=None;fx.track=2;
 self.following=cmd==18;self.approved=false;info(ui,"正在准备所选片段…");
 std::thread::spawn(move||{let _=tx.send(source(fx,a,b,j,id));});
 }else if cmd==7||cmd==8{
 let preview=cmd==7;
 // A direct send can become an export while the previous slider change
 // is still waiting for its preview. This snapshot already includes it.
 if !preview{self.refresh=None;self.stale_export=false;}
 let job=if ui.get_who_simple(){self.quick_job(ui,preview)}else{Snapshot(unsafe{okw_snapshot(self.s,preview as i32)})};
 if job.0==0{info(ui,"请启用至少一层，并检查 WAV / Grain 层是否已加载");return}
 if preview{self.stop();ui.set_pass_cursor(-1.);c.command(AudioCommand::Pause);}
 let solo=if preview&&ui.get_who_simple(){ui.get_pass_solo()}else{0};
 let cached=if preview&&ui.get_who_simple(){self.stems.clone()}else{None};
 let ticket=MIX_JOB.load(Ordering::SeqCst);let gain=ui.get_volume().clamp(0.,1.);
 info(ui,if preview{"正在生成试听…"}else{"后台导出 WAV、分轨和 REAPER 工程…"});
 std::thread::spawn(move||{let _=tx.send(generate(job,preview,gain,ticket,solo,cached,send_to_reaper));});
 }else{return}
 self.pending=Some(rx);ui.set_who_running(true);
 }
}
pub(super) fn bind(c:Arc<Controller>,ui:&AppWindow){
 let make_session=||std::cell::RefCell::new(Session{saving:Default::default(),bank:Default::default(),origins:Default::default(),takes:Default::default(),previews:Default::default(),active:0,stems:None,hit_id:0,quick_view:None,from_pool:false,quick_mask:0,impact_dir:None,matching:None,s:0,discard:false,pending:None,cache:None,playing:None,export:None,stale_export:false,ids:[0;8],monitor:0.,approved:false,wait:None,following:false,started:false,refresh:None});
 let session=make_session();let simple=make_session();
 ui.on_who_action(move|op,x,y|{if let Some(ui)=c.ui.upgrade(){let current=if ui.get_who_simple(){&simple}else{&session};if let Ok(mut s)=current.try_borrow_mut(){s.run(&c,&ui,op,x,y)}}});
}

