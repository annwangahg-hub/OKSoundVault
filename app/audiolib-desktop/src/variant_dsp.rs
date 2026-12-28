// Offline only. Keep detector gain linked across channels, including multi-channel Foley.
use std::io::{self,Read,Write,Seek,SeekFrom};
use std::sync::atomic::{AtomicBool,Ordering};
pub(super) struct Shape {
 pub name:&'static str, pub pitch:f32, pub speed:f32,
 low:f32, high:f32, attack:f32, body:f32, width:f32, knee:f32, release:f32,
}
fn gain(db:f32)->f32{10f32.powf(db/20.)}
pub(super) fn shape(index:usize,seed:u128)->Shape{
 // Different envelopes and colour, not amplitude-only changes.
 let (name,low,high,attack,body,width,knee,release)=match index%4{
  0=>("Punch",1.,2.,4.,-4.5,0.90,2000.,0.050),
  1=>("Warm",3.8,-4.5,-2.,0.8,0.86,1550.,0.135),
  2=>("Air",-3.8,4.3,-1.,0.5,1.17,3350.,0.100),
  _=>("Soft",0.3,-2.,-5.5,1.7,1.06,2750.,0.170),
 };
 // Trim the louder attack profile so it does not dominate a round robin.
 let trim=[-3.5,-1.,0.6,1.7][index%4];
 let rnd=|i:u32| ((seed>>i) as u16) as f32/32767.5-1.;
 Shape{name,pitch:rnd(0)*0.55,speed:1.+rnd(16)*0.04,
 low:gain(low+rnd(32)*1.25)-1.,high:gain(high+rnd(48)*1.1)-1.,
 attack:gain(attack+trim+rnd(64)*1.2),body:gain(body+trim+rnd(80)*0.85),
 width:width+rnd(96)*0.055,knee:knee*(1.+0.22*rnd(112)),release}
}
fn invalid()->io::Error{io::Error::new(io::ErrorKind::InvalidData,"变体 WAV 格式不支持或不完整")}
struct Processor{
 lo:Vec<f32>,hi:Vec<f32>,a:f32,b:f32,fast:f32,slow:f32,rise:f32,fall:f32,tail:f32,
}
impl Processor{
 fn new(n:usize,hz:u32,s:&Shape)->Self{
  let rate=hz as f32;
  let alpha=|f:f32| 1.-(-std::f32::consts::TAU*f/rate).exp();
  Self{lo:vec![0.;n],hi:vec![0.;n],a:alpha(310.),b:alpha(s.knee),fast:0.,slow:0.,
   rise:1.-(-1./(0.017*rate)).exp(),fall:1.-(-1./(0.006*rate)).exp(),tail:1.-(-1./(s.release*rate)).exp()}
 }
 fn frame(&mut self,x:&mut[f32],s:&Shape){
  let mut peak=0f32;
  for (i,v) in x.iter_mut().enumerate(){
   if !v.is_finite(){*v=0.;}
   *v=v.clamp(-8.,8.);
   peak=peak.max(v.abs());
   self.lo[i]+=self.a*(*v-self.lo[i]);self.hi[i]+=self.b*(*v-self.hi[i]);
   *v+=s.low*self.lo[i]+s.high*(*v-self.hi[i]);
  }
  self.fast+=(peak-self.fast)*if peak>self.fast{1.}else{self.fall};
  self.slow+=(peak-self.slow)*if peak>self.slow{self.rise}else{self.tail};
  let attack=((self.fast-self.slow)/(self.fast+0.00001)*1.5).clamp(0.,1.);
  let env=s.body+(s.attack-s.body)*attack;
  if x.len()==2{
   let side=(x[0]-x[1])*0.5*(s.width-1.);x[0]+=side;x[1]-=side;
  }
  let max=x.iter().fold(0f32,|p,v|p.max(v.abs()))*env;
  // Linked soft knee, ceiling below -0.9 dBFS. Do not boost quiet source files.
  let scale=if max>0.76{env*(0.76+0.13*((max-0.76)/0.13).tanh())/max}else{env};
  for v in x{*v*=scale;}
 }
}
// Preserve RIFF metadata and format. Both the renderer's float WAV and REAPER
// PCM output are handled in bounded blocks with state across block boundaries.
pub(super) fn copy_wav(input:&mut (impl Read+Seek),out:&mut impl Write,s:&Shape,cancel:&AtomicBool)->io::Result<()>{
 let mut dsp=None;
 walk(input,out,cancel,|x,hz|{
  dsp.get_or_insert_with(||Processor::new(x.len(),hz,s)).frame(x,s);
  Ok(())
 })
}
fn walk(input:&mut (impl Read+Seek),out:&mut impl Write,cancel:&AtomicBool,mut process:impl FnMut(&mut [f32],u32)->io::Result<()>)->io::Result<()>{
 let length=input.seek(SeekFrom::End(0))?;
 input.rewind()?;
 let mut header=[0u8;12];input.read_exact(&mut header)?;
 if &header[..4]!=b"RIFF"||&header[8..]!=b"WAVE"{return Err(invalid())}
 out.write_all(&header)?;
 let mut format=None;
 let mut done=false;
 while input.stream_position()?<length{
  if cancel.load(Ordering::Relaxed){return Err(io::Error::other("已停止"));}
  let mut h=[0u8;8];input.read_exact(&mut h)?;
  let size=u32::from_le_bytes(h[4..].try_into().unwrap()) as u64;
  let padded=size+size%2;
  if padded>length-input.stream_position()?{return Err(invalid())}
  out.write_all(&h)?;
  if &h[..4]==b"fmt "{
   if !(16..=65536).contains(&size){return Err(invalid())}
   let mut f=vec![0u8;padded as usize];input.read_exact(&mut f)?;out.write_all(&f)?;
   let u=|i:usize|u16::from_le_bytes([f[i],f[i+1]]);
   let tag=if u(0)==65534 && size>=40{u(24)}else{u(0)};
   let n=u(2) as usize;let hz=u32::from_le_bytes(f[4..8].try_into().unwrap());
   if !matches!((tag,u(14)),(3,32)|(1,16|24|32))||n==0||n>128||hz==0{return Err(invalid())}
   let bytes=u(14) as usize/8;
   if u(12) as usize!=n*bytes{return Err(invalid())}
   format=Some((n,hz,tag,bytes));
  }else if &h[..4]==b"data"{
   let (n,hz,tag,b)=format.ok_or_else(invalid)?;
   let stride=n*b;
   if size==0||size%stride as u64!=0||done{return Err(invalid())}

   let mut x=vec![0f32;n];
   let mut buf=vec![0u8;stride*(65536/stride)];
   let mut left=size as usize;
   while left>0{
    if cancel.load(Ordering::Relaxed){return Err(io::Error::other("已停止"));}
    let k=left.min(buf.len());input.read_exact(&mut buf[..k])?;
    for frame in buf[..k].chunks_exact_mut(stride){
     for (v,p) in x.iter_mut().zip(frame.chunks_exact(b)){
      let mut a=[0u8;4];a[4-b..].copy_from_slice(p);
      *v=if tag==3{f32::from_le_bytes(a)}else{i32::from_le_bytes(a) as f32/2147483648.};
     }
     process(&mut x,hz)?;
     for (v,p) in x.iter().zip(frame.chunks_exact_mut(b)){
      // Leave untouched PCM frames bit-exact, including 32-bit integer low bits.
      if tag==1 && b==4 && *v==i32::from_le_bytes((&*p).try_into().unwrap()) as f32/2147483648.{continue;}
      let a=if tag==3{v.to_le_bytes()}else{((v*(1u64<<(8*b-1)) as f32).round() as i32).to_le_bytes()};
      p.copy_from_slice(&a[..b]);
     }
    }
    out.write_all(&buf[..k])?;left-=k;
   }
   if size%2!=0{let mut pad=[0];input.read_exact(&mut pad)?;out.write_all(&pad)?;}
   done=true;
  }else if io::copy(&mut input.take(padded),out)?!=padded{return Err(invalid())}
 }
 if !done{return Err(invalid())}
 Ok(())
}

// Random access is limited to offline selections. All channels share one time map.
struct Clip { data:Vec<f32>, channels:usize, rate:u32, start:usize, peak:f32 }
impl Clip {
 fn read(file:&mut std::fs::File,stop:&AtomicBool)->io::Result<Self>{
  let mut clip=Self{data:vec![],channels:0,rate:0,start:0,peak:0.};
  walk(file,&mut io::sink(),stop,|frame,hz|{
   if clip.data.len()+frame.len()>16*1024*1024{
    return Err(io::Error::other("素材太长，请框选较短片段生成变体"));
   }
   clip.channels=frame.len();
   clip.rate=hz;
   for &v in frame.iter(){
    let v=if v.is_finite(){v.clamp(-8.,8.)}else{0.};
    clip.peak=clip.peak.max(v.abs());
    clip.data.push(v);
   }
   Ok(())
  })?;
  clip.start=clip.data.iter().position(|v|v.abs()>clip.peak*0.035).unwrap_or(0)/clip.channels;
  Ok(clip)
 }
 fn frames(&self)->usize{self.data.len()/self.channels}
 fn sample(&self,t:usize,c:usize,n:usize)->f32{
  let frame=&self.data[t*self.channels..][..self.channels];
  if n==1 && self.channels>1{frame.iter().sum::<f32>()/self.channels as f32}
  else{frame[c%self.channels]}
 }
}
fn smooth(t:f32)->f32{let x=t.clamp(0.,1.);x*x*(3.-2.*x)}
// Independent implementation based on Fagerström, Schlecht & Välimäki,
// One-to-Many Conversion for Percussive Samples, DAFx 2021, section 3.
// https://dafx2020.mdw.ac.at/proceedings/papers/DAFx20in21_paper_22.pdf
// One fixed filter per take, shared across channels. No timing or envelope edits.
fn natural(src:&Clip, amount:f32, mut random:impl FnMut()->f32, stop:&AtomicBool)
 ->io::Result<Vec<f32>>{
 let rate=src.rate as f64;
 let n=src.channels;
 let length=((2.0+random() as f64)*rate*0.001).round().max(8.) as usize;
 let mut taps=[(0usize,0f64);8];
 let mut norm=0.;
 for (k,(delay,g)) in taps.iter_mut().enumerate(){
  *delay=1+(((k as f64+random() as f64)*length as f64/8.).floor() as usize);
  *g=10f64.powf(-(*delay as f64)/length as f64)*if random()<0.5{-1.}else{1.};
  norm+=*g * *g;
 }
 // Reduce bass modulation only on the parallel path with a first-order shelf.
 let shelf=10f64.powf(-18./20.);
 let k=(std::f64::consts::PI*(155./rate).min(0.4)).tan();
 let pole=k/shelf.sqrt();
 let zero=k*shelf.sqrt();
 let b0=(1.+zero)/(1.+pole);
 let b1=(zero-1.)/(1.+pole);
 let a1=(pole-1.)/(1.+pole);
 let mut state=vec![0f64;n];
 let mut y=vec![0f32;src.data.len()];
 let (mut reference,mut residual)=(0f64,0f64);
 // Use the output allocation for the shelf, then convolve backwards in place.
 for (t,(frame,dst)) in src.data.chunks_exact(n).zip(y.chunks_exact_mut(n)).enumerate(){
  if t%4096==0 && stop.load(Ordering::Relaxed){return Err(io::Error::other("已停止"))}
  for c in 0..n{
   let x=frame[c] as f64;
   let v=b0*x+state[c];
   state[c]=b1*x-a1*v;
   dst[c]=v as f32;
   reference+=x*x;
  }
 }
 let frames=src.frames();
 for t in (0..frames).rev(){
  if t%4096==0 && stop.load(Ordering::Relaxed){return Err(io::Error::other("已停止"))}
  let fade=smooth((frames-1-t) as f32/length as f32) as f64;
  for c in 0..n{
   let mut sum=0.;
   for &(delay,g) in &taps{
    if delay>t{break}
    sum+=g*y[(t-delay)*n+c] as f64;
   }
   let v=sum*fade;
   y[t*n+c]=v as f32;
   residual+=v*v;
  }
 }
 // Bound the difference signal on resonant recordings. Never boost a weak wet path.
 let mix=amount.clamp(0.,1.) as f64*(0.24/norm.sqrt()).min(0.22*(reference/residual.max(1e-30)).sqrt());
 let (mut energy,mut peak)=(0f64,0f64);
 for (v,&dry) in y.iter_mut().zip(&src.data){
  let sample=dry as f64+mix*(*v as f64);
  *v=sample as f32;
  energy+=sample*sample;
  peak=peak.max(sample.abs());
 }
 let ceiling=(src.peak as f64).clamp(0.89,0.999);
 let trim=(reference/energy.max(1e-30)).sqrt().min(ceiling/peak.max(1e-30));
 for x in &mut y{*x=(*x as f64*trim) as f32;}
 Ok(y)
}

pub(super) fn vary(input:&mut std::fs::File,out:&mut impl Write,donor:Option<std::fs::File>,
 mode:i32,strength:f32,style:usize,mut seed:u64,stop:&AtomicBool)->io::Result<()>{
 if strength<=0. {return walk(input,out,stop,|_,_|Ok(()));}
 let src=Clip::read(input,stop)?;
 let other=donor.map(|mut f|Clip::read(&mut f,stop)).transpose()?;
 if other.as_ref().is_some_and(|d|d.peak<1e-7){return Err(io::Error::other("混合素材静音"))}
 let mut rng=||{
  seed=seed.wrapping_mul(6364136223846793005).wrapping_add(1442695040888963407);
  (seed>>40) as f32/16777216.
 };
 if mode==0{
  let y=natural(&src,strength,rng,stop)?;
  let mut rendered=y.chunks_exact(src.channels);
  return walk(input,out,stop,|frame,_|{
   frame.copy_from_slice(rendered.next().ok_or_else(invalid)?);
   Ok(())
  });
 }
 let n=src.channels;
 let frames=src.frames();
 let ms=src.rate as f32/1000.;
 // Keep the initial contact in place. Re-trigger articulation on subsequent hits.
 let start=src.start+((ms*0.9) as usize).min((frames-src.start)/8);
 let mut hit=start;
 let mut contour=1f32;
 let mut texture=0f32;
 let mut repeat=0f32;
 let slew=1.-(-1./(ms*0.65)).exp();
 let mut fast=0f32;
 let mut slow=0f32;
 let release=1.-(-1./(ms*2.)).exp();
 let follow=1.-(-1./(ms*24.)).exp();
 // Bass, mid, detail, contact and decay in dB. Rotate per take of each source.
 let (bass,mid,detail,contact,decay)=match style%4 {
  0=>(5.,0.,-6.,3.,-6.),
  1=>(-6.,1.,6.,4.,-9.),
  2=>(-3.,-1.,4.,-4.,5.),
  _=>(2.,4.,-7.,-5.,2.),
 };
 let mut tone=|db:f32|gain((db+3.*rng()-1.5)*strength);
 let bands=[tone(bass),tone(mid),tone(detail)];
 let punch=tone(contact);
 let tail=tone(decay);
 let attack_ms=5.+rng()*16.;
 let decay_ms=32.+rng()*105.;
 let mut body=vec![0f32;n];
 let mut edge=vec![0f32;n];
 let cutoff=|hz:f32|1.-(-std::f32::consts::TAU*hz/src.rate as f32).exp();
 let bass_cut=cutoff(220.+rng()*290.);
 let air_cut=cutoff(1350.+rng()*2400.);
 let rise=(ms*1.8).min((frames-start) as f32/6.).max(1.);
 let scatter=if mode==1{0.85}else{0.38};
 let rebound=((19.+rng()*52.)*ms) as usize;
 let bounce=if style==2 || style==3 {scatter*(0.5+rng()*0.5)}else{0.};
 let fade=(ms*10.).min((frames-start) as f32/5.).max(1.);
 let hop=((ms*(12.+rng()*29.)) as usize).min((frames-start)/5).max(1);
 let range=((ms*92.) as usize).min((frames-start)/3);
 let mut shift=0isize;
 let mut prev=0isize;
 let delay=rng()*ms*20.;
 let mix_a=0.32+rng()*0.53;
 let mix_b=0.45+rng()*0.55;
 let mut y=src.data.clone();
 let (mut dry,mut wet)=(0f64,0f64);
 let mut peak=src.peak;
 for t in start..frames{
  if t%4096==0 && stop.load(Ordering::Relaxed){return Err(io::Error::other("已停止"))}
  let age=t-start;
  let frame=&src.data[t*n..][..n];
  let level=frame.iter().fold(0f32,|a,x|a.max(x.abs()));
  fast=level.max(fast*(1.-release));
  slow+=(fast-slow)*follow;
  if level>slow*2.1 && level>src.peak*0.06 && (t-hit) as f32>ms*32. {hit=t;}
  let elapsed=(t-hit) as f32/ms;
  let body_mix=smooth(elapsed/attack_ms);
  let target=punch+(1.-punch)*body_mix+(tail-1.)*smooth(elapsed/decay_ms);
  let env=smooth(age as f32/rise)*smooth((frames-1-t) as f32/fade);
  contour+=slew*(target-contour);
  texture+=slew*(smooth(elapsed/7.)-texture);
  let target_repeat=if t-hit>=rebound && bounce>0.{
   let dt=(t-hit-rebound) as f32/ms;
   bounce*smooth(dt/2.)*(1.-smooth(dt/26.))
  }else{0.};
  repeat+=slew*(target_repeat-repeat);
  if age%hop==0{
   prev=shift;
   let back=range.min(age);
   let ahead=range.min(frames.saturating_sub(t+2*hop));
   shift=(rng()*(back+ahead+1) as f32) as isize-back as isize;
  }
  let blend=smooth((age%hop) as f32/hop as f32);
  for c in 0..n{
   let i=t*n+c;
   let x=src.data[i];
   let delta=if let Some(d)=&other{
    let pos=d.start as f64+(age as f64-delay as f64)*d.rate as f64/src.rate as f64;
    let j=pos.max(0.) as usize;
    if pos<d.start as f64 || j+1>=d.frames(){0.}else{
     let b=pos.fract() as f32;
     let sample=d.sample(j,c,n)*(1.-b)+d.sample(j+1,c,n)*b;
     let ramp=(d.rate as f32*0.006).max(1.);
     let gate=smooth((j-d.start) as f32/ramp)*smooth((d.frames()-1-j) as f32/ramp);
     let mix=mix_a+(mix_b-mix_a)*smooth(age as f32/(ms*120.));
     gate*mix*(sample*(src.peak/d.peak).min(6.)-x*0.75)
    }
   }else{
    let at=|s:isize|src.data[((t as isize+s) as usize).min(frames-1)*n+c];
    at(prev)*(1.-blend)+at(shift)*blend-x
   };
   // Extract a short secondary contact from this hit, with a tapered exit.
   let extra=if repeat>0.{repeat*src.data[(t-rebound)*n+c]}else{0.};
   let v=x+strength*(delta*texture+extra);
   body[c]+=bass_cut*(v-body[c]);
   edge[c]+=air_cut*(v-edge[c]);
   let voiced=body[c]*bands[0]+(edge[c]-body[c])*bands[1]+(v-edge[c])*bands[2];
   y[i]=x+(voiced*contour-x)*env;
   dry+=(x as f64).powi(2);
   wet+=(y[i] as f64).powi(2);
  }
 }
 // Match body energy without moving the attack. Ramp the correction at both ends.
 let gain=((dry+1e-18)/(wet+1e-18)).sqrt().clamp(0.29,2.25) as f32;
 for (t,frame) in y.chunks_exact_mut(n).enumerate().skip(start){
  let g=1.+(gain-1.)*smooth((t-start) as f32/rise)*smooth((frames-1-t) as f32/fade);
  for v in frame{*v*=g;peak=peak.max(v.abs());}
 }
 let trim=(0.89/peak.max(0.89)).min(1.);
 let mut frames_out=y.chunks_exact(n);
 walk(input,out,stop,|frame,_|{
  for (v,sample) in frame.iter_mut().zip(frames_out.next().ok_or_else(invalid)?){*v=sample*trim;}
  Ok(())
 })
}
