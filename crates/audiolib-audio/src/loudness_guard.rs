//! Preflight source loudness off the audio worker. Only enabled by the Windows GUI.
use crate::{decoder::Decoder,measure::Powers};
use std::{path::{Path,PathBuf},sync::{Mutex,LazyLock,atomic::{AtomicBool,AtomicU64,Ordering}},time::SystemTime,collections::VecDeque};
static ENABLED: AtomicBool=AtomicBool::new(false);
static TICKET: AtomicU64=AtomicU64::new(0);
static MEASURE: Mutex<()>=Mutex::new(());
type Key=(PathBuf,u64,SystemTime);
static CACHE: LazyLock<Mutex<VecDeque<(Key,f64)>>>=LazyLock::new(||Mutex::new(VecDeque::new()));
enum State { Idle, Checking, Measured(String,f64), Confirm(String,f64,f32), Ask(String), Done(bool) }
static STATE:Mutex<State>=Mutex::new(State::Idle);
pub fn enable(){ ENABLED.store(true,Ordering::Release); }
pub(crate) fn enabled()->bool{ ENABLED.load(Ordering::Acquire) }
pub fn prompt()->(i32,String){
    let state=STATE.lock().unwrap();
    let id=TICKET.load(Ordering::Acquire) as i32;
    match &*state {
        State::Ask(msg)=>(id,msg.clone()),
        State::Checking | State::Measured(..)=>(id,String::new()),
        State::Confirm(name,source,gain)=>{
            let level=estimate(*source,*gain);
            let note=if exceeds(level) {"超过 -9 LUFS-I，是否继续试听？"}else{"已调至阈值以内，点击继续试听。"};
            (id,format!("原声 {source:.2} · 预计 {level:.2} LUFS-I  {note}\n{name}"))
        },
        _=>(0,String::new())
    }
}
pub fn answer(id:i32, allow:bool){
    let mut state=STATE.lock().unwrap();
    if id==TICKET.load(Ordering::Acquire) as i32 &&
        (matches!(*state,State::Ask(_) | State::Confirm(..)) || (!allow && matches!(*state,State::Checking))){
        *state=State::Done(allow);
    }
}
pub(crate) fn cancel(){
    let mut state=STATE.lock().unwrap();
    TICKET.fetch_add(1,Ordering::AcqRel);
    *state=State::Idle;
}
pub(crate) fn decision(gain:f32)->Option<bool>{
    let mut state=STATE.lock().unwrap();
    match &mut *state {
        State::Measured(name,source)=>{
            *state=if exceeds(estimate(*source,gain)){
                State::Confirm(std::mem::take(name),*source,gain)
            }else{State::Done(true)};
        }
        // Keep an already displayed confirmation interactive. Moving the
        // fader must never unexpectedly start playback.
        State::Confirm(_,_,current)=>*current=gain,
        _=>{}
    }
    if let State::Done(ok)=*state { *state=State::Idle; Some(ok) }else{None}
}
fn key(path:&Path)->Option<Key>{
    let m=path.metadata().ok()?;
    Some((path.to_owned(),m.len(),m.modified().ok()?))
}
fn measure(path:&Path,ticket:u64)->Result<f64,()>{
    let _lock=MEASURE.lock().unwrap();
    let active=|| TICKET.load(Ordering::Acquire)==ticket && matches!(*STATE.lock().unwrap(),State::Checking);
    if !active(){return Err(())}
    let stamp=key(path);
    if let Some(k)=&stamp {
        if let Some((_,value))=CACHE.lock().unwrap().iter().find(|(old,_)|old==k){return Ok(*value)}
    }
    let mut d=Decoder::open(path).map_err(|_|())?;
    let m=&d.info.metadata;
    let (rate,ch,frames)=(m.sample_rate,m.channels,m.frames);
    if rate<1000 || ch==0 || frames==0 {return Err(())}
    let mut p=Powers::new(rate,ch);
    let mut blocks=0usize;
    let mut gates=Vec::new();
    let mut pos=0u64;
    let mut sample=|frame:&[f32]|{
        if p.push(frame){
            blocks+=1;
            if blocks>=8 && blocks%2==0{
                let power=p.values().map(|x|x[0]).sum::<f64>();
                if power>10f64.powf((-70.+0.691)/10.) {gates.push(power)}
            }
        }
    };
    while pos<frames{
        if !active(){return Err(())}
        let data=d.read((frames-pos).min(8192) as usize).map_err(|_|())?;
        if data.len()<ch as usize {return Err(())}
        for frame in data.chunks_exact(ch as usize){sample(frame);pos+=1;}
    }
    // Short effects have no full 400 ms window. Use one zero-padded block.
    let silence=vec![0f32;ch as usize];
    for _ in pos..(u64::from(rate)*8/20){sample(&silence);}
    let value=if gates.is_empty(){f64::NEG_INFINITY}else{
        let gate=0.1*gates.iter().sum::<f64>()/gates.len() as f64;
        gates.retain(|v|*v>gate);
        -0.691+10.*(gates.iter().sum::<f64>()/gates.len() as f64).log10()
    };
    if value.is_nan() || stamp!=key(path){return Err(())}
    if let Some(k)=stamp{
        let mut cache=CACHE.lock().unwrap();
        if cache.len()>=2048{cache.pop_front();}
        cache.push_back((k,value));
    }
    Ok(value)
}
const WARNING_LUFS: f64 = -9.0;
fn estimate(source:f64,gain:f32)->f64{
    if gain==0.0{return f64::NEG_INFINITY}
    if !gain.is_finite() || gain<0.0{return f64::INFINITY}
    source + (20.0*f64::from(gain).log10()*1e5).round()/1e5
}
fn exceeds(value:f64)->bool{value > WARNING_LUFS}
pub(crate) fn start(path:PathBuf){
    cancel();
    let ticket=TICKET.load(Ordering::Acquire);
    *STATE.lock().unwrap()=State::Checking;
    let result=std::thread::Builder::new().name("loudness-check".into()).spawn(move||{
        let measured=std::panic::catch_unwind(||measure(&path,ticket)).unwrap_or(Err(()));
        let mut state=STATE.lock().unwrap();
        if ticket!=TICKET.load(Ordering::Acquire)|| !matches!(*state,State::Checking){return}
        let name=path.file_name().unwrap_or_default().to_string_lossy();
        *state=match measured{
            Ok(x)=>State::Measured(name.into_owned(),x),
            Err(_)=>State::Ask(format!("{}\n无法确认响度，是否仍要试听？",name))
        };
    });
    if result.is_err(){*STATE.lock().unwrap()=State::Ask("无法检测响度，是否仍要试听？".into());}
}
#[cfg(test)]
mod tests{
    use super::*;
    #[test]
    fn threshold_and_stale_answer(){
        assert!(!exceeds(estimate(-6.,10f32.powf(-3./20.))));
        assert!(!exceeds(estimate(-6.,10f32.powf(-4./20.))));
        assert!(exceeds(estimate(-11.,10f32.powf(3./20.))));
        assert!(!exceeds(estimate(-1.,0.)));
        assert!(!exceeds(-9.0) && !exceeds(-9.01) && !exceeds(-11.01) && exceeds(-8.99));
        let dir=tempfile::tempdir().unwrap();
        let path=dir.path().join("test.wav");
        for (amplitude,loud) in [(2000.,false),(28000.,true)]{
            let mut wav=b"RIFF0000WAVEfmt \x10\0\0\0\x01\0\x01\0\x80\xbb\0\0\0\x77\x01\0\x02\0\x10\0data0000".to_vec();
            let frames=if loud{48000u32}else{24000};
            wav[4..8].copy_from_slice(&(36+2*frames).to_le_bytes());
            wav[40..44].copy_from_slice(&(2*frames).to_le_bytes());
            for n in 0..frames{wav.extend(((amplitude*(n as f64*std::f64::consts::TAU/48.).sin()) as i16).to_le_bytes());}
            std::fs::write(&path,wav).unwrap();
            start(path.clone());
            for _ in 0..500{
                if !matches!(*STATE.lock().unwrap(),State::Checking){break}
                std::thread::sleep(std::time::Duration::from_millis(5));
            }
            if loud {
                assert_eq!(decision(1.0),None);
                let (id,msg)=prompt();assert!(msg.contains("LUFS-I"),"{msg}");
                answer(id-1,true);assert_eq!(decision(1.0),None);
                answer(id,false);assert_eq!(decision(1.0),Some(false));
            }else{assert_eq!(decision(1.0),Some(true));}
        }
    }
}
