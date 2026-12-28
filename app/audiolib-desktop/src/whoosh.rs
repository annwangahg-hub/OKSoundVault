use super::*;
use std::{path::{PathBuf,Path},os::windows::ffi::OsStrExt,sync::mpsc::{self,Receiver},time::Instant};
#[repr(C)]
struct Item {x:f32,y:f32,w:f32,h:f32,color:u32,style:i32,align:i32,text:[u16;160]}
unsafe extern "C"{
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
enum Done{
 Loaded(Audio,i32,PathBuf,i64),
 Printed(PathBuf,i32),
 Heard(tempfile::TempDir,f32,Option<f32>,f32,u64,f32,[f32;140]),
}
struct Session{
 s:usize,pending:Option<Receiver<Result<Done,String>>>,cache:Option<tempfile::TempDir>,playing:Option<(Instant,f32,f32,u64)>,
 export:Option<PathBuf>,ids:[i64;8],monitor:f32,approved:bool,wait:Option<Instant>,following:bool,started:bool,refresh:Option<Instant>,
}
impl Drop for Session{fn drop(&mut self){if self.s!=0{unsafe{okw_free(self.s)}}}}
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
 return Ok(Done::Printed(dir,n))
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
 Ok(Done::Heard(tmp,pk,rms,size as f32/192000.,ticket,volume,bins))
}
fn info(ui:&AppWindow,t:impl Into<slint::SharedString>){ui.set_who_status(t.into());}
impl Session{
 fn draw(&mut self,ui:&AppWindow,op:i32,x:i32,y:i32)->i32{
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
 let automatic=std::mem::take(&mut self.following);
 match done{
 Ok(Done::Loaded(a,j,path,id))=>{
 if automatic {
 if self.wait.is_none() && ui.get_who_follow() && ui.get_who_visible() && c.selected.lock().unwrap().as_ref().map(|r|r.id)==Some(id) && !unsafe{okw_locked(self.s,1)}{
 unsafe{okw_follow(self.s,a.0,wide(&path).as_ptr(),(!self.started) as i32)};
 self.started=true;self.export=None;self.ids[1]=id;for j in [0,2,3]{if unsafe{okw_linked(self.s,j)}{self.ids[j as usize]=id;}}self.draw(ui,0,0,0);self.run(c,ui,7,0,0);return
 }
 }else if unsafe{okw_locked(self.s,j)}{info(ui,"此层已锁定");}else{
 unsafe{okw_put(self.s,a.0,j,wide(&path).as_ptr())};self.ids[j as usize]=id;
 info(ui,format!("已加入 {} · 点「试听」 试听，Grain 可切换颗粒模式",path.file_name().unwrap().to_string_lossy()));}}
 Ok(Done::Printed(dir,n))=>{self.export=Some(dir);info(ui,format!("已导出 {n} 组 · 拖出第 1 组，或点击「开 RPP」查看全部。「打开目录」 打开目录。"));}
 Ok(Done::Heard(tmp,pk,lufs,secs,job,volume,bins))=>{
 if self.refresh.is_some(){info(ui,"参数已更新，正在准备新的试听…");}
 else if MIX_JOB.load(Ordering::SeqCst)!=job||(ui.get_volume()-volume).abs()>0.001{info(ui,"素材或音量已改变，请重新试听");}
 else if lufs.is_some_and(|l|l> -9.)&&!self.approved{
 self.approved=true;info(ui,format!("预计 {:.1} LUFS-I，超过 −9。请调低试听推子，或再次点击「试听」 确认。",lufs.unwrap()));}
 else if play_mix(Some(&tmp.path().join("monitor.wav"))){
 unsafe{okw_wave(self.s,bins.as_ptr(),secs)}
 self.monitor=volume;self.approved=false;self.cache=Some(tmp);self.playing=Some((Instant::now(),secs,pk,job));
 info(ui,format!("当前合成 · {:.1} dB 监听 · {} · 可在 Whoosh 预设页开启调参自动试听",ui.get_volume_db(),lufs.map_or("短音".to_string(),|l|format!("{l:.1} LUFS-I"))));}
 else{info(ui,"播放失败，请检查 Windows 默认设备");}}
 Err(msg)=>info(ui,msg)}
 self.draw(ui,0,0,0);
 }
 if let Some((start,dur,pk,job))=self.playing{
 let t=start.elapsed().as_secs_f32()/dur;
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
 fn run(&mut self,c:&Arc<Controller>,ui:&AppWindow,op:i32,x:i32,y:i32){
 if self.s==0{self.s=unsafe{okw_new()};if self.s==0{info(ui,"初始化失败");return}}
 if matches!(op,0|7|8|10|14|16|17){self.refresh=None;}
 if op==10{self.wait=None;self.stop();ui.set_who_running(self.pending.is_some());ui.set_who_items(Default::default());return}
 if op==11{self.poll(c,ui);return}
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
 if self.wait.is_none(){self.refresh=Some(Instant::now());ui.set_who_running(true);}
 return}
 if req!=0{self.refresh=None;}
 cmd=match req{1=>7,2=>8,3=>14,4=>15,5=>{self.stop();for j in [0,2,3]{if unsafe{okw_linked(self.s,j)}{self.ids[j as usize]=self.ids[1];}}self.approved=false;info(ui,"已为可用层分配 Body 素材 · 保留独立 WAV 与锁定层");7},
 7=>{self.stop();self.approved=false;7},8=>{info(ui,"请先解锁 Body 层");return},
 6=>{info(ui,"请先选中一条 WAV 加载到 Body 层");return},_=>{if op==1||op==2{self.approved=false;}return}};
 }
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
 let preview=cmd==7;let job=Snapshot(unsafe{okw_snapshot(self.s,preview as i32)});
 if job.0==0{info(ui,"请启用至少一层，并检查 WAV / Grain 层是否已加载");return}
 if preview{self.stop();c.command(AudioCommand::Pause);}
 let ticket=MIX_JOB.load(Ordering::SeqCst);let gain=ui.get_volume().clamp(0.,1.);
 info(ui,if preview{"正在生成试听…"}else{"后台导出 WAV、分轨和 REAPER 工程…"});
 std::thread::spawn(move||{let _=tx.send(generate(job,preview,gain,ticket));});
 }else{return}
 self.pending=Some(rx);ui.set_who_running(true);
 }
}
pub(super) fn bind(c:Arc<Controller>,ui:&AppWindow){
 let session=std::cell::RefCell::new(Session{s:0,pending:None,cache:None,playing:None,export:None,ids:[0;8],monitor:0.,approved:false,wait:None,following:false,started:false,refresh:None});
 ui.on_who_action(move|op,x,y|{if let Some(ui)=c.ui.upgrade(){if let Ok(mut s)=session.try_borrow_mut(){s.run(&c,&ui,op,x,y)}}});
}

