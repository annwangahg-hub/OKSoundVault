#![cfg(windows)]
use anyhow::{Result,ensure,Context};
use std::{ffi::c_void,io::Read,os::windows::process::CommandExt,path::{Path,PathBuf},process::{Command,Stdio},fs};
unsafe extern "C" {
 fn pose_open(model:*const u8,n:usize)->*mut c_void;
 fn pose_run(p:*mut c_void,rgb:*const u8,out:*mut f32)->i32;
 fn pose_close(p:*mut c_void);
}
struct Pose(*mut c_void);
impl Drop for Pose {fn drop(&mut self){unsafe{pose_close(self.0)}}}
type Frame=[[f32;3];17];
const MODEL:&[u8]=include_bytes!("../pose.onnx");
fn tool(name:&str)->Result<Command>{
 let path=[std::env::current_exe()?.with_file_name(name),Path::new(r"C:\Program Files\Shutter Encoder\Library").join(name),Path::new(r"C:\ffmpeg\bin").join(name)].into_iter().find(|p|p.is_file()).context("找不到 FFmpeg 和 FFprobe，请安装 Shutter Encoder 或放到程序目录")?;
 let mut c=Command::new(path);c.creation_flags(0x08000000);Ok(c)
}
fn detect(frames:&[Frame],fps:f64)->Vec<(f64,usize)>{
 let mut hits=Vec::new();
 let gap=|t:f64|((t*fps).round() as usize).max(1);
 let w=gap(0.13);
 for foot in 0..2{
 let ankle=15+foot;
 let sample=|f:&Frame|{
 let hip=f[11+foot];let a=f[ankle];
 if a[2]<0.27||hip[2]<0.22||a[0]-hip[0]<0.05{return None;}
 Some((a[0]-hip[0],hip[1],a[0]))
 };
 let mut last=None;
 for i in w+1..frames.len().saturating_sub(w+1){
 let mean=|j:usize|{
 let (x,_,_)=sample(&frames[j-1])?;
 let (y,_,_)=sample(&frames[j])?;
 let (z,_,_)=sample(&frames[j+1])?;
 Some((x+2.*y+z)*0.25)};
 let (Some(now),Some(before),Some(after),Some(prev),Some(next))=(mean(i),mean(i-w),mean(i+w),mean(i-1),mean(i+1)) else {continue};
 if now<prev||now<=next||now-before<(now*0.045).max(0.006)||after>now*1.035{continue}
 if frames[i-w..=i+w].windows(2).any(|p|match(sample(&p[0]),sample(&p[1])){
 (Some(a),Some(b))=>(a.1-b.1).abs()>now*0.45||(a.2-b.2).abs()>now*0.48,
 _=>true}){continue}
 let score=(now-before)/now;
 if let Some((j,s))=last{
 if i-j<gap(0.33){if score<=s{continue} hits.pop();}
 }
 hits.push((i,foot,score));last=Some((i,score));
 }}
 hits.sort_by_key(|h|h.0);
 let mut steps:Vec<(usize,usize,f32)>=Vec::new();
 for hit in hits{
 if let Some(prev)=steps.last_mut(){
 if hit.0-prev.0<gap(0.12){if hit.2>prev.2{*prev=hit}continue}
 }
 steps.push(hit);
 }
 steps.into_iter().map(|(i,f,_)|(i as f64/fps,f)).collect()
}
fn file(p:&Path)->Result<&str>{
 let name=p.to_str().context("路径编码不支持")?;
 ensure!(p.is_absolute()&&p.is_file()&&!name.contains(['\n','\r','"']),"无法引用文件 {name}");Ok(name)
}
pub fn create(video:&Path,wav:Option<(&Path,f64)>,root:&Path,mut progress:impl FnMut(f64)->bool)->Result<(PathBuf,usize)>{
 let v=file(video)?;
 let sound=if let Some((p,d))=wav{ensure!(d.is_finite()&&d>0.,"无效 WAV 时长");Some((file(p)?,d))}else{None};
 let probe=tool("ffprobe.exe")?.args(["-v","error","-select_streams","v:0","-show_entries","stream=avg_frame_rate,duration:format=duration","-of","json",v]).output()?;
 let info:serde_json::Value=serde_json::from_slice(&probe.stdout)?;
 let stream=&info["streams"][0];
 let (n,d)=stream["avg_frame_rate"].as_str().and_then(|s|s.split_once('/')).context("无法读取视频帧率")?;
 let rate=n.parse::<f64>()?/d.parse::<f64>()?;
 ensure!((1.0..=500.).contains(&rate),"视频帧率异常");
 let fps=rate.min(30.);
 let duration=stream["duration"].as_str().or_else(||info["format"]["duration"].as_str()).context("无法读取时长")?.parse::<f64>()?;
 ensure!(duration>0.&&duration.is_finite(),"视频时长异常");
 let pose=Pose(unsafe{pose_open(MODEL.as_ptr(),MODEL.len())});
 ensure!(!pose.0.is_null(),"无法加载 Windows ONNX Runtime 或 MoveNet");
 let filter=format!("fps={fps},scale=192:192:force_original_aspect_ratio=decrease,pad=192:192:(ow-iw)/2:(oh-ih)/2");
 let mut child=tool("ffmpeg.exe")?.args(["-nostdin","-v","error","-xerror","-i",v,"-map","0:v:0","-an","-vf",&filter,"-pix_fmt","rgb24","-f","rawvideo","pipe:1"]).stdout(Stdio::piped()).spawn()?;
 let mut frames=Vec::new();
 let read=(||->Result<()>{
 let mut pipe=child.stdout.take().unwrap();let mut buf=vec![0;192*192*3];
 while pipe.read(&mut buf[..1])?!=0{
 pipe.read_exact(&mut buf[1..])?;
 let mut points=[[0f32;3];17];
 ensure!(unsafe{pose_run(pose.0,buf.as_ptr(),points.as_mut_ptr().cast())}==1,"姿态识别失败");
 frames.push(points);
 if frames.len()%10==1{ensure!(progress(frames.len() as f64/fps/duration),"已取消");}
 }Ok(())})();
 if read.is_err(){let _=child.kill();}
 let status=child.wait()?;read?;
 ensure!(status.success()&&!frames.is_empty(),"视频解码失败");
 ensure!(progress(1.),"已取消");
 let hits=detect(&frames,fps);
 let mut rpp=format!("<REAPER_PROJECT 0.1 \"7.0/x64\" 0\n TIMEMODE 5 -1 -1 {rate:.9} 0 0 -1\n SAMPLERATE 48000 1 0\n");
 let mut csv=String::from("marker,seconds,foot\n");
 for (i,(t,side)) in hits.iter().enumerate(){
 let k=i+1;let foot=["L","R"][*side];
 rpp+=&format!(" MARKER {k} {t:.9} \"Foot {foot} {k:03}\" 0 0 1 B 0 0 1\n");
 csv+=&format!("{k},{t:.9},{foot}\n");
 }
 rpp+=&format!(" <TRACK\n NAME \"Video\"\n VOLPAN 0 0 -1 -1 1\n <ITEM\n POSITION 0\n LENGTH {duration:.9}\n <SOURCE VIDEO\n FILE \"{v}\"\n >\n >\n >\n");
 for side in 0..2{
 rpp+=&format!(" <TRACK\n NAME \"Foley - Foot {}\"\n",["L","R"][side]);
 if let Some((path,len))=sound{
 for (i,&(t,s)) in hits.iter().enumerate().filter(|(_,h)|h.1==side){
 let _=s;
 rpp+=&format!(" <ITEM\n POSITION {t:.9}\n LENGTH {len:.9}\n LOOP 0\n NAME \"Step {:03}\"\n <SOURCE WAVE\n FILE \"{path}\"\n >\n >\n",i+1);
 }}
 rpp+=" >\n";
 }
 rpp+=">\n";
 fs::create_dir_all(root)?;
 let dir=root.join(format!("Foley-{}",std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH)?.as_nanos()));
 fs::create_dir(&dir)?;
 let project=dir.join("Foley.rpp");
 fs::write(dir.join("Footsteps.csv"),csv)?;
 fs::write(&project,rpp)?;
 Ok((project,hits.len()))
}

#[cfg(test)]
mod tests{
 use super::*;
 #[test]fn gait(){
 let mut frames=vec![[[0.;3];17];110];
 for (i,f) in frames.iter_mut().enumerate(){
 for side in 0..2{
 f[11+side]=[0.4,0.5,0.9];
 let dt=(i as f32-(30+side*17) as f32).abs();
 f[15+side]=[0.8-0.016*(dt.min(6.)),0.5,0.9];
 }}
 let hits=detect(&frames,30.);
 assert_eq!(hits,vec![(1.,0),(47./30.,1)]);
 assert!(detect(&vec![frames[0];120],30.).is_empty());
 assert!(detect(&vec![[[0.;3];17];120],30.).is_empty());
 }
 #[test]fn smoke(){
 let Some(path)=std::env::var_os("FOLEY_VIDEO")else{return};
 let wav=std::env::var_os("FOLEY_WAV").map(PathBuf::from);
 let (project,n)=create(Path::new(&path),wav.as_deref().map(|p|(p,0.1)),&std::env::temp_dir(),|_|true).unwrap();
 let text=fs::read_to_string(&project).unwrap();
 assert_eq!(text.matches(" MARKER ").count(),n);
 assert_eq!(text.matches("<SOURCE WAVE").count(),if wav.is_some(){n}else{0});
 println!("{project:?} {n}");
 }
}