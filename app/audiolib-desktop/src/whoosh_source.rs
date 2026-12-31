// The selected row and the published waveform can advance on different ticks.
// Use the file and exact region together. A row number alone can repeat across libraries.
use std::path::PathBuf;

#[derive(Clone, Debug, PartialEq)]
pub(super) struct View {
    pub library: u64,
    pub provider: u64,
    pub row: Option<(i64, PathBuf)>,
    pub clip: Option<(String, f64, f64)>,
}

#[derive(Debug, PartialEq)]
pub(super) enum Change {
    None,
    Selection,
    Library,
}

impl View {
    pub fn change(&self, now: &Self, from_pool: bool, both_locked: bool) -> Change {
        if (self.library, self.provider) != (now.library, now.provider) {
            return Change::Library;
        }
        // A filtered roll is independent of the selected region finishing its load.
        // A different row still starts a new selection when the user goes browsing.
        if !both_locked && (self.row != now.row || (!from_pool && self.clip != now.clip)) {
            return Change::Selection;
        }
        Change::None
    }

    pub fn selected(&self) -> Option<(PathBuf, i64, f64, f64)> {
        let (id, path) = self.row.as_ref()?;
        let (_, start, end) = self.clip.as_ref()?;
        Some((path.clone(), *id, *start, end.min(*start + 30.)))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn first() -> View {
        View {library: 2, provider: 7, row: Some((8, "A/fire.wav".into())),
              clip: Some(("v1".into(), 0., 50.))}
    }
    #[test]
    fn same_name_different_path_and_reused_ids() {
        let a = first();
        let mut b = a.clone();
        b.row = Some((8, "B/fire.wav".into()));
        assert_eq!(a.change(&b, false, false), Change::Selection);
        assert_eq!(a.change(&b, true, false), Change::Selection);
        assert_eq!(a.change(&b, false, true), Change::None);
        b.library += 1;
        assert_eq!(a.change(&b, true, true), Change::Library);
        b = a.clone();
        b.provider += 1;
        assert_eq!(a.change(&b, false, true), Change::Library);
    }
    #[test]
    fn replaced_region_or_inflight_wave_cannot_reuse_selected_take() {
        let a = first();
        assert_eq!(a.change(&a, false, false), Change::None);
        assert_eq!(a.selected().unwrap().3, 30.);
        for clip in [None, Some(("v2".into(),0.,50.)), Some(("v1".into(),1.,10.))] {
            let b = View {clip, ..a.clone()};
            assert_eq!(a.change(&b, false, false), Change::Selection);
            assert_eq!(a.change(&b, true, false), Change::None);
            assert_eq!(b.selected().is_none(), b.clip.is_none());
        }
    }
}
