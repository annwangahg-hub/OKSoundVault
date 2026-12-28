//! Local keyword history, independent of per-tab navigation and result filters.
use std::{fs, io, path::{Path, PathBuf}};

const LIMIT: usize = 50;

#[derive(Default)]
struct Recent(Vec<String>);

impl Recent {
    fn load(path: &Path) -> io::Result<Self> {
        match fs::read(path) {
            Ok(bytes) => {
                let items: Vec<String> = serde_json::from_slice(&bytes)?;
                let mut history = Self::default();
                for item in items.into_iter().take(LIMIT).rev() {
                    history.push(&item);
                }
                Ok(history)
            }
            Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(Self::default()),
            Err(e) => Err(e),
        }
    }

    fn push(&mut self, query: &str) -> bool {
        let q = query.trim();
        if q.is_empty() || q == "~" || self.0.first().is_some_and(|v| v == q) {
            return false;
        }
        self.0.retain(|v| v != q);
        self.0.insert(0, q.to_owned());
        self.0.truncate(LIMIT);
        true
    }

    fn remove(&mut self, index: i32) -> bool {
        if index == -1 {
            self.0.clear();
        } else if (index as usize) < self.0.len() {
            self.0.remove(index as usize);
        } else {
            return false;
        }
        true
    }

    fn save(&self, path: &Path) -> io::Result<()> {
        if let Some(parent) = path.parent() {
            fs::create_dir_all(parent)?;
        }
        let temp = path.with_extension("json.tmp");
        fs::write(&temp, serde_json::to_vec(&self.0)?)?;
        fs::rename(temp, path)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn recency_modes_and_capacity() {
        let mut h = Recent::default();
        assert!(!h.push(" "));
        assert!(!h.push("~ "));
        for i in 0..55 { h.push(&i.to_string()); }
        assert_eq!(h.0.len(), LIMIT);
        assert_eq!(h.0.last().unwrap(), "5");
        h.push(" 盔甲 ");
        h.push("~ 盔甲");
        h.push("盔甲");
        assert_eq!(&h.0[..3], ["盔甲","~ 盔甲","54"]);
        assert!(!h.push("盔甲"));
        assert!(!h.remove(80));
    }
    #[test]
    fn persists_removal_and_clear() {
        let p = std::env::temp_dir().join(format!("sv-recent-{}.json",std::process::id()));
        let mut h = Recent::default();
        h.push("~ 青铜 剑");
        h.push("cloth \"light\"");
        h.save(&p).unwrap();
        let mut restored = Recent::load(&p).unwrap();
        assert_eq!(restored.0, h.0);
        restored.remove(0);
        restored.save(&p).unwrap();
        assert_eq!(Recent::load(&p).unwrap().0, ["~ 青铜 剑"]);
        restored.remove(-1);
        restored.save(&p).unwrap();
        assert!(Recent::load(&p).unwrap().0.is_empty());
        fs::remove_file(p).unwrap();
    }
}

pub(super) fn bind(ui: &super::AppWindow, path: PathBuf) {
    use slint::{ComponentHandle, ModelRc, SharedString, Timer, TimerMode, VecModel};
    use std::{cell::RefCell, rc::Rc, time::Duration};
    // The native editor keeps byte offsets for undo even after an external
    // replacement. Keep whole field snapshots so removing a UTF-8 chip or
    // recalling history never replays offsets into a different string.
    let undo = RefCell::new((vec![ui.get_search_entry_text()], 0usize));
    ui.on_entry_history(move |value, direction| {
        let mut state = undo.borrow_mut();
        let (values, pos) = &mut *state;
        if values[*pos] != value {
            values.truncate(*pos + 1);
            values.push(value);
            if values.len() > 64 { values.remove(0); }
            *pos = values.len() - 1;
        }
        if direction < 0 { *pos = pos.saturating_sub(1); }
        if direction > 0 { *pos = (*pos + 1).min(values.len() - 1); }
        values[*pos].clone()
    });
    let loaded = Recent::load(&path);
    ui.set_recent_save_error(loaded.is_err());
    let history = Rc::new(RefCell::new(loaded.unwrap_or_default()));
    let weak = ui.as_weak();
    let update = Rc::new(move |h: &Recent, save: bool| {
        if let Some(ui) = weak.upgrade() {
            if save {
                ui.set_recent_save_error(h.save(&path).is_err());
            }
            let rows: Vec<SharedString> = h.0.iter().map(|q| q.as_str().into()).collect();
            ui.set_recent_queries(ModelRc::new(VecModel::from(rows)));
        }
    });
    update(&history.borrow(), false);
    let timer = Rc::new(Timer::default());
    ui.on_recent_remove({
        let (history, update, timer) = (history.clone(), update.clone(), timer.clone());
        move |i| {
            timer.stop();
            let mut h = history.borrow_mut();
            if h.remove(i) { update(&h, true); }
        }
    });
    ui.on_recent_record(move |q, immediate| {
        timer.stop();
        let (history, update) = (history.clone(), update.clone());
        let remember = move || {
            let mut h = history.borrow_mut();
            if h.push(q.as_str()) { update(&h, true); }
        };
        if immediate {
            remember();
        } else {
            // Live searches should not leave an entry for each keystroke.
            timer.start(TimerMode::SingleShot, Duration::from_millis(950), remember);
        }
    });
}
