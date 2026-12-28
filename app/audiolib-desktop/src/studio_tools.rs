#[path="oklayer.rs"] mod oklayer;
#[cfg(windows)] #[path="whoosh.rs"] mod whoosh;
use super::*;
use audiolib_audio::studio::{self,Fx,FX};
use std::sync::atomic::AtomicU64;
static STOP_VARIANTS:std::sync::atomic::AtomicBool=std::sync::atomic::AtomicBool::new(false);

#[path="variant_dsp.rs"] mod variant_dsp;

fn render_variants(
    inputs:Vec<(Fx,f64,f64)>,count:usize,mode:i32,strength:f32,folder:&std::path::Path,
    cancel:&std::sync::atomic::AtomicBool,mut notify:impl FnMut(usize),
)->Result<String,String>{
    if inputs.is_empty(){return Err("没有可用的本地音效".into());}
    if mode==2 && inputs.len()<2{return Err("混合模式请多选至少两条素材".into());}
    let cache=tempfile::tempdir_in(folder).map_err(|e|e.to_string())?;
    let render=|idx:usize|->Result<std::path::PathBuf,String>{
        let path=cache.path().join(format!("source{idx}.wav"));
        if !path.exists(){
            let (fx,a,b)=inputs[idx].clone();
            studio::print_cancellable(fx,a,b,&path,cancel)?;
        }
        Ok(path)
    };
    let dir=folder;
    let offset=uuid::Uuid::new_v4().as_u128() as usize % 4;
    let mut done=0;
    let mut failure=String::new();
    for i in 0..count{
        if cancel.load(Ordering::Acquire){break;}
        let (mut fx,a,b)=inputs[i%inputs.len()].clone();
        let style=(offset+i%inputs.len()+i/inputs.len())%4;
        let shape=variant_dsp::shape(style,uuid::Uuid::new_v4().as_u128());
        let pitch=shape.pitch;let speed=shape.speed;
        fx.pro.pitch=pitch;fx.pro.speed=speed;
        let stem=fx.path.file_stem().unwrap_or_default().to_string_lossy().chars().take(56).collect::<String>();
        let dest=if mode<3{
            let label=["Natural","Granular","Hybrid"][mode as usize];
            dir.join(format!("{stem}_V{:03}_{label}.wav",i+1))
        }else{dir.join(format!("{stem}_V{:03}_{}_{pitch:+.2}st_{speed:.3}x.wav",i+1,shape.name))};
        let result=(||->Result<(),String>{
            let scratch=tempfile::tempdir_in(cache.path()).map_err(|e|e.to_string())?;
            let rendered=if mode==3{
                let path=scratch.path().join("color.wav");
                studio::print_cancellable(fx,a,b,&path,cancel)?;
                path
            }else{render(i%inputs.len())?};
            let donor=if mode==2{
                let j=(i+1+(i/inputs.len()+offset)%(inputs.len()-1))%inputs.len();
                Some(std::fs::File::open(render(j)?).map_err(|e|e.to_string())?)
            }else{None};
            if cancel.load(Ordering::Acquire){return Err("已停止".into());}
            if std::fs::metadata(&rendered).map_err(|e|e.to_string())?.len()<=44{return Err("空音频".into());}
            let mut path=dest.clone();
            let mut source=std::fs::File::open(rendered).map_err(|e|e.to_string())?;
            loop {
                match std::fs::File::create_new(&path) {
                    Ok(mut out)=>{
                        let result=if mode==3{
                            variant_dsp::copy_wav(&mut source,&mut out,&shape,cancel)
                        }else{
                            variant_dsp::vary(&mut source,&mut out,donor,mode,strength,style,uuid::Uuid::new_v4().as_u128() as u64,cancel)
                        }.and_then(|_|out.sync_all());
                        drop(out);
                        if result.is_err(){let _=std::fs::remove_file(&path);}
                        break result.map_err(|e|e.to_string())
                    }
                    Err(e) if e.kind()==std::io::ErrorKind::AlreadyExists=>{
                        path=dir.join(format!("{}_{}.wav",dest.file_stem().unwrap().to_string_lossy(),uuid::Uuid::new_v4()));
                    }
                    Err(e)=>break Err(e.to_string())
                }
            }
        })();
        if let Err(e)=result{failure=e;break;}
        done+=1;
        notify(done);
    }
    let state=if done==count{"生成完成"}else if cancel.load(Ordering::Acquire){"已停止"}else{"生成中断"};
    Ok(format!("{state} {done}/{count}  {failure}  ·  {}",dir.display()))
}
static JOB:AtomicU64=AtomicU64::new(0);
use audiolib_audio::layers::Layer;
static MIX_JOB:AtomicU64=AtomicU64::new(0);
fn read_bands(ui:&AppWindow)->[f32;9]{[ui.get_freq1(),ui.get_gain1(),ui.get_qual1(),ui.get_freq2(),ui.get_gain2(),ui.get_qual2(),ui.get_freq3(),ui.get_gain3(),ui.get_qual3()]}
fn write_bands(ui:&AppWindow,v:[f32;9]){ui.set_freq1(v[0]);
ui.set_gain1(v[1]);
ui.set_qual1(v[2]);
ui.set_freq2(v[3]);
ui.set_gain2(v[4]);
ui.set_qual2(v[5]);
ui.set_freq3(v[6]);
ui.set_gain3(v[7]);
ui.set_qual3(v[8]);}
fn redraw(ui:&AppWindow){
 let key=studio::cuts();
 let line=(0..160).map(|i|studio::curve(key,20.*1000f64.powf(i as f64/159.))).collect::<Vec<f32>>();
 ui.set_response(slint::ModelRc::new(slint::VecModel::from(line)));
}
pub(in crate::controller) fn reset_for_source(ui:&AppWindow){
 studio::reset_eq();
 ui.set_hp_on(false);ui.set_lp_on(false);ui.set_hp_value(0.30103);ui.set_lp_value(0.861535);
 write_bands(ui,[0.23,0.5,0.4,0.57,0.5,0.4,0.8,0.5,0.4]);
 redraw(ui);
}
fn refresh_eq(ui:&AppWindow,done:bool){
 studio::set_bells(read_bands(ui));
 let hp=if ui.get_hp_on(){(20.*100f32.powf(ui.get_hp_value())).round() as i32}else{0};
 let lp=if ui.get_lp_on(){(500.*40f32.powf(ui.get_lp_value())).round() as i32}else{0};
 ui.invoke_cut_change(hp,lp,done);
}
#[cfg(windows)]
fn play_mix(path:Option<&std::path::Path>)->bool{
 use std::os::windows::ffi::OsStrExt;
 #[link(name="winmm")]
 unsafe extern "system"{fn PlaySoundW(name:*const u16,module:usize,flags:u32)->i32;}
 let file=path.map(|p|p.as_os_str().encode_wide().chain(Some(0)).collect::<Vec<_>>());
 // SND_FILENAME | SND_ASYNC | SND_NODEFAULT. Null stops this process's preview.
 unsafe{PlaySoundW(file.as_ref().map_or(std::ptr::null(),|v|v.as_ptr()),0,if file.is_some(){0x20003}else{0})!=0}
}
#[cfg(not(windows))]
fn play_mix(_:Option<&std::path::Path>)->bool{false}
fn duplicates(files:Vec<std::path::PathBuf>,base:&std::path::Path)->Result<String,String>{
 use std::io::Read;
 let mut sizes=std::collections::BTreeMap::<u64,Vec<_>>::new();
 for p in files {if let Ok(m)=p.metadata(){if m.is_file(){sizes.entry(m.len()).or_default().push(p)}}}
 let mut report=String::new();let mut count=0;
 for group in sizes.values().filter(|v|v.len()>1){
    let mut reps:Vec<&std::path::PathBuf>=vec![];
    'next:for path in group{
      for prev in &reps {
        if path==*prev{continue 'next}
        let same=(||->std::io::Result<bool>{
           let mut a=std::io::BufReader::new(std::fs::File::open(path)?);
           let mut b=std::io::BufReader::new(std::fs::File::open(prev)?);
           let mut x=vec![0;65536];let mut y=vec![0;65536];
           loop{let n=a.read(&mut x)?;if n==0{return Ok(b.read(&mut y)?==0)}
             b.read_exact(&mut y[..n])?;if x[..n]!=y[..n]{return Ok(false)}}
        })().map_err(|e|e.to_string())?;
        if same{report.push_str(&format!("{}\r\n{}\r\n\r\n",prev.display(),path.display()));count+=1;continue 'next}
      }
      reps.push(path);
    }
 }
 if count>0{
    let out=base.join(format!("Duplicates-{}.txt",std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).unwrap_or_default().as_nanos()));
    std::fs::write(&out,report).map_err(|e|e.to_string())?;
    let _=std::process::Command::new("notepad.exe").arg(out).spawn();
 }
 Ok(format!("本页查重完成 · {count} 条完全相同，原文件未改动"))
}
type Hits=Arc<Mutex<(Vec<(String,f32)>,usize)>>;
fn listen(c:&Arc<Controller>,ui:&AppWindow,hits:&Hits,op:i32){
    if ui.get_listen_busy(){return}
    if op!=40{
        let mut result=hits.lock().unwrap();
        let n=result.0.len();
        if n==0{ui.set_listen_result("请先运行听感检索".into());return}
        result.1=(result.1+if op==41{n-1}else{1})%n;
        let (path,score)=&result.0[result.1];
        let idx=c.records.lock().unwrap().iter().position(|x|x.file_path==*path);
        if let Some(i)=idx {
            ui.set_listen_result(format!("听感排序 {}/{}    余弦 {:.3}    {}",result.1+1,n,score,path).into());
            drop(result);c.select(i as i32,true);
        }else{ui.set_listen_result("搜索结果已变化，请重新分析".into())}
        return
    }
    let query=ui.get_listen_query().trim().to_string();
    if query.is_empty(){ui.set_listen_result("请输入一段听感描述".into());return}
    let Some(root)=std::env::var_os("LOCALAPPDATA")else{return};
    let root=std::path::PathBuf::from(root).join("OKSoundVault");
    let py=root.join("clap-env/Scripts/python.exe");
    if !py.is_file() || !root.join("clap-model/config.json").is_file(){
        ui.set_listen_result("缺少本地 CLAP 模型或 Python 环境，详见 README。普通检索可照常使用。".into());return
    }
    let paths=c.records.lock().unwrap().iter().take(100).filter(|f|!f.missing && std::path::Path::new(&f.file_path).is_absolute()).map(|f|f.file_path.clone()).collect::<Vec<_>>();
    if paths.is_empty(){ui.set_listen_result("当前页没有本地素材".into());return}
    ui.set_listen_busy(true);ui.set_listen_result("离线分析本页素材的前 10 秒，首次生成本地索引…".into());
    let hits=hits.clone();let weak=ui.as_weak();
    std::thread::spawn(move||{
        use std::io::Write;
        let run=||->Result<Vec<(String,f32)>,String>{
            let mut cmd=std::process::Command::new(py);
            #[cfg(windows)] {use std::os::windows::process::CommandExt;cmd.creation_flags(0x08000000);}
            let mut child=cmd.args(["-I","-c",include_str!("listen.py")]).stdin(std::process::Stdio::piped())
                .stdout(std::process::Stdio::piped()).stderr(std::process::Stdio::null()).spawn().map_err(|e|e.to_string())?;
            let bytes=serde_json::to_vec(&serde_json::json!({"paths":paths,"text":audiolib_db::describe::english_prompt(&query)})).unwrap();
            if child.stdin.take().unwrap().write_all(&bytes).is_err(){let _=child.kill();let _=child.wait();return Err("听感检索进程未就绪".into())}
            let out=child.wait_with_output().map_err(|e|e.to_string())?;
            let ids=serde_json::from_slice::<Vec<(usize,f32)>>(&out.stdout).map_err(|_|"无法加载本地 CLAP，请检查模型、依赖与音频格式".to_owned())?;
            Ok(ids.into_iter().filter_map(|(i,s)|paths.get(i).map(|p|(p.clone(),s))).collect())
        };
        let ranked=run();
        post(weak,move|ui|{
            ui.set_listen_busy(false);
            *hits.lock().unwrap()=(vec![],0);
            match ranked{
                Ok(v) if !v.is_empty()=>{let n=v.len();*hits.lock().unwrap()=(v,n-1);ui.invoke_rack(42);}
                Ok(_)=>ui.set_listen_result("未读到可分析的音频".into()),
                Err(msg)=>ui.set_listen_result(msg.into())
            }
        });
    });
}
struct PreviewFile(std::path::PathBuf);
impl Drop for PreviewFile{
 fn drop(&mut self){let _=std::fs::remove_file(&self.0);if let Some(parent)=self.0.parent(){let _=std::fs::remove_dir(parent);}}
}
fn reset_env(ui:&AppWindow){ui.set_pfin(0.);ui.set_pfout(0.);}
fn reset_pro(ui:&AppWindow){
 reset_env(ui);ui.set_ppitch(0.5);ui.set_prate(0.5);ui.set_pmode(0);ui.set_plink(false);ui.set_pbypass(false);ui.set_pchain("".into());
 ui.invoke_transform_requested("0".into(),"1".into(),false,ui.get_audition_repeat());
}
fn bind_rack(c:Arc<Controller>,ui:&AppWindow){
 let hits:Hits=Default::default();
 let active:Arc<Mutex<Option<PreviewFile>>>=Default::default();
 let weak=ui.as_weak();
 ui.set_compact_studio(cfg!(windows));
 #[cfg(windows)]
 {
    use audiolib_audio::loudness_guard;
    loudness_guard::enable();
    let weak=ui.as_weak();
    ui.on_check_loudness(move || {
        if let Some(ui)=weak.upgrade() {
            let (id,message)=loudness_guard::prompt();
            if ui.get_loud_ticket()!=id { ui.set_loud_ticket(id); }
            if ui.get_loud_message().as_str()!=message.as_str() { ui.set_loud_message(message.into()); }
        }
    });
    ui.on_loud_decision(loudness_guard::answer);
 }
 #[cfg(windows)]
 {
    let weak=ui.as_weak();
    let original=std::cell::Cell::new(None::<(u32,u32)>);
    ui.on_extend_studio(move |open,logical| {
        let Some(ui)=weak.upgrade() else {return 0.0};
        let w=ui.window();
        if w.is_maximized() || w.is_fullscreen() {original.set(None);return 0.0}
        let size=w.size();
        if open {
            let requested=(logical*w.scale_factor()).round() as u32;
            let extra=requested.min(room_below(crate::dialogs::owner_handle(w)) as u32);
            if extra>0 {
                w.set_size(slint::PhysicalSize::new(size.width,size.height+extra));
                original.set(Some((size.height,size.height+extra)));
                return extra as f32 / w.scale_factor()
            }
        } else if let Some((height,expanded))=original.take() {
            if size.height==expanded { w.set_size(slint::PhysicalSize::new(size.width,height)); }
        }
        0.0
    });
 }
 ui.on_eq_adjust(move|done|if let Some(ui)=weak.upgrade(){refresh_eq(&ui,done)});
 let bank=std::cell::RefCell::new([None::<Layer>,None,None,None]);
 ui.on_rack(move|op|{
    let Some(ui)=c.ui.upgrade() else{return};
    let note=|s:&str|ui.set_fx_note(s.into());
    if (40..=42).contains(&op){listen(&c,&ui,&hits,op);return}
    if op==23{MIX_JOB.fetch_add(1,Ordering::SeqCst);play_mix(None);active.lock().unwrap().take();note("已停止分层试听");return}
    let Some(root)=std::env::var_os("LOCALAPPDATA") else{return};
    let base=std::path::PathBuf::from(root).join("AudioLibEdits");
    if let Err(err)=std::fs::create_dir_all(&base){note(&err.to_string());return}
    if op==32||op==33{
        let target=if op==32{base}else{std::path::PathBuf::from("https://github.com/annwangahg-hub/OKSoundVault-Private/releases")};
        if let Err(e)=std::process::Command::new("explorer.exe").arg(target).spawn(){note(&e.to_string())}return
    }
    if op==30{
        let files=c.records.lock().unwrap().iter().filter(|f|!f.missing).map(|f|std::path::PathBuf::from(&f.file_path)).collect();
        note("逐字节比较本页同尺寸文件…");
        let weak=ui.as_weak();std::thread::spawn(move||{
            let msg=duplicates(files,&base).unwrap_or_else(|e|e);
            post(weak,move|ui|ui.set_fx_note(msg.into()));
        });return
    }
    if op==31{
        if ui.get_remote_writes_blocked()||ui.get_metadata_writes_blocked()||ui.get_background_blocked(){note("当前素材不可编辑");return}
        let Some(file)=c.selected.lock().unwrap().clone() else{note("先选中素材");return};
        let tags=audiolib_db::describe::tags(&format!("{} {}",file.filename,file.bext_description));
        let mut draft=ui.get_edit_tags().to_string();
        for t in tags{if !draft.split([',','，',';']).any(|v|v.trim()==t){if !draft.is_empty(){draft.push_str(", ")}draft.push_str(&t)}}
        if draft==ui.get_edit_tags().as_str(){note("未识别到新标签");return}
        ui.set_edit_tags(draft.into());ui.set_metadata_dirty(true);ui.invoke_metadata_edited();note("已补充到当前素材标签栏，请检查标签");return
    }
    if (10..=12).contains(&op){
        let path=base.join(format!("VaultEQ-{}.json",ui.get_slot()+1));
        if op==10{
            let mut data=read_bands(&ui).to_vec();
            data.extend([ui.get_hp_value(),ui.get_lp_value(),ui.get_hp_on() as u8 as f32,ui.get_lp_on() as u8 as f32]);
            match std::fs::write(path,serde_json::to_vec(&data).unwrap()){Ok(_)=>note("已保存当前 EQ 预设"),Err(e)=>note(&e.to_string())}return
        }
        if op==11{
            let Some(v)=std::fs::read(path).ok().and_then(|b|serde_json::from_slice::<[f32;13]>(&b).ok()).filter(|v|v.iter().all(|x|(0.0..=1.0).contains(x))) else{note("此预设为空或无效");return};
            write_bands(&ui,v[..9].try_into().unwrap());ui.set_hp_value(v[9]);ui.set_lp_value(v[10]);ui.set_hp_on(v[11]>0.5);ui.set_lp_on(v[12]>0.5);note("已加载 EQ")
        }else{reset_for_source(&ui);note("EQ 已复位")}
        refresh_eq(&ui,true);return
    }
    let mut bank=bank.borrow_mut();
    if (1..=8).contains(&op){
        let i=((op-1)%4) as usize;
        let mut name=String::new();
        if op<=4{
            let state=c.slice.lock().unwrap();
            let Some(s)=state.source.as_ref().filter(|s|!s.remote&&ui.get_waveform_ready()) else{note("请先选择本地素材");return};
            let (start,end)=state.selection.as_ref().map(|s|(s.range.start_seconds(),s.range.end_seconds())).unwrap_or((0.,s.file.duration));
            let path=std::path::PathBuf::from(&s.file.file_path);
            let mut fx=FX.lock().unwrap().clone().filter(|v|v.path==path).unwrap_or(Fx{path,..Default::default()});fx.cuts=studio::cuts();
            bank[i]=Some(Layer{fx,start,end,gain:0.,pitch:0.});name=s.file.filename.clone();
        }else{bank[i]=None}
        match i{
        0=>{ui.set_name1(name.into());ui.set_vol1(0.75);ui.set_pitch1(0.5);ui.set_mute1(false);ui.set_solo1(false);}
        1=>{ui.set_name2(name.into());ui.set_vol2(0.75);ui.set_pitch2(0.5);ui.set_mute2(false);ui.set_solo2(false);}
        2=>{ui.set_name3(name.into());ui.set_vol3(0.75);ui.set_pitch3(0.5);ui.set_mute3(false);ui.set_solo3(false);}
        3=>{ui.set_name4(name.into());ui.set_vol4(0.75);ui.set_pitch4(0.5);ui.set_mute4(false);ui.set_solo4(false);}
        _=>{}
        }
        note("A 组为 1/2 层，B 组为 3/4 层。重新试听以应用调整。");return
    }
    let settings=[(ui.get_vol1(),ui.get_pitch1(),ui.get_solo1(),ui.get_mute1()),(ui.get_vol2(),ui.get_pitch2(),ui.get_solo2(),ui.get_mute2()),(ui.get_vol3(),ui.get_pitch3(),ui.get_solo3(),ui.get_mute3()),(ui.get_vol4(),ui.get_pitch4(),ui.get_solo4(),ui.get_mute4())];
    let included=|i:usize|match op{20=>i<2,21=>i>=2,_=>true};
    let solo=(0..4).any(|i|included(i)&&bank[i].is_some()&&settings[i].2);
    let mut list=Vec::new();
    for (i,item) in bank.iter().enumerate(){let (gain,pitch,s,m)=settings[i];
        if !included(i)||m||solo&&!s{continue}
        if let Some(mut layer)=item.clone(){layer.gain=(gain*48.-36.).round();layer.pitch=(pitch*24.-12.).round();list.push(layer);}
    }
    if list.is_empty(){note("当前组没有启用的素材");return}
    let preview=op!=24;
    let job=MIX_JOB.fetch_add(1,Ordering::SeqCst)+1;
    play_mix(None);if preview{c.command(AudioCommand::Pause);}
    let stamp=std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).unwrap_or_default().as_nanos();
    let dir=if preview{std::env::temp_dir()}else{base}.join(format!("VaultMix-{stamp}"));
    let active=active.clone();active.lock().unwrap().take();
    let volume=ui.get_volume().clamp(0.,1.);
    let weak=ui.as_weak();note("正在渲染分层音频…");
    std::thread::spawn(move||{
        let result=audiolib_audio::layers::render(list,&dir,preview.then_some(volume));
        let temp=if preview{result.as_ref().ok().cloned().map(PreviewFile)}else{None};
        post(weak,move|ui|{
            if preview && MIX_JOB.load(Ordering::SeqCst)!=job{return}
            let msg=match result{
                Err(e)=>e,
                Ok(p) if preview=>if play_mix(Some(&p)){*active.lock().unwrap()=temp;"分层试听 · Windows 默认输出 · 修改后请重新试听".into()}else{"系统播放失败".into()},
                Ok(_)=>{let _=std::process::Command::new("explorer.exe").arg(&dir).spawn();format!("已导出混音、分轨与 REAPER 工程到 {}",dir.display())}
            };ui.set_fx_note(msg.into());
        });
    });
 });
}

fn send(fx:Fx,a:f64,b:f64,reaper:bool)->Result<String,String>{
 let base=std::path::PathBuf::from(std::env::var_os("LOCALAPPDATA").ok_or("LOCALAPPDATA unavailable")?).join("AudioLibEdits");
 std::fs::create_dir_all(&base).map_err(|e|e.to_string())?;
 let stamp=std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).unwrap_or_default().as_millis();
 let out=base.join(format!("ALE-{stamp}.wav"));
 let live=||base.join("online").metadata().and_then(|m|m.modified()).ok().and_then(|t|t.elapsed().ok()).is_some_and(|d|d.as_secs()<4);
 if reaper&&!live(){return Err("请在 REAPER 运行 OKSoundVault-Replace.lua 并选中一个音频 Item".into())}
 studio::print_wav(fx,a,b,&out)?;
 if reaper {
 if !live(){return Err("REAPER 连接已断开，已保留 WAV".into())}
 let tmp=base.join(format!("{stamp}.tmp"));
 std::fs::write(&tmp,format!("{stamp}")).map_err(|e|e.to_string())?;
 std::fs::hard_link(&tmp,base.join("request")).map_err(|e|e.to_string())?;
 let _=std::fs::remove_file(tmp);
 for _ in 0..50 {std::thread::sleep(std::time::Duration::from_millis(100));let ack=base.join(format!("{stamp}.ack"));if let Ok(msg)=std::fs::read_to_string(&ack){if !msg.is_empty(){let _=std::fs::remove_file(ack);return Ok(msg)}}}
 let _=std::fs::remove_file(base.join("request"));return Err("REAPER 未确认，请检查工程".into())
 }
 Ok(format!("已保存  {}",out.display()))
}
#[cfg(windows)]
fn room_below(hwnd: usize) -> i32 {
    #[repr(C)]
    #[derive(Default)]
    struct Rect { left:i32, top:i32, right:i32, bottom:i32 }
    #[repr(C)]
    #[derive(Default)]
    struct Info { size:u32, monitor:Rect, work:Rect, flags:u32 }
    #[link(name="user32")]
    unsafe extern "system" {
        fn GetWindowRect(hwnd:usize, rect:*mut Rect)->i32;
        fn MonitorFromWindow(hwnd:usize, flags:u32)->usize;
        fn GetMonitorInfoW(monitor:usize, info:*mut Info)->i32;
    }
    if hwnd==0 {return 0}
    let mut rect=Rect::default();
    let mut info=Info { size:std::mem::size_of::<Info>() as u32, ..Default::default() };
    // SAFETY: synchronous UI-thread queries with live HWND and initialized Win32 buffers.
    unsafe {
        let monitor=MonitorFromWindow(hwnd,2);
        if monitor==0 || GetWindowRect(hwnd,&mut rect)==0 || GetMonitorInfoW(monitor,&mut info)==0 { return 0 }
    }
    (info.work.bottom-rect.bottom).max(0)
}

impl Controller{
 pub(in crate::controller) fn bind_studio(self:&Arc<Self>,ui:&AppWindow){
 let c=self.clone();
 bind_rack(self.clone(),ui); oklayer::bind(self.clone(),ui); #[cfg(windows)] whoosh::bind(self.clone(),ui);
 let route=self.clone();
 ui.on_track_change(move|mono,pair|{
    let Some(ui)=route.ui.upgrade()else{return};
    let Some(file)=route.selected.lock().unwrap().clone()else{return};
    if file.missing||route.remote_read_only(){return}
    JOB.fetch_add(1,Ordering::Relaxed);
    MIX_JOB.fetch_add(1,Ordering::SeqCst);play_mix(None);
    let path=std::path::PathBuf::from(&file.file_path);
    let mut fx=FX.lock().unwrap().clone().filter(|v|v.path==path).unwrap_or(Fx{path,..Default::default()});
    let target=if mono{1}else if pair{2}else{0};
    fx.track=if target==file.channels{0}else{target};
    fx.pair=route.audio.status().active_source_pair.unwrap_or(0) as usize;
    fx.cuts=studio::cuts();
    *FX.lock().unwrap()=Some(fx.clone());
    route.schedule_waveform(&file,false);
    ui.set_fx_note(format!("当前素材 · {} ch · 原文件保留",if fx.track==0{file.channels}else{fx.track}).into());
    let mut state=route.slice.lock().unwrap();
    let Some(mut sel)=state.selection.clone()else{return};
    if sel.source.file.id!=file.id||state.publishing{return}
    sel.render_cancel.store(true,Ordering::Release);
    sel.render_cancel=Arc::new(AtomicBool::new(false));
    sel.processing=fx;
    state.revision+=1;sel.revision=state.revision;
    state.ready=None;state.published=None;state.drag_requested=false;state.selection=Some(sel.clone());
    drop(state);show_export_feedback(&ui,ExportFeedback::Preparing);
    route.prepare_wave_slice(sel);
 });
 let eq=self.clone();
 ui.on_cut_change(move|hp,lp,commit|{
    studio::set_cuts(hp.max(0) as u32,lp.max(0) as u32);
    if let Some(ui)=eq.ui.upgrade(){redraw(&ui)}
    if !commit{return}
    let mut state=eq.slice.lock().unwrap();
    let Some(mut sel)=state.selection.clone() else{return};
    if sel.source.remote || state.publishing || sel.processing.cuts==studio::cuts(){return}
    sel.render_cancel.store(true,Ordering::Release);
    sel.render_cancel=Arc::new(AtomicBool::new(false));
    sel.processing.cuts=studio::cuts();
    state.revision+=1;
    sel.revision=state.revision;
    state.drag_requested=false;
    state.ready=None;
    state.published=None;
    state.selection=Some(sel.clone());
    drop(state);
    if let Some(ui)=eq.ui.upgrade(){show_export_feedback(&ui,ExportFeedback::Preparing);}
    eq.prepare_wave_slice(sel);
 });
 let live=std::cell::RefCell::new(studio::LiveMeter::new(48000));
 let wet:Arc<Mutex<Option<PreviewFile>>>=Default::default();
 ui.on_studio_tool(move |op|{
 let Some(ui)=c.ui.upgrade() else{return};
 if op==81 && ui.get_variant_busy(){
    STOP_VARIANTS.store(true,Ordering::Release);
    ui.set_fx_note("正在停止，保留已生成的文件…".into());return
 }
 if op==98{MIX_JOB.fetch_add(1,Ordering::SeqCst);play_mix(None);studio::ACTIVE.store(false,Ordering::Relaxed);return}
 let state=c.slice.lock().unwrap();
 let src=state.source.clone();
 let selection=state.selection.as_ref().map(|s|s.range);
 drop(state);
 if op==99{
 studio::ACTIVE.store(true,Ordering::Relaxed);
 let status=c.audio.status();
 if status.state==PlaybackState::Playing{ui.set_live_meter(live.borrow_mut().read(status.device_sample_rate).into());}
 let levels=if status.state==PlaybackState::Playing{studio::spectrum(status.device_sample_rate)}else{vec![0.;60]};
 ui.set_fx_bands(slint::ModelRc::new(slint::VecModel::from(levels)));
 }
 let id=src.as_ref().map_or(-1,|s|s.file.id);
 if op==97{
 ui.set_audition_mono(false);ui.set_audition_stereo_pair(false);
 ui.set_need_match(ui.get_auto_lufs());ui.set_live_meter("".into());
 *live.borrow_mut()=studio::LiveMeter::new(c.audio.status().device_sample_rate);
 MIX_JOB.fetch_add(1,Ordering::SeqCst);play_mix(None);
 if FX.lock().unwrap().as_ref().is_some_and(|f|f.pro!=studio::Pro::default()){reset_pro(&ui);}
 JOB.fetch_add(1,Ordering::Relaxed);
 *FX.lock().unwrap()=None;
 ui.set_fx_meter("原始信号   /   点击分析查看响度与峰值".into());
 ui.set_fx_note("选择片段或处理整条本地素材".into());
 ui.set_fx_rev(false);ui.set_fx_fade(false);ui.set_fx_match(false);
 }
 if op==99||op==97{return}
 let job=JOB.fetch_add(1,Ordering::Relaxed)+1;
 if op==1{
 let rows=c.records.lock().unwrap();let list=rows.iter().enumerate().filter(|(_,x)|!x.missing&&x.id!=id).map(|(i,_)|i).collect::<Vec<_>>();drop(rows);
 if list.is_empty(){ui.set_fx_note("本页没有其他可播放素材".into());return}
 let seed=std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).unwrap_or_default().subsec_nanos() as usize;
 c.select(list[seed%list.len()] as i32,true);return
 }
 let Some(s)=src.filter(|s|!s.remote&&ui.get_waveform_ready())else{ui.set_fx_note("请先加载本地音频波形".into());return};
 let path=std::path::PathBuf::from(&s.file.file_path);
 let mut fx=FX.lock().unwrap().clone().filter(|v|v.path==path).unwrap_or(Fx{path,..Default::default()});
 let (a,b)=selection.map(|r|(r.start_seconds(),r.end_seconds())).unwrap_or((0.,s.file.duration));
 let duration=s.file.duration;
 let matched=ui.get_fx_match();
 fx.cuts=studio::cuts();
 #[cfg(windows)]
 if op==81 {
    if ui.get_wav_exporting() || c.remote_read_only(){return}
    let selected=c.multi_selection.lock().unwrap().clone();
    let inputs=if selected.len()>1 {
        let records=c.records.lock().unwrap();
        let v=records.iter().filter(|f|selected.contains(&f.id)&&!f.missing)
            .map(|f|(Fx{path:std::path::PathBuf::from(&f.file_path),..Default::default()},0.,f.duration)).collect::<Vec<_>>();
        if v.len()!=selected.len(){ui.set_fx_note("选中素材缺失或不在当前页，请重新选择".into());return}
        v
    } else {
        if ui.get_selected_row()<0 || c.records.lock().unwrap().get(ui.get_selected_row() as usize).map(|f|f.id)!=Some(s.file.id){
            ui.set_fx_note("请先选中素材并等待波形加载".into());return
        }
        vec![(fx.effective(),a,b)]
    };
    let mode=ui.get_variant_mode().clamp(0,3);
    let strength=ui.get_variant_strength().clamp(0,100) as f32/100.;
    if mode==2 && inputs.len()<2{ui.set_fx_note("混合模式请多选至少两条素材".into());return}
    let count=ui.get_random_count().clamp(1,100) as usize;
    let owner=crate::dialogs::owner_handle(ui.window());
    let weak=c.ui.clone();
    let guard=c.begin_native_dialog();
    STOP_VARIANTS.store(false,Ordering::Release);
    ui.set_wav_exporting(true);ui.set_variant_busy(true);
    ui.set_fx_note("选择变体 WAV 的输出文件夹".into());
    std::thread::spawn(move||{
        #[cfg(windows)]
        let choice=crate::dialogs::variant_folder(owner);
        #[cfg(not(windows))]
        let choice=crate::dialogs::choose_folder(true,owner);
        drop(guard);
        let result=match choice{
            Ok(Some(dir))=>render_variants(inputs,count,mode,strength,&dir,&STOP_VARIANTS,|n|{
                post(weak.clone(),move|ui|ui.set_fx_note(format!("正在生成变体 WAV  {n}/{count}").into()));
            }),
            Ok(None)=>Ok("已取消生成".into()),
            Err(e)=>Err(e),
        };
        post(weak,move|ui|{
            ui.set_wav_exporting(false);ui.set_variant_busy(false);
            let msg=result.unwrap_or_else(|e|format!("无法生成变体 · {e}"));
            ui.set_status(msg.clone().into());ui.set_fx_note(msg.into());
        });
    });return
 }
 #[cfg(windows)]
 if op==8 {
    if ui.get_wav_exporting(){return}
    let owner=crate::dialogs::owner_handle(ui.window());
    let guard=c.begin_native_dialog();
    let weak=c.ui.clone();
    let stem=fx.path.file_stem().unwrap_or_default().to_string_lossy();
    let name=format!("{}_FX_{}.wav",stem.chars().take(120).collect::<String>(),chrono::Local::now().format("%H%M%S"));
    ui.set_wav_exporting(true);
    ui.set_fx_note("请选择 WAV 保存位置".into());
    std::thread::spawn(move || {
        let choice=crate::dialogs::save_wave(owner,&name);
        drop(guard);
        let result=(|| -> Result<String,String> {
            let Some(mut out)=choice? else {return Ok("已取消导出".into())};
            if out.extension().is_none(){out.set_extension("wav");}
            if !out.extension().is_some_and(|e|e.eq_ignore_ascii_case("wav")){
                return Err("扩展名应为 .wav".into())
            }
            if out==fx.path || out.exists() && std::fs::canonicalize(&out).ok()==std::fs::canonicalize(&fx.path).ok(){
                return Err("请另存为新文件，避免覆盖原素材".into())
            }
            let dir=out.parent().ok_or("保存目录无效")?;
            let temp=tempfile::tempdir_in(dir).map_err(|e|e.to_string())?;
            let rendered=temp.path().join("render.wav");
            studio::print_wav(fx,a,b,&rendered)?;
            if std::fs::metadata(&rendered).map_err(|e|e.to_string())?.len()<=44 {
                return Err("没有生成有效音频".into())
            }
            std::fs::rename(&rendered,&out).map_err(|e|e.to_string())?;
            Ok(format!("已导出 WAV · {}",out.display()))
        })();
        post(weak,move|ui|{
            ui.set_wav_exporting(false);
            ui.set_fx_note(result.unwrap_or_else(|e|format!("导出失败 · {e}")).into());
        });
    });
    return
 }
 if op==53{
 let owner=crate::dialogs::owner_handle(ui.window());
 let guard=c.begin_native_dialog();let weak=c.ui.clone();
 std::thread::spawn(move||{
 let result=crate::dialogs::choose(false,crate::dialogs::FileKind::Chain,true,owner);drop(guard);
 post(weak,move|ui|match result{Ok(Some(p))=>{ui.set_pchain(p.to_string_lossy().to_string().into());ui.invoke_studio_tool(51);},Err(e)=>ui.set_fx_note(e.into()),_=>{}});
 });return
 }
 if op==54{
 let Some(ready)=c.slice.lock().unwrap().ready.clone() else{ui.set_fx_note("请先框选片段，等待渲染完成".into());return};
 let job=MIX_JOB.fetch_add(1,Ordering::SeqCst)+1;
 play_mix(None);c.command(AudioCommand::Pause);
 let vol=ui.get_volume().clamp(0.,1.);let keep=wet.clone();let weak=c.ui.clone();
 std::thread::spawn(move||{
 let dir=std::env::temp_dir().join(format!("VaultWet-{}",std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).unwrap_or_default().as_nanos()));
 let item=Layer{fx:Fx{path:ready.path.clone(),..Default::default()},start:0.,end:1e7,gain:0.,pitch:0.};
 let res=audiolib_audio::layers::render(vec![item],&dir,Some(vol)).map(PreviewFile);
 drop(ready);
 post(weak,move|ui|{
 if MIX_JOB.load(Ordering::SeqCst)!=job{return}
 match res{Ok(tmp)=>{if play_mix(Some(&tmp.0)){*keep.lock().unwrap()=Some(tmp);ui.set_fx_note("正在试听选区渲染 · 系统默认输出".into());}else{ui.set_fx_note("播放渲染失败".into())}},Err(e)=>ui.set_fx_note(e.into())}
 });
 });return
 }
 if op==51||op==52{
 if op==52{reset_env(&ui)}
 let speed=4f32.powf(2.*ui.get_prate()-1.);
 let pitch=if ui.get_plink(){12.*speed.log2()}else{ui.get_ppitch()*48.-24.};
 if ui.get_plink(){ui.set_ppitch((pitch+24.)/48.)}
 let chain=ui.get_pchain();
 fx.pro=studio::Pro{speed,pitch,attack:0.,decay:0.,sustain:1.,release:0.,fade_in:1000.*ui.get_pfin(),fade_out:1000.*ui.get_pfout(),mode:ui.get_pmode(),bypass:ui.get_pbypass(),chain:(!chain.is_empty()).then(||std::path::PathBuf::from(chain.as_str()))};
 let apply=fx.clone().effective();
 MIX_JOB.fetch_add(1,Ordering::SeqCst);play_mix(None);
 *FX.lock().unwrap()=Some(fx);
 ui.invoke_transform_requested(apply.pro.pitch.to_string().into(),apply.pro.speed.to_string().into(),ui.get_audition_mono(),ui.get_audition_repeat());
 ui.set_fx_note(if ui.get_pbypass(){"旁通 · 原始素材"}else if !chain.is_empty(){"插件链仅用于渲染、导出和拖出 · 准备完成后点听渲染"}else{"已应用 · 拖出波形选区可保留处理"}.into());
 c.commit_wave_selection(a,b);return
 }
 if op==2{
    fx.reverse=!fx.reverse;
    ui.set_fx_rev(fx.reverse);
    *FX.lock().unwrap()=Some(fx);
    c.commit_wave_selection(a,b);
    return
 }
 if op==5{fx.fade=!fx.fade}
 if op==10{ui.set_auto_lufs(false);reset_pro(&ui);reset_for_source(&ui);fx=Fx{path:fx.path,track:fx.track,pair:fx.pair,..Default::default()};ui.invoke_transform_requested("0".into(),"1".into(),fx.track==1,ui.get_audition_repeat());}
 if op==7&&matched{fx.db=0.;}
 let analyze=matches!(op,3|4|6)||(op==7&&!matched);
 ui.set_fx_note(if analyze{"正在分析原始信号…"}else{"正在处理…"}.into());
 let ctrl=c.clone();
 std::thread::spawn(move ||{
 let mut range=(a,b);let mut meter=None;
 let result=(||->Result<String,String>{
 if op==8||op==9{return send(fx.clone(),a,b,op==9)}
 if analyze{
 let report=if op==4{studio::scan(&fx.path,0.,duration)}else{studio::scan(&fx.path,a,b)}?;
 meter=Some(report.text);
 if op==3{range=(report.first,report.last)}
 if op==4{
 let hits=report.hits;if hits.is_empty(){return Err("未检测到明显瞬态".into())}
 let i=if selection.is_some(){hits.iter().position(|v|*v>a+0.001).unwrap_or(0)}else{0};
 range=(hits[i],hits.get(i+1).copied().unwrap_or(report.last).max(hits[i]+0.01).min(duration));
 }
 if op==7{fx.db=report.gain}
 if op==6{return Ok(format!("原始音频  {:.3} – {:.3} s    /    频谱为实时监听信号",a,b))}
 }
 Ok(format!("{:.3} – {:.3} s    /    增益 {:+.1} dB    /    导出 WAV 保留 FX",range.0,range.1,fx.db))
 })();
 post(ctrl.ui.clone(),move|ui|{
 if JOB.load(Ordering::Relaxed)!=job||ctrl.slice.lock().unwrap().source.as_ref().map(|s|s.file.id)!=Some(id){return}
 if let Some(m)=meter{ui.set_fx_meter(m.into())}
 match result{
 Err(e)=>ui.set_fx_note(e.into()),
 Ok(msg)=>{
 ui.set_fx_note(msg.into());
 if matches!(op,6|8|9){return}
 ui.set_fx_rev(fx.reverse);ui.set_fx_fade(fx.fade);ui.set_fx_match(if op==7{!matched}else{matched&&op!=10});
 *FX.lock().unwrap()=Some(fx);
 if op==7 && !ui.get_wave_selection_active(){return}
 ctrl.commit_wave_selection(range.0,range.1);
 }
 }
 });
 });
 });
 }
}
