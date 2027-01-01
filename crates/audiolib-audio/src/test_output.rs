//! Explicitly selected, dev-only stereo sink for isolated desktop playback tests.
//! Run the engine callback at 48 kHz in 5 ms blocks, including fade handshakes.
use super::*;

pub(super) struct Clock(Arc<AtomicBool>, Option<JoinHandle<()>>);

impl Clock {
    fn start(realtime: Arc<Realtime>) -> Self {
        let stopped = Arc::new(AtomicBool::new(false));
        let flag = stopped.clone();
        let worker = thread::spawn(move || {
            let mut callback = RenderCallback::new(realtime, 2, 0, 48_000);
            let mut samples = [0.0f32; 480];
            while !flag.load(Ordering::Acquire) {
                callback.render(&mut samples);
                thread::sleep(Duration::from_millis(5));
            }
        });
        Self(stopped, Some(worker))
    }
}

impl Drop for Clock {
    fn drop(&mut self) {
        self.0.store(true, Ordering::Release);
        if let Some(worker) = self.1.take() {
            worker.join().expect("test audio callback");
        }
    }
}

impl Worker {
    pub(super) fn start_test_output(
        &mut self,
        status: &PlaybackStatus,
        path: &std::path::Path,
    ) -> Result<()> {
        let decoder = Decoder::open(path)?;
        let rate = 48_000;
        let monitor = MonitorOutput {
            channels: 2,
            pair: 0,
        };
        let decoder = prepare_audition_decoder(
            decoder,
            rate,
            status.position,
            self.config.source_pair,
            self.config.audition,
            status.playback_range,
            monitor,
        )?;
        let realtime = Arc::new(Realtime {
            ring: Ring::with_output(output_ring_capacity(rate) / 2 * monitor.lanes(), monitor),
            running: AtomicBool::new(false),
            gain: AtomicU32::new(self.config.volume.to_bits()),
            consumed: AtomicU64::new(0),
            underruns: AtomicU64::new(0),
            failed: AtomicBool::new(false),
            active: AtomicBool::new(false),
            callback_latency_nanos: AtomicU64::new(5_000_000),
            source_finished: AtomicBool::new(false),
            transition: SourceTransition::default(),
        });
        let mut output = Output {
            stream: None,
            clock: Some(Clock::start(realtime.clone())),
            #[cfg(test)]
            callback_available: true,
            asio: false,
            realtime,
            decoder,
            sample_rate: rate,
            prefill_frames: output_prefill_frames(rate, 240),
            volume: self.config.volume,
            buffering: Buffering::Off,
            pending: Vec::new(),
            pending_offset: 0,
            eof: false,
            pending_last: false,
            start_position: status.position,
            drain_deadline: None,
        };
        output.start_running()?;
        self.output = Some(output);
        self.needs_recovery = false;
        let position = status.position;
        self.update_transport(|status| {
            status.position = position;
            status.device_sample_rate = rate;
            status.output_channels = 2;
            status.state = PlaybackState::Playing;
            status.error = None;
            status.active_backend = Some(self.config.backend);
            status.active_device_id = self.config.device_id.clone();
            status.actual_buffer_frames = 240;
            status.active_source_pair = Some(self.config.source_pair);
            status.active_output_pair = Some(self.config.output_pair);
            status.active_rate_policy = Some(self.config.rate_policy);
        });
        Ok(())
    }
}

#[test]
fn clocked_output_advances_pcm_and_preserves_pause_resume() {
    let dir = tempfile::tempdir().unwrap();
    let path = dir.path().join("clock.wav");
    crate::tests::write_wav(&path, 48000, 1, 16, 1, &vec![0; 192000], false, false);
    let engine = AudioEngine::new(PlaybackConfig {
        device_id: Some("test:clocked-stereo".into()),
        volume: 0.0,
        ..Default::default()
    })
    .unwrap();
    let handle = engine.handle();
    let send = |command| {
        handle
            .send_and_wait(command, Duration::from_secs(3))
            .unwrap()
    };
    send(AudioCommand::Load(path));
    let start = send(AudioCommand::Play);
    assert_eq!(start.state, PlaybackState::Playing);
    let deadline = std::time::Instant::now() + Duration::from_secs(2);
    while handle.status().position == 0.0 {
        assert!(
            std::time::Instant::now() < deadline,
            "callback did not consume PCM"
        );
        thread::sleep(Duration::from_millis(10));
    }
    let paused = send(AudioCommand::Pause);
    assert_eq!(paused.state, PlaybackState::Paused);
    assert!(paused.position > 0.0);
    let resumed = send(AudioCommand::Play);
    assert_eq!(resumed.play_session_id, paused.play_session_id);
    assert_eq!(resumed.state, PlaybackState::Playing);
    assert_eq!(send(AudioCommand::Stop).state, PlaybackState::Stopped);
}
