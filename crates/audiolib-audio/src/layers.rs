//! Render a bounded stereo audition and sample-aligned stems without editing source media.
use crate::decoder::{Decoder,ResampledDecoder};
use crate::studio::{Fx,Process,Eq};
use std::{path::{Path,PathBuf},io::Write};

#[derive(Clone)]
pub struct Layer{pub fx:Fx,pub start:f64,pub end:f64,pub gain:f32,pub pitch:f32}
fn wav(path:&Path,values:&[f32],pcm:bool)->Result<(),String>{
    let mut out=std::io::BufWriter::new(std::fs::File::create_new(path).map_err(|e|e.to_string())?);
    let bytes=if pcm{2u16}else{4};
    let len=values.len() as u32*bytes as u32;
    let mut h=b"RIFF".to_vec();
    h.extend((36+len).to_le_bytes());h.extend(b"WAVEfmt ");h.extend(16u32.to_le_bytes());
    h.extend((if pcm{1u16}else{3}).to_le_bytes());h.extend(2u16.to_le_bytes());
    h.extend(48000u32.to_le_bytes());h.extend((96000*bytes as u32).to_le_bytes());
    h.extend((2*bytes).to_le_bytes());h.extend((bytes*8).to_le_bytes());h.extend(b"data");h.extend(len.to_le_bytes());
    let write=||->std::io::Result<()>{
        out.write_all(&h)?;
        for &v in values{
            if pcm {out.write_all(&((v.clamp(-1.,1.)*32767.).round() as i16).to_le_bytes())?}
            else{out.write_all(&v.to_le_bytes())?}
        }
        out.flush()
    };
    let mut write=write;write().map_err(|e|e.to_string())
}
pub fn render(layers:Vec<Layer>,dir:&Path,preview:Option<f32>)->Result<PathBuf,String>{
    if layers.len()>4{return Err("最多四层".into())}
    render_design(layers.into_iter().map(|l|(l,0,String::new())).collect(),dir,preview)
}
/// Offset is in milliseconds. Render aligned stereo WAVs with shared headroom.
pub fn render_design(layers:Vec<(Layer,u32,String)>,dir:&Path,preview:Option<f32>)->Result<PathBuf,String>{
    if layers.is_empty() || layers.len()>6{return Err("请先添加并启用素材".into())}
    std::fs::create_dir(dir).map_err(|e|e.to_string())?;
    let mut mix=vec![];
    let mut rpp=String::from("<REAPER_PROJECT 0.1 \"7.0/win64\" 0\n  SAMPLERATE 48000 0 0\n");
    let mut tracks=Vec::new();
    for (i,(l,delay,role)) in layers.into_iter().enumerate(){
        let mut d=Decoder::open(&l.fx.path).map_err(|e|e.to_string())?;
        let m=&d.info.metadata;
        let (rate,ch)=(m.sample_rate,m.channels as usize);
        let start=(l.start*rate as f64).round() as u64;
        let end=((l.end*rate as f64).round() as u64).min(m.frames);
        if end<=start || !(1..=64).contains(&ch) || rate==0{return Err("无效选区或声道数".into())}
        let target=(48000.*2f32.powf(-l.pitch.clamp(-12.,12.)/12.)).round() as u32;
        if (end-start) as f64*target as f64/rate as f64>48000.*120.{return Err("变调后最长 120 秒，请先框选片段".into())}
        d.process=Some(Process{eq:Eq::new(rate,false),fx:l.fx,start,end,cursor:start,fade:(rate as u64/200).max(1)});
        let mut dec=ResampledDecoder::new_bounded(d,target,start,end).map_err(|e|e.to_string())?;
        // Preview needs only the sum. Place each decoded block directly
        // at its delay, preserving the original per-sample addition order.
        let offset=delay.min(3000) as usize*96;
        let mut cursor=offset;
        let mut stem=if preview.is_none(){vec![0f32;offset]}else{Vec::new()};
        let gain=10f32.powf(l.gain.clamp(-60.,12.)/20.);
        loop{
            let block=dec.next().map_err(|e|e.to_string())?;
            if block.is_empty(){break}
            let samples=block.len()/ch*2;
            if mix.len()<cursor+samples{mix.resize(cursor+samples,0f32)}
            if preview.is_none(){stem.reserve(samples)}
            for frame in block.chunks_exact(ch){
                let l=frame[0]*gain;
                let r=frame[1.min(ch-1)]*gain;
                if !l.is_finite() || !r.is_finite(){return Err("解码失败或音频无效".into())}
                mix[cursor]+=l;
                mix[cursor+1]+=r;
                cursor+=2;
                if preview.is_none(){stem.extend([l,r]);}
            }
        }
        if cursor==offset{return Err("解码失败或音频无效".into())}
        if preview.is_none(){
            let name=format!("Layer-{}.wav",i+1);
            let title=if role.is_empty(){format!("Layer {}",i+1)}else{role.replace(['"','\r','\n']," ")};
            let secs=stem.len() as f64/96000.;
            tracks.push((name.clone(),stem));
            rpp+=&format!("  <TRACK\n    NAME \"{}\"\n    <ITEM\n      POSITION 0\n      LENGTH {:.9}\n      <SOURCE WAVE\n        FILE \"{}\"\n      >\n    >\n  >\n",title,secs,name);
        }
    }
    let peak=mix.iter().fold(1f32,|a,v|a.max(v.abs()));
    let volume=preview.unwrap_or(1.).clamp(0.,1.)/peak;
    for v in &mut mix{*v*=volume;}
    let path=dir.join("Mix.wav");
    wav(&path,&mix,preview.is_some())?;
    if preview.is_none(){
        for (name,mut samples) in tracks{
            for s in &mut samples{*s/=peak;}
            wav(&dir.join(name),&samples,false)?;
        }
        rpp+=">\n";
        std::fs::write(dir.join("Layers.rpp"),rpp).map_err(|e|e.to_string())?;
    }
    Ok(path)
}