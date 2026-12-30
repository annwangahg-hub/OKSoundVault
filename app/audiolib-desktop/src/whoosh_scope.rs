// The native renderer writes 48 kHz interleaved stereo f32 after a 44-byte header.
pub const WIDTH: usize = 1200;
pub const HEIGHT: usize = 64;
pub fn stereo(samples: &[u8]) -> Vec<u8> {
    let frames = samples.len() / 8;
    let mut rgb = [18, 24, 27].repeat(WIDTH * HEIGHT);
    for x in 0..WIDTH {
        let start = x * frames / WIDTH;
        let end = ((x + 1) * frames / WIDTH).max(start + 1).min(frames);
        let mut peak = [0.0_f32; 2];
        for frame in samples[start * 8..end * 8].chunks_exact(8) {
            for (ch, bytes) in frame.chunks_exact(4).enumerate() {
                let sample = f32::from_le_bytes(bytes.try_into().unwrap());
                peak[ch] = peak[ch].max(sample.abs());
            }
        }
        for (ch, color) in [[117, 215, 201], [115, 181, 203]].iter().enumerate() {
            let center = 16 + ch * 32;
            let h = (peak[ch].min(1.) * 15.).ceil() as usize;
            for y in center - h..=center + h {
                let off = 3 * (y * WIDTH + x);
                rgb[off..off + 3].copy_from_slice(color);
            }
        }
    }
    rgb
}

#[test]
fn stereo_peaks() {
    let mut input = vec![0u8; WIDTH * 16];
    input[8..12].copy_from_slice(&(-1f32).to_le_bytes());
    input[WIDTH * 16 - 4..].copy_from_slice(&0.5f32.to_le_bytes());
    let image = stereo(&input);
    let pixel = |x: usize, y: usize| image[3 * (y * WIDTH + x)];
    assert_eq!((pixel(0, 1), pixel(0, 40)), (117, 18));
    assert_eq!((pixel(WIDTH - 1, 8), pixel(WIDTH - 1, 40)), (18, 115));
    assert_eq!(stereo(&[]).len(), WIDTH * HEIGHT * 3);
}
