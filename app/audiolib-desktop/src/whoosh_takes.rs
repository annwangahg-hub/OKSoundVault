// Four non-destructive takes of one source set. No post-FX state is stored here.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub(super) struct Settings {
    pub pitch: i32,
    pub pan: i32,
    pub speed: i32,
    pub size: i32,
    pub motion: i32,
    pub impact: i32,
    pub offset: i32,
    pub direction: i32,
    pub distance: i32, // closest approach in cm
    pub doppler: i32,  // percent of the original pass
    pub curve: i32,
    pub duration: i32, // 0 = automatic, otherwise frames (fps > 0) or ms
    pub fps: i32,
}

impl Settings {
    pub fn variants(self) -> [Self; 4] {
        // Keep four distinct speeds, including when A is at a speed limit.
        let mut takes = [self; 4];
        for (i, (ratio, size)) in [(130, 25), (80, 85), (110, 65)].into_iter().enumerate() {
            let preferred = ((self.speed * ratio + 50) / 100).clamp(50, 200);
            let speed = (50..=200)
                .filter(|s| takes[..=i].iter().all(|t| (t.speed - *s).abs() >= 8))
                .min_by_key(|s| (preferred - *s).abs())
                .unwrap_or(preferred);
            // A fixed timebase keeps A's exact contact across all four takes.
            // Only automatic duration depends on the new speed.
            let offset = if self.duration > 0 {
                self.offset
            } else {
                let minimum = (-150).max(2 - (21600 + 360 * self.motion) / speed);
                self.offset.clamp(minimum, 150)
            };
            takes[i+1] = Self { speed, size, offset, ..self };
        }
        takes
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn variants_keep_source_controls_and_valid_offsets() {
        for speed in 50..=200 {
            for (motion,impact) in [(0,50),(100,0),(100,50),(12,80)] {
                let a=Settings{speed,motion,impact,offset:(-150).max(2-(21600+360*motion)/speed),size:54,pitch:-2,pan:30,..Default::default()};
                let set=a.variants();
                assert_eq!(set[0],a);
                for (i,t) in set.iter().enumerate(){
                    assert!((50..=200).contains(&t.speed));
                    assert!(set[..i].iter().all(|u|(u.speed-t.speed).abs()>=8));
                    assert_eq!((t.motion,t.impact,t.pan,t.pitch),(motion,impact,30,-2));
                    assert!((21600+360*motion)/t.speed+t.offset>=2);
                }
            }
        }
    }
    #[test]
    fn fixed_duration_preserves_trajectory_and_contact() {
        for (duration, fps) in [(2000, 0), (48, 24), (120, 60)] {
            let a = Settings {
                speed: 180, motion: 2, impact: 55, offset: -150, direction: 3,
                distance: 550, doppler: 128, curve: -70, duration, fps, ..Default::default()
            };
            let set = a.variants();
            for (i, t) in set.iter().enumerate() {
                assert!(set[..i].iter().all(|u| u.speed != t.speed));
                assert_eq!(*t, Settings { speed: t.speed, size: t.size, ..a });
            }
        }
    }
}
