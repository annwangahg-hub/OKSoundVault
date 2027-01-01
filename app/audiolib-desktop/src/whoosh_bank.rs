// Only the rendered bus is collected. Original assets and REAPER projects stay separate.
use std::{fs, io::{self, Read, Write}, path::{Path, PathBuf}, time::SystemTime};

// Keep banks separate even when multiple library databases live in one folder.
pub(super) fn library_root(database: &Path) -> Result<PathBuf, String> {
    let parent = database.parent().filter(|p| p.is_absolute())
        .ok_or("无法确定当前音效库的目录")?;
    let file = database.file_name().ok_or("缺少音效库文件名")?;
    let mut name = file.to_os_string();
    if file.eq_ignore_ascii_case("library.db") {
        name = "OKWhoosh".into();
    } else {
        name.push(".OKWhoosh");
    }
    Ok(parent.join(name))
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub(super) enum Kind { Whoosh, Impact }

impl Kind {
    pub fn label(self) -> &'static str {
        match self { Self::Whoosh => "Whoosh", Self::Impact => "Impact" }
    }
    pub fn bus(self, motion: i32, impact: i32) -> Option<&'static str> {
        match self {
            Self::Whoosh if motion <= 0 => None,
            Self::Impact if impact <= 0 => None,
            _ if motion == 0 || impact == 0 => Some("01_Mix.wav"),
            Self::Whoosh => Some("01_SoloWhoosh.wav"),
            Self::Impact => Some("01_SoloImpact.wav"),
        }
    }
}

// The pointer coordinate is expressed in ten-thousandths of the full file.
// Clamp the right edge to the last complete interleaved stereo frame.
pub(super) fn seek_frame(frames: usize, position: i32) -> usize {
    ((frames as u64 * position.clamp(0, 10_000) as u64 / 10_000) as usize)
        .min(frames.saturating_sub(1))
}

pub(super) struct Entry {
    pub name: String,
    pub kind: Kind,
    pub path: PathBuf,
    modified: SystemTime,
}

impl Entry {
    pub fn matches(&self, filter: i32, query: &str) -> bool {
        (filter == 0 || filter == if self.kind == Kind::Whoosh { 1 } else { 2 })
            && (query.is_empty() || self.name.to_lowercase().contains(query))
    }
}

pub(super) fn list(root: &Path) -> io::Result<Vec<Entry>> {
    let mut rows = Vec::new();
    for kind in [Kind::Whoosh, Kind::Impact] {
        let dir = root.join(kind.label());
        let files = match fs::read_dir(&dir) {
            Ok(f) => f,
            Err(e) if e.kind() == io::ErrorKind::NotFound => continue,
            Err(e) => return Err(e),
        };
        for f in files {
            let f = f?;
            let path = f.path();
            if !path.extension().is_some_and(|ext| ext.eq_ignore_ascii_case("wav"))
                || !f.file_type()?.is_file() { continue; }
            let Ok(meta) = f.metadata() else { continue };
            if meta.len() <= 44 { continue; }
            rows.push(Entry {
                path, kind, name: f.file_name().to_string_lossy().into_owned(),
                modified: meta.modified().unwrap_or(SystemTime::UNIX_EPOCH),
            });
        }
    }
    rows.sort_unstable_by(|a,b| b.modified.cmp(&a.modified).then_with(|| b.name.cmp(&a.name)));
    Ok(rows)
}

// The quick renderer writes a fixed 44-byte header followed by stereo f32 samples.
// Reject truncated files and unrelated WAV layouts before reading them as samples.
pub(super) fn audio(path: &Path) -> Result<Vec<u8>, String> {
    const LIMIT: u64 = 16 * 1024 * 1024;
    let file = fs::File::open(path).map_err(|e| e.to_string())?;
    let mut b = Vec::new();
    file.take(LIMIT + 1).read_to_end(&mut b).map_err(|e| e.to_string())?;
    if b.len() <= 44 || b.len() > LIMIT as usize || (b.len()-44)%8 != 0 ||
        &b[..4] != b"RIFF" || &b[8..16] != b"WAVEfmt " || &b[20..24] != [3,0,2,0] ||
        b[24..28] != 48000u32.to_le_bytes() || b[32..36] != [8,0,32,0] ||
        &b[36..40] != b"data" || b[40..44] != ((b.len()-44) as u32).to_le_bytes() {
        return Err("文件不完整或不是生成库的 48 kHz 立体声浮点 WAV".into());
    }
    Ok(b)
}

fn prefix(origin: &Path, kind: Kind) -> String {
    let stem = origin.file_stem().unwrap_or_default().to_string_lossy();
    // Reserve room for the tag, sequence and extension within a Windows component.
    let mut units = 0;
    let name: String = stem.chars().take_while(|c| {
        units += c.len_utf16();
        units <= 215
    }).collect();
    format!("{}_OKWHOOSH_{}_", if name.is_empty() { "Audio" } else { &name }, kind.label())
}

#[cfg(test)]
fn save(root: &Path, origin: &Path, kind: Kind, bus: &Path) -> Result<PathBuf, String> {
    collect(root, origin, kind, None, || audio(bus))
}

pub(super) fn collect(root: &Path, origin: &Path, kind: Kind, cached: Option<&Path>,
    render: impl FnOnce() -> Result<Vec<u8>, String>) -> Result<PathBuf, String> {
    // Never substitute the full mix for a missing isolated bus.
    let audio = match cached.and_then(|p| audio(p).ok()) {
        Some(bytes) => bytes,
        None => render()?,
    };
    let dir = root.join(kind.label());
    let prefix = prefix(origin, kind);
    let key = prefix.to_lowercase();
    fs::create_dir_all(&dir).map_err(|e| e.to_string())?;
    // Use the greatest existing suffix, including after restart or deletion of a middle take.
    let mut last = 0u64;
    for item in fs::read_dir(&dir).map_err(|e| e.to_string())? {
        let name = item.map_err(|e| e.to_string())?.file_name().to_string_lossy().to_lowercase();
        if let Some(n) = name.strip_prefix(&key).and_then(|s| s.strip_suffix(".wav"))
            .and_then(|s| s.parse::<u64>().ok()) {
            last = last.max(n);
        }
    }
    loop {
        last = last.checked_add(1).ok_or("序列号已用尽")?;
        let path = dir.join(format!("{prefix}{last:03}.wav"));
        // Two windows may have chosen the same next number. Never replace another take.
        let mut out = match fs::File::create_new(&path) {
            Ok(f) => f,
            Err(e) if e.kind() == io::ErrorKind::AlreadyExists => continue,
            Err(e) => return Err(e.to_string()),
        };
        let result = out.write_all(&audio).and_then(|_| out.sync_all());
        drop(out);
        if let Err(e) = result {
            let _ = fs::remove_file(&path);
            return Err(e.to_string());
        }
        if !matches!(self::audio(&path), Ok(actual) if actual == audio) {
            let _ = fs::remove_file(&path);
            return Err(format!("写入后校验失败 · {}", path.display()));
        }
        return Ok(path);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use Kind::{Impact, Whoosh};

    #[test]
    fn banks_follow_database_location_and_do_not_overlap() {
        let parent = std::env::temp_dir().join("素材库 01");
        let first = library_root(&parent.join("library.db")).unwrap();
        assert_eq!(first, parent.join("OKWhoosh"));
        let other = library_root(&parent.join("火焰.db")).unwrap();
        assert_ne!(other, first);
        assert_eq!(other, parent.join("火焰.db.OKWhoosh"));
        assert_ne!(first, library_root(&parent.join("B/library.db")).unwrap());
        assert!(library_root(Path::new("library.db")).is_err());
    }

    #[test]
    fn seek_is_frame_aligned_and_bounded() {
        assert_eq!(seek_frame(0, 10000), 0);
        assert_eq!(seek_frame(48000, -1), 0);
        assert_eq!(seek_frame(48000, 2500), 12000);
        assert_eq!(seek_frame(48001, 5000), 24000);
        assert_eq!(seek_frame(48000, 10000), 47999);
        assert_eq!(seek_frame(48000, 15000), 47999);
    }

    #[test]
    fn only_save_the_audible_locked_bus() {
        assert_eq!(Whoosh.bus(100,50), Some("01_SoloWhoosh.wav"));
        assert_eq!(Impact.bus(100,50), Some("01_SoloImpact.wav"));
        assert_eq!(Whoosh.bus(0,50), None);
        assert_eq!(Impact.bus(100,0), None);
        assert_eq!(Whoosh.bus(100,0), Some("01_Mix.wav"));
        assert_eq!(Impact.bus(0,50), Some("01_Mix.wav"));
    }

    #[test]
    fn collect_by_source_and_kind_never_overwrite_previous_takes() {
        let dir = std::env::temp_dir().join(format!("oksv-collect-{}-{}",
            std::process::id(), SystemTime::now().duration_since(SystemTime::UNIX_EPOCH).unwrap().as_nanos()));
        fs::create_dir(&dir).unwrap();
        let original = dir.join("火焰.02.wav");
        let rendered = dir.join("01_SoloWhoosh.wav");
        let mut bytes = b"RIFF".to_vec();
        bytes.extend(44u32.to_le_bytes());
        bytes.extend(b"WAVEfmt ");
        for v in [16u32, 0x20003, 48000, 384000, 0x200008, 0x61746164, 8] {
            bytes.extend(v.to_le_bytes());
        }
        bytes.extend(0.5f32.to_le_bytes());
        bytes.extend((-0.5f32).to_le_bytes());
        fs::write(&original, b"source").unwrap();
        fs::write(&rendered, &bytes).unwrap();
        let first = save(&dir, &original, Whoosh, &rendered).unwrap();
        assert!(first.ends_with("Whoosh/火焰.02_OKWHOOSH_Whoosh_001.wav"));
        let hit = save(&dir, &original, Impact, &rendered).unwrap();
        assert!(hit.ends_with("Impact/火焰.02_OKWHOOSH_Impact_001.wav"));
        let later = first.with_file_name("火焰.02_OKWHOOSH_Whoosh_009.wav");
        fs::write(&later, &bytes).unwrap();
        bytes[46] = 64;
        fs::write(&rendered, &bytes).unwrap();
        let mut names = std::thread::scope(|s| {
            let save_one = || save(&dir, &original, Whoosh, &rendered).unwrap();
            (0..4).map(|_| s.spawn(save_one)).collect::<Vec<_>>()
                .into_iter().map(|j| j.join().unwrap()).collect::<Vec<_>>()
        });
        names.sort();
        for (n, p) in names.iter().enumerate() {
            assert!(p.ends_with(format!("Whoosh/火焰.02_OKWHOOSH_Whoosh_{:03}.wav", n + 10)));
            assert_eq!(fs::read(p).unwrap(), bytes);
        }
        assert_ne!(fs::read(&first).unwrap(), bytes);
        assert_eq!(fs::read(&original).unwrap(), b"source");
        let rows = list(&dir).unwrap();
        assert_eq!(rows.iter().filter(|r| r.matches(1, "火焰.02")).count(), 6);
        assert_eq!(rows.iter().filter(|r| r.matches(2, "impact_001")).count(), 1);
        assert_eq!(rows.iter().filter(|r| r.matches(0, "whoosh_01")).count(), 4);
        fs::write(&rendered, &bytes[..49]).unwrap();
        assert!(save(&dir, &original, Whoosh, &rendered).is_err());
        assert_eq!(list(&dir).unwrap().len(), 7);
        // Damaged or missing preview: recover once, without saving a mixed bus.
        let recovered = collect(&dir, &original, Whoosh, Some(&rendered), || Ok(bytes.clone())).unwrap();
        assert_eq!(audio(&recovered).unwrap(), bytes);
        assert!(recovered.ends_with("Whoosh/火焰.02_OKWHOOSH_Whoosh_014.wav"));
        let exact = collect(&dir, &original, Whoosh, Some(&recovered), || panic!("unexpected render")).unwrap();
        assert_eq!(audio(&exact).unwrap(), bytes);
        assert!(collect(&dir, &original, Whoosh, Some(&dir.join("missing.wav")), || Err("render".into())).is_err());
        assert!(collect(&original, &original, Whoosh, Some(&exact), || unreachable!()).is_err());
        assert_eq!(list(&dir).unwrap().len(), 9);
        fs::remove_dir_all(&dir).unwrap();
    }
}
