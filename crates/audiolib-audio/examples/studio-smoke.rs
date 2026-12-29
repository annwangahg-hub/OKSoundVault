//! Exercise the real decoder, analysis and processed export on a stereo PCM fixture.
use audiolib_audio::studio::{Fx, print_wav, scan};

fn main() {
    let dir = std::env::temp_dir().join(format!("ale-qa-{}", std::process::id()));
    std::fs::create_dir(&dir).unwrap();
    let path = dir.join("source.wav");
    let out = dir.join("print.wav");
    let mut wav = b"RIFF".to_vec();
    wav.extend(960036u32.to_le_bytes());
    wav.extend(b"WAVEfmt ");
    wav.extend(16u32.to_le_bytes());
    wav.extend([1, 0, 2, 0]);
    wav.extend(48000u32.to_le_bytes());
    wav.extend(192000u32.to_le_bytes());
    wav.extend([4, 0, 16, 0]);
    wav.extend(b"data");
    wav.extend(960000u32.to_le_bytes());
    for i in 0..240000 {
        let s = if (24000..216000).contains(&i) {
            (3276. * (std::f64::consts::TAU * i as f64 / 48.).sin()) as i16
        } else { 0 };
        wav.extend(s.to_le_bytes());
        wav.extend((s / 2).to_le_bytes());
    }
    std::fs::write(&path, &wav).unwrap();
    let r = scan(&path, 0., 5.).unwrap();
    println!("{}  {:?}  {:+.2} dB", r.text, r.hits, r.gain);
    assert_eq!(r.hits.len(), 1);
    assert!((r.first-0.49).abs()<0.001 && (r.last-4.53).abs()<0.001);
    let fx = Fx { path: path.clone(), reverse: true, fade: true, db: r.gain, cuts:0, ..Default::default() };
    print_wav(fx, 0.5, 2., &out).unwrap();
    let v = std::fs::read(&out).unwrap();
    assert_eq!(v.len(), 44+72000*8);
    for i in 0..72000usize {
        for j in 0..2 {
            let o = 44+8*i+4*j;
            let p = 44+4*(95999-i)+2*j;
            let source = i16::from_le_bytes(wav[p..p+2].try_into().unwrap()) as f32 / 32768.;
            let actual = f32::from_le_bytes(v[o..o+4].try_into().unwrap());
            let k = i.min(71999-i).min(240) as f32 / 240.;
            assert!((actual-source*10f32.powf(r.gain/20.)*k).abs()<0.00001);
        }
    }
    println!("{}", scan(&out, 0., 1.5).unwrap().text);
    for i in 0..240000usize {
        for (j,hz) in [50.,10000.].into_iter().enumerate() {
            let v=(5000.*(std::f64::consts::TAU*i as f64*hz/48000.).sin()) as i16;
            let p=44+i*4+2*j;
            wav[p..p+2].copy_from_slice(&v.to_le_bytes());
        }
    }
    std::fs::write(&path,&wav).unwrap();
    for (hp,lp) in [(0,0),(500,0),(0,1000),(500,1000)] {
        let dest=dir.join(format!("eq{hp}-{lp}.wav"));
        audiolib_audio::studio::set_cuts(hp,lp);
        let fx=Fx{path:path.clone(),reverse:true,cuts:audiolib_audio::studio::cuts(),..Default::default()};
        print_wav(fx,0.5,2.,&dest).unwrap();
        let bytes=std::fs::read(&dest).unwrap();
        for j in 0..2 {
            let rms=((24000..72000usize).map(|i|{
                let p=44+8*i+j*4;
                (f32::from_le_bytes(bytes[p..p+4].try_into().unwrap()) as f64).powi(2)
            }).sum::<f64>()/48000.).sqrt();
            let db=20.*(rms*2f64.sqrt()*32768./5000.).log10();
            println!("{hp}/{lp} channel {j}: {db:.2} dB");
            if (j==0&&hp>0)||(j==1&&lp>0) { assert!(db< -36.) } else { assert!(db.abs()<0.1) }
        }
        std::fs::remove_file(dest).unwrap();
    }
    use audiolib_audio::{studio,layers};
    studio::set_bells([0.5,1.,0.5,0.5,0.5,0.5,0.5,0.5,0.5]);
    studio::reset_eq();
    assert_eq!(studio::cuts(),0);
    studio::set_bells([0.5,1.,0.5,0.5,0.5,0.5,0.5,0.5,0.5]);
    assert!((studio::curve(studio::cuts(),632.45)-12.).abs()<0.01);
    let layer=layers::Layer{fx:Fx{path:path.clone(),cuts:studio::cuts(),..Default::default()},start:0.,end:1.,gain:-6.,pitch:0.};
    let mut second=layer.clone();second.pitch=12.;second.fx.reverse=true;
    let delayed=vec![(layer.clone(),13,String::new()),(second.clone(),60,String::new())];
    let monitor=dir.join("preview");
    let preview=layers::render_design(delayed.clone(),&monitor,Some(1.)).unwrap();
    let pcm=std::fs::read(&preview).unwrap();
    assert_eq!(std::fs::read_dir(&monitor).unwrap().count(),1);
    let printed=dir.join("reference");
    let full=std::fs::read(layers::render_design(delayed,&printed,None).unwrap()).unwrap();
    assert_eq!(pcm.len()-44,(full.len()-44)/2);
    for (a,b) in pcm[44..].chunks_exact(2).zip(full[44..].chunks_exact(4)){
        let x=f32::from_le_bytes(b.try_into().unwrap());
        assert_eq!(i16::from_le_bytes(a.try_into().unwrap()),(x.clamp(-1.,1.)*32767.).round() as i16);
    }
    std::fs::remove_file(preview).unwrap();
    std::fs::remove_dir(monitor).unwrap();
    for name in ["Layer-1.wav","Layer-2.wav","Mix.wav","Layers.rpp"]{
        std::fs::remove_file(printed.join(name)).unwrap();
    }
    std::fs::remove_dir(printed).unwrap();
    println!("PASS delayed preview and print");
    let folder=dir.join("mix");
    let mix=layers::render(vec![layer,second],&folder,None).unwrap();
    assert_eq!(mix.metadata().unwrap().len(),44+48000*8);
    assert_eq!(folder.join("Layer-2.wav").metadata().unwrap().len(),44+24000*8);
    for f in ["Mix.wav","Layer-1.wav","Layer-2.wav","Layers.rpp"]{std::fs::remove_file(folder.join(f)).unwrap();}
    std::fs::remove_dir(folder).unwrap();
    println!("PASS reset, EQ, layers and pitch");
    std::fs::remove_file(path).unwrap();
    std::fs::remove_file(out).unwrap();
    std::fs::remove_dir(dir).unwrap();
    println!("PASS 144000 samples");
}
