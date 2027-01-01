// The generated library has its own playback and background work. It may be
// browsed without replacing the selected asset, the active take or its stems.
use super::*;

pub(super) fn save(ui: &AppWindow, database: PathBuf, kind: bank::Kind, origin: PathBuf, bus: &'static str,
                   preview: Option<Arc<tempfile::TempDir>>, job: Snapshot, saving: Arc<AtomicBool>) {
    let weak = ui.as_weak();
    std::thread::spawn(move || {
        let result = (|| -> Result<PathBuf, String> {
            let dir = bank::library_root(&database)?;
            let cached = preview.as_ref().map(|d| d.path().join(bus));
            bank::collect(&dir, &origin, kind, cached.as_deref(), || {
                if job.0 == 0 { return Err("无法读取锁定的声部".into()); }
                let tmp = tempfile::tempdir().map_err(|e| e.to_string())?;
                if job.render(tmp.path()) != 1 { return Err("无法渲染锁定的声部".into()); }
                bank::audio(&tmp.path().join(bus)).map_err(|e| format!("{bus} · {e}"))
            })
        })();
        // A change of selection must not cancel a lock the user already made.
        post(weak, move |ui| {
            let active = saving.swap(false, Ordering::AcqRel);
            let message = match result {
                Ok(path) => {
                    if active {
                        match kind {
                            bank::Kind::Whoosh => ui.set_pass_lock_wind(true),
                            bank::Kind::Impact => ui.set_pass_lock_hit(true),
                        }
                    }
                    ui.set_pass_query("".into());
                    ui.set_pass_kind(0);
                    if ui.get_pass_bank() { ui.invoke_who_action(33, 1, 0); }
                    format!("已存入生成库 · {}", path.display())
                }
                Err(e) => format!("{} 未保存，请再次点击锁定重试 · {e}", kind.label()),
            };
            if ui.get_who_visible() && ui.get_who_simple() { info(&ui, message); }
            else { ui.set_status(message.into()); }
        });
    });
}

// A receiver belongs to one filtered viewport. Discarding it also cancels
// in-flight decoding, so a late result cannot update a different asset.
struct WaveTask {
    cancel: Arc<AtomicBool>,
    results: Receiver<(usize, Option<audiolib_core::ListWaveform>)>,
}

impl Drop for WaveTask {
    fn drop(&mut self) {
        self.cancel.store(true, Ordering::Release);
    }
}

#[derive(Default)]
pub(super) struct Browser {
    waves: Option<WaveTask>,
    visible: (usize, usize),
    loaded: std::ops::Range<usize>,
    seek: i32,
    pub open: bool,
    database: PathBuf,
    files: Vec<bank::Entry>,
    rows: Vec<usize>,
    loading: Option<Receiver<Result<Vec<bank::Entry>, String>>>,
    listening: Option<Receiver<Result<Done, String>>>,
    playing: Option<(Arc<tempfile::TempDir>, Instant, f32, u64)>,
    confirm: Option<(usize, f32, i32)>,
}

impl Browser {
    fn stop(&mut self, ui: &AppWindow) {
        self.listening = None;
        if let Some((dir, _, _, ticket)) = self.playing.take() {
            if MIX_JOB.load(Ordering::SeqCst) == ticket { play_mix(None); }
            drop(dir);
        }
        ui.set_pass_playing(-1);
        ui.set_pass_progress(-1.);
    }

    pub fn clear(&mut self, ui: &AppWindow) {
        self.stop(ui);
        *self = Self::default();
        ui.set_pass_saved(Default::default());
        ui.set_who_running(false);
        info(ui, "已返回 Whoosh");
    }

    fn request_waves(&mut self, ui: &AppWindow) {
        let (first, count) = self.visible;
        let count = if count == 0 { 8 } else { count.min(64) };
        let first = if first < self.rows.len() { first } else { 0 };
        let end = (first + count).min(self.rows.len());
        if self.loading.is_some() || (self.loaded.start <= first && end <= self.loaded.end) { return; }

        // Match the main library: keep one extra screen on either side, and
        // decode the visible items first. Do not retain images for the entire bank.
        self.waves = None;
        let model = ui.get_pass_saved();
        let next = first.saturating_sub(count)..(end + count).min(self.rows.len());
        for i in self.loaded.clone().filter(|i| !next.contains(i)) {
            if let Some(mut row) = model.row_data(i) {
                row.wave = slint::Image::default();
                row.wave_state = 0;
                model.set_row_data(i, row);
            }
        }
        let work: Vec<_> = (first..next.end).chain((next.start..first).rev())
            .filter(|&i| model.row_data(i).is_some_and(|row| row.wave_state == 0))
            .map(|i| (i, self.files[self.rows[i]].path.clone()))
            .collect();
        self.loaded = next;
        if work.is_empty() { return; }
        let cancel = Arc::new(AtomicBool::new(false));
        let (tx, results) = mpsc::channel();
        self.waves = Some(WaveTask { cancel: cancel.clone(), results });
        std::thread::spawn(move || {
            for (i, path) in work {
                if cancel.load(Ordering::Acquire) { break; }
                let wave = audiolib_audio::list_waveform_with_cancel(&path, &cancel).ok();
                if tx.send((i, wave)).is_err() { break; }
            }
        });
    }

    fn poll_waves(&mut self, ui: &AppWindow) {
        let Some(task) = &self.waves else { return };
        let model = ui.get_pass_saved();
        let scale = ui.window().scale_factor();
        loop {
            match task.results.try_recv() {
                Ok((i, data)) => {
                    let Some(mut row) = model.row_data(i) else { continue };
                    let image = data.as_ref().and_then(|w| crate::list_waveforms::render_list_waveform(w, scale));
                    row.wave_state = if image.is_some() { 1 } else if data.is_some() { 2 } else { 3 };
                    row.wave = image.map(slint::Image::from_rgba8).unwrap_or_default();
                    model.set_row_data(i, row);
                }
                Err(mpsc::TryRecvError::Empty) => break,
                Err(mpsc::TryRecvError::Disconnected) => { self.waves = None; break; }
            }
        }
    }

    fn filter(&mut self, ui: &AppWindow) {
        self.waves = None;
        self.loaded = 0..0;
        let query = ui.get_pass_query().trim().to_lowercase();
        let kind = ui.get_pass_kind();
        self.rows = self.files.iter().enumerate()
            .filter(|(_, f)| f.matches(kind, &query)).map(|(i, _)| i).collect();
        let items = self.rows.iter().map(|&i| {
            let f = &self.files[i];
            crate::WhoSaved { name: f.name.as_str().into(), kind: f.kind.label().into(), ..Default::default() }
        }).collect::<Vec<_>>();
        ui.set_pass_saved(slint::ModelRc::new(slint::VecModel::from(items)));
        self.request_waves(ui);
    }

    fn poll(&mut self, ui: &AppWindow) {
        if let Some(rx) = &self.loading {
            let result = match rx.try_recv() {
                Ok(r) => r,
                Err(mpsc::TryRecvError::Empty) => return,
                Err(_) => Err("读取生成库的任务已停止".into()),
            };
            self.loading = None;
            match result {
                Ok(files) => {
                    self.files = files;
                    self.filter(ui);
                    info(ui, "单击波形从该处试听，单击文件名播放或停止。拖动文件名或波形可将完整 WAV 放入 REAPER");
                }
                Err(e) => info(ui, format!("无法读取生成库 · {e}")),
            }
        }
        self.poll_waves(ui);
        if let Some(rx) = &self.listening {
            let result = match rx.try_recv() {
                Ok(r) => r,
                Err(mpsc::TryRecvError::Empty) => return,
                Err(_) => Err("试听任务已停止".into()),
            };
            self.listening = None;
            let row = ui.get_pass_playing() as usize;
            ui.set_pass_playing(-1);
            match result {
                Ok(Done::Heard(tmp, _, lufs, secs, ticket, volume, ..)) => {
                    if MIX_JOB.load(Ordering::SeqCst) != ticket || (ui.get_volume()-volume).abs() > 0.001 {
                        info(ui, "音量或素材已改变，请重新试听");
                    } else if let Some(l) = lufs.filter(|l| *l > -9. && self.confirm != Some((row, volume, self.seek))) {
                        self.confirm = Some((row, volume, self.seek));
                        info(ui, format!("预计 {l:.1} LUFS-I，超过 −9。请调低推子，或再次点击试听确认"));
                    } else if play_mix(Some(&tmp.path().join("monitor.wav"))) {
                        self.confirm = None;
                        self.playing = Some((tmp, Instant::now(), secs, ticket));
                        ui.set_pass_playing(row as i32);
                        info(ui, format!("正在试听 · {}", self.files[self.rows[row]].name));
                    } else { info(ui, "播放失败，请检查 Windows 默认设备"); }
                }
                Err(e) => info(ui, format!("无法试听 · {e}")),
                _ => info(ui, "请重新试听"),
            }
        }
        if let Some((_, start, secs, ticket)) = &self.playing {
            let elapsed = start.elapsed().as_secs_f32();
            if elapsed >= *secs || MIX_JOB.load(Ordering::SeqCst) != *ticket {
                self.stop(ui);
                info(ui, "试听结束");
            } else {
                let from = self.seek as f32 / 10000.;
                ui.set_pass_progress(from + (1. - from) * elapsed / *secs);
            }
        }
    }

    pub fn handle(&mut self, c: &Arc<Controller>, ui: &AppWindow, op: i32, x: i32, y: i32) {
        if !ui.get_pass_bank() { return; }
        let provider = c.provider();
        let database = provider.database_path();
        // Never let a stale row play or drag from a previous library.
        if self.open && database != self.database.as_path() {
            self.clear(ui);
            self.handle(c, ui, 33, 1, 0);
            return;
        }
        if op == 32 { return; }
        match op {
            11 => self.poll(ui),
            33 => {
                self.stop(ui);
                self.confirm = None;
                if !self.open || x == 1 {
                    self.open = true;
                    self.database = database.to_owned();
                    let root = bank::library_root(database);
                    self.waves = None;
                    let (tx, rx) = mpsc::channel();
                    self.loading = Some(rx);
                    info(ui, "正在读取生成库…");
                    std::thread::spawn(move || {
                        let _ = tx.send(root.and_then(|dir| bank::list(&dir).map_err(|e| e.to_string())));
                    });
                } else { self.visible.0 = 0; self.filter(ui); }
            }
            34 => match bank::library_root(database).and_then(|dir| std::fs::create_dir_all(&dir).map(|_| dir).map_err(|e| e.to_string())) {
                Ok(dir) => c.open_explorer(dir.to_string_lossy().into_owned(), false),
                Err(e) => info(ui, format!("无法打开生成库 · {e}")),
            }
            40 => {
                if !self.open { return; }
                self.visible = (x.max(0) as usize, y.max(1) as usize);
                self.request_waves(ui);
            }
            35..=37 | 39 => {
                if self.loading.is_some() { return; }
                let Some(&index) = self.rows.get(x as usize) else { return };
                let path = self.files[index].path.clone();
                if matches!(op, 35 | 39) {
                    let same = op == 35 && x == ui.get_pass_playing();
                    self.stop(ui);
                    if same { info(ui, "已停止试听"); }
                    else {
                        let seek = if op == 39 { y.clamp(0, 10000) } else { 0 };
                        self.seek = seek;
                        c.command(AudioCommand::Pause);
                        let ticket = MIX_JOB.fetch_add(1, Ordering::SeqCst).wrapping_add(1);
                        let gain = ui.get_volume().clamp(0., 1.);
                        let (tx, rx) = mpsc::channel();
                        self.listening = Some(rx);
                        ui.set_pass_playing(x);
                        info(ui, "正在准备试听…");
                        std::thread::spawn(move || {
                            let result = tempfile::tempdir().map_err(|e| e.to_string())
                                .and_then(|tmp| monitor_file(&path, Arc::new(tmp), 0., gain, ticket, Some(seek)));
                            let _ = tx.send(result);
                        });
                    }
                } else if !path.is_file() { info(ui, "文件已移动，请刷新生成库"); }
                else if op == 36 { c.open_explorer(path.to_string_lossy().into_owned(), true); }
                else {
                    if let Err(e) = audiolib_windows::drag_files(&[path]) {
                        info(ui, format!("无法拖出 WAV · {e}"));
                    }
                    crate::window_repaint::finish_native_drag(ui.window());
                }
            }
            _ => {}
        }
        ui.set_who_running(self.waves.is_some() || self.playing.is_some() || self.listening.is_some() || self.loading.is_some());
    }
}
