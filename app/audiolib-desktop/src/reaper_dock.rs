use std::{fs,env,path::{Path,PathBuf},os::windows::ffi::OsStrExt,io::{self,Write}};
use slint::ComponentHandle;
const DLL:&[u8]=include_bytes!(concat!(env!("OUT_DIR"),"/reaper_oksoundvault64.dll"));
const FILE:&str="reaper_oksoundvault64.dll";
const MARK:&[u8]=b"OKSV-Dock-";
const VERSION:u32=200;
#[link(name="user32")]
unsafe extern "system" {fn MessageBoxW(h:usize,msg:*const u16,title:*const u16,flags:u32)->i32;}
fn msg(owner:usize,s:&str,flags:u32)->i32{
 let body:Vec<u16>=s.encode_utf16().chain([0]).collect();
 let title:Vec<u16>="OKSoundVault · REAPER Dock 0.2.0".encode_utf16().chain([0]).collect();
 unsafe{MessageBoxW(owner,body.as_ptr(),title.as_ptr(),flags)}
}
fn home()->Option<PathBuf>{Some(PathBuf::from(env::var_os("APPDATA")?).join("REAPER"))}
fn pref()->Option<PathBuf>{Some(PathBuf::from(env::var_os("LOCALAPPDATA")?).join("AudioLibEdits").join("REAPER-Dock.txt"))}
fn valid(dir:&Path)->bool{dir.is_absolute()&&dir.join("reaper.ini").is_file()}
fn detect()->Option<PathBuf>{
 let saved=pref().and_then(|p|fs::read_to_string(p).ok()).map(PathBuf::from);
 if let Some(p)=saved.filter(|d|valid(d)){return Some(p)}
 let mut list=vec![];
 for key in ["ProgramW6432","ProgramFiles"]{
 if let Some(base)=env::var_os(key){list.push(PathBuf::from(base).join("REAPER (x64)"))}}
 if let Ok(exe)=env::current_exe(){if let Some(parent)=exe.parent(){list.push(parent.to_owned())}}
 list.into_iter().find(|p|valid(p)&&p.join("reaper.exe").is_file()).or_else(||home().filter(|p|valid(p)))
}
fn version(b:&[u8])->Option<u32>{
 let off=b.windows(MARK.len()).position(|s|s==MARK)?+MARK.len();
 std::str::from_utf8(b.get(off..off+8)?).ok()?.parse().ok()
}
fn replace(p:&Path,bytes:&[u8])->io::Result<()>{
 let parent=p.parent().unwrap();
 fs::create_dir_all(parent)?;
 let mut tmp=tempfile::NamedTempFile::new_in(parent)?;
 tmp.write_all(bytes)?;tmp.as_file().sync_all()?;
 tmp.persist(p).map_err(|e|e.error)?;Ok(())
}
fn path_bytes(exe:&Path)->io::Result<Vec<u8>>{
 let bytes:Vec<u8>=exe.as_os_str().encode_wide().flat_map(u16::to_le_bytes).collect();
 if !exe.is_absolute()||exe.file_name().and_then(|v|v.to_str())!=Some("OKSoundVault.exe")||
 bytes.len()>=8192||bytes.get(2)!=Some(&b':')||!exe.is_file(){
 return Err(io::Error::other("请在本地磁盘完整解压并运行 OKSoundVault.exe"))}
 Ok(bytes)
}
fn read(p:&Path)->io::Result<Vec<u8>>{
 match fs::read(p){Err(e) if e.kind()==io::ErrorKind::NotFound=>Ok(vec![]),other=>other}
}
fn deploy(root:&Path,exe:&Path,manual:bool)->io::Result<bool>{
 if !valid(root){return Err(io::Error::other("未找到 reaper.ini，请选择 REAPER 资源目录"))}
 let dir=root.join("UserPlugins");let dst=dir.join(FILE);let link=dir.join("OKSoundVault.path");
 let path=path_bytes(exe)?;
 let old=read(&dst)?;let prev=read(&link)?;
 if !manual&&(old.is_empty()||prev!=path){return Ok(false)}
 if version(&old).is_some_and(|v|v>VERSION){
 return Err(io::Error::other("已安装更高版本的 Dock，保留现有插件"))}
 if old!=DLL{
 if !old.is_empty(){
 let legacy=old.len()==9216&&old.starts_with(b"MZ")&&old.windows(17).any(|s|s==b"OKSOUNDVAULT_DOCK");
 if version(&old).is_none()&&!(manual&&legacy){return Err(io::Error::other("同名文件无法识别，已保留原文件"))}
 if !manual&&version(&old)==Some(VERSION){return Ok(false)}
 replace(&dir.join("OKSoundVault.previous.bak"),&old)?;
 }
 replace(&dst,DLL)?;
 }
 if prev!=path{replace(&link,&path)?}
 Ok(old!=DLL||prev!=path)
}
fn install(owner:usize)->io::Result<()>{
 let exe=env::current_exe()?;
 let mut selected=None;
 if let Some(root)=detect(){
 let dir=root.join("UserPlugins");let existing=read(&dir.join(FILE))?;
 let state=if existing==DLL{"已安装 0.2.0"}else if existing.is_empty(){"未安装"}else{"检测到其他版本"};
 let host=if root.join("reaper.exe").is_file(){root.join("reaper.exe")}else{PathBuf::from(env::var_os("ProgramW6432").or_else(||env::var_os("ProgramFiles")).unwrap_or_default()).join("REAPER (x64)").join("reaper.exe")};
 let host=if host.is_file(){host.display().to_string()}else{"未定位到程序，可根据资源目录安装".to_owned()};
 match msg(owner,&format!("{state}\nREAPER  ·  {host}\n插件目录  ·  {}\n启动程序  ·  {}\n\n是：安装或更新，并在此客户端升级后同步 Dock。\n否：手动选择含 reaper.ini 的资源目录。\n取消：保持原样。\n\n更新已加载的插件前请先保存工程并退出 REAPER。",dir.display(),exe.display()),3|32){
 6=>selected=Some(root),7=>{},_=>return Ok(())}
 }
 let root=match selected{Some(p)=>p,None=>{
 msg(owner,"请选择包含 reaper.ini 的 REAPER 资源目录。可以从 REAPER 选项菜单打开该目录。",64);
 let Some(p)=crate::dialogs::choose_folder(true,owner).map_err(io::Error::other)? else{return Ok(())};
 if msg(owner,&format!("将 Dock 安装到 {} 并跟随当前客户端更新？",p.join("UserPlugins").display()),4|32)!=6{return Ok(())}p}};
 let changed=deploy(&root,&exe,true)?;
 if let Some(file)=pref(){replace(&file,root.to_string_lossy().as_bytes())?}
 let state=if changed{"安装完成，请重新启动 REAPER。"}else{"已是当前版本，启动路径已核对。"};
 msg(owner,&format!("{state}\n\n在 REAPER 按 ?，搜索 OKSoundVault 并运行 Toggle dock。可在动作列表绑定快捷键。\n首次运行会启动音效库并停靠，再次运行恢复独立窗口。\n\n移动客户端后，请从新位置再次执行安装。"),64);Ok(())
}
pub fn sync(){
 if let (Some(file),Ok(exe))=(pref(),env::current_exe()){
 if let Ok(root)=fs::read_to_string(file){
 if let Err(e)=deploy(Path::new(&root),&exe,false){
 tracing::warn!("REAPER Dock: {e}");
 msg(0,&format!("Dock 未更新，原插件保留。请退出 REAPER 后在帮助菜单重试。\n{e}"),48);
 }}}
}
pub fn bind(ui:&crate::AppWindow){
 let weak=ui.as_weak();
 ui.on_install_dock(move||{if let Some(ui)=weak.upgrade(){
 let owner=crate::dialogs::owner_handle(ui.window());
 if let Err(e)=install(owner){msg(owner,&format!("未完成安装，请退出 REAPER 后重试。\n{e}"),48);}
 }});
 sync();
}
