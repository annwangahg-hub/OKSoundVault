//! Local-only diagnostics. No writes to the scanned directory.
use std::{
    collections::{BTreeMap, VecDeque},
    fs::{self,File},
    io::{BufWriter,Write},
    path::{Path,PathBuf},
    sync::{Arc,atomic::{AtomicU64,Ordering}},
    time::{Duration,Instant},
};

pub(super) struct Report {
    dir:PathBuf,
    output:Option<BufWriter<File>>,
    failed:bool,
    groups:BTreeMap<&'static str,u64>,
}
fn category(reason:&str)->&'static str {
    let s=reason.to_ascii_lowercase();
    if s.contains("timeout") || s.contains("timed out") {"超时"}
    else if s.contains("denied") || s.contains("os error 5)") || s.contains("拒绝") {"访问受限"}
    else if s.contains("not found") || s.contains("os error 2)") || s.contains("os error 3)") || s.contains("找不到") {"路径不存在"}
    else if s.contains("symbolic link") || s.contains("directory cycle") || s.contains("outside scan root") {"链接或越界目录"}
    else if ["audio","format","mpeg","codec","id3","frame","vorbis","riff","wav","flac","ogg","header"].iter().any(|v|s.contains(v)) {"音频解析"}
    else if s.contains("database") || s.contains("sqlite") {"数据库"}
    else {"其他"}
}
impl Report {
    pub(super) fn new(dir:PathBuf)->Self{
        Self{dir,output:None,failed:false,groups:Default::default()}
    }
    pub(super) fn issue(&mut self,path:&str,reason:&str){
        let group=category(reason);
        *self.groups.entry(group).or_default()+=1;
        if self.failed{return}
        let write=(||->std::io::Result<()>{
            if self.output.is_none(){
                fs::create_dir_all(&self.dir)?;
                let name=format!("Scan-{}-{}.txt",chrono::Local::now().format("%Y%m%d-%H%M%S"),uuid::Uuid::new_v4().simple());
                let mut out=BufWriter::new(File::create_new(self.dir.join(name))?);
                writeln!(out,"\u{feff}分类\t文件或目录\t原因")?;
                self.output=Some(out);
            }
            let clean=|v:&str|v.replace(['\r','\n','\t']," ");
            writeln!(self.output.as_mut().unwrap(),"{group}\t{}\t{}",clean(path),clean(reason))
        })();
        if write.is_err(){self.failed=true;}
    }
    pub(super) fn finish(&mut self)->String{
        let mut summary=String::new();
        if let Some(out)=self.output.as_mut(){
            let totals=self.groups.iter().map(|(k,v)|format!("{k} {v}")).collect::<Vec<_>>().join(" · ");
            if writeln!(out,"\n{totals}").and_then(|_|out.flush()).is_err(){self.failed=true}
            summary=totals;
        }
        self.output=None;
        if self.failed{"报告写入失败或不完整 / Report incomplete".into()}else{summary}
    }
}

// Don't delay the first scanned file for a full directory count. Prefer a
// previous completed scan; only estimate unknown roots in a background walk.
pub(super) struct Meter {
    total: Arc<AtomicU64>,
    window:VecDeque<(Instant,u64)>,
}
impl Meter {
    pub(super) fn new(root:&Path,known:u64)->Self{
        let total=Arc::new(AtomicU64::new(known));
        if known==0 {
            let weak=Arc::downgrade(&total);
            let base=root.to_owned();
            let _=std::thread::Builder::new().name("scan-estimate".into()).spawn(move||{
                std::thread::sleep(Duration::from_secs(3));
                let mut stack=vec![base.clone()];
                let mut count=0u64;
                while let Some(path)=stack.pop(){
                    if weak.strong_count()==0{return}
                    let Ok(real)=path.canonicalize() else{continue};
                    if !real.starts_with(&base){continue}
                    let Ok(entries)=fs::read_dir(real) else{continue};
                    for e in entries.flatten(){
                        if weak.strong_count()==0{return}
                        let Ok(kind)=e.file_type() else{continue};
                        if kind.is_symlink(){continue}
                        if kind.is_dir(){
                            #[cfg(windows)]
                            {
                                use std::os::windows::fs::MetadataExt;
                                if e.metadata().map_or(true,|m|m.file_attributes() & 0x400 != 0){continue}
                            }
                            stack.push(e.path());
                        }else if kind.is_file() && audiolib_audio::is_supported_audio_extension(&e.path()){count+=1;}
                    }
                }
                if let Some(n)=weak.upgrade(){n.store(count,Ordering::Relaxed);}
            });
        }
        Self{total,window:VecDeque::from([(Instant::now(),0)])}
    }
    pub(super) fn sample(&mut self,processed:u64,paused:bool,zh:bool)->String{
        if paused {self.window.clear();return String::new()}
        let now=Instant::now();
        self.window.push_back((now,processed));
        while self.window.len()>2 && now.duration_since(self.window[1].0).as_secs()>=15 {self.window.pop_front();}
        let (t,start)=self.window[0];
        let dt=now.duration_since(t).as_secs_f64();
        if dt<1. {return String::new()}
        let rate=processed.saturating_sub(start) as f64/dt;
        let left=self.total.load(Ordering::Relaxed).saturating_sub(processed);
        let eta=if left>0 && rate>0. && dt>=3. {
            let sec=(left as f64/rate).ceil() as u64;
            format!("{} {:02}:{:02}:{:02}",if zh{"本目录约剩"}else{"Folder ETA"},sec/3600,sec/60%60,sec%60)
        }else if zh{"剩余时间估算中".into()}else{"Estimating".into()};
        format!("{rate:.1} {} · {eta}  |  ",if zh{"个/秒"}else{"files/s"})
    }
}
