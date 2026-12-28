use super::*;
use std::{process::Command,sync::atomic::{AtomicBool,Ordering as Order}};
fn message(ui:&AppWindow,text:String){
 ui.set_foley_info(text.clone().into());
 let weak=ui.as_weak();
 slint::Timer::single_shot(std::time::Duration::from_secs(25),move||{
 if let Some(ui)=weak.upgrade(){if !ui.get_foley_busy() && ui.get_foley_info().as_str()==text {ui.set_foley_info("".into());}}
 });
}
impl Controller{
 pub(super) fn bind_foley(self:&Arc<Self>,ui:&AppWindow){
 ui.set_foley_enabled(true);
 let c=self.clone();
 let stop=Arc::new(AtomicBool::new(false));
 ui.on_foley(move|mode|{
 let Some(ui)=c.ui.upgrade() else{return};
 if mode==2{stop.store(true,Order::Release);return}
 let Some(base)=std::env::var_os("LOCALAPPDATA") else{return};
 let root=std::path::PathBuf::from(base).join("AudioLibEdits").join("AutoFoley");
 if mode==3{let _=std::fs::create_dir_all(&root);let _=Command::new("explorer.exe").arg(root).spawn();return}
 if ui.get_foley_busy(){return}
 let wav=c.selected.lock().unwrap().clone().filter(|f|mode==1&&f.file_path.to_lowercase().ends_with(".wav"));
 stop.store(false,Order::Release);
 let cancel=stop.clone();
 ui.set_foley_busy(true);
 let owner=crate::dialogs::owner_handle(ui.window());
 let guard=c.begin_native_dialog();
 let weak=c.ui.clone();
 std::thread::spawn(move||{
 let selection=crate::dialogs::choose(false,crate::dialogs::FileKind::Video,true,owner);
 drop(guard);
 let msg=match selection{
 Err(e)=>e,Ok(None)=>String::new(),Ok(Some(video))=>{
 let sample=wav.as_ref().map(|f|(std::path::Path::new(&f.file_path),f.duration));
 let mut last=-1;
 match audiolib_foley::create(&video,sample,&root,|pct|{
 let n=(pct*100.).min(100.) as i32;
 if n!=last{last=n;post(weak.clone(),move|ui|ui.set_foley_info(format!("Auto Foley · 正在识别 {n}% · 试听菜单可取消").into()));}
 !cancel.load(Order::Acquire)
 }){
 Err(e)=>format!("Auto Foley · {e}"),
 Ok((project,n))=>{
 let action=if n==0{"未检出可靠落脚点，请检查脚部是否清晰"}else if sample.is_some(){"已铺选中 WAV"}else{"仅打点"};
 let opened=Command::new(r"C:\Program Files\REAPER (x64)\reaper.exe").arg("-newinst").arg(&project).spawn().is_ok();
 if !opened{let _=Command::new("explorer.exe").arg(project.parent().unwrap()).spawn();}
 format!("Auto Foley · {n} 个脚步点 · {action} · 试听菜单可打开工程目录")
 }
 }
 }};
 post(weak,move|ui|{ui.set_foley_busy(false);message(&ui,msg);});
 });
 });
 }
}