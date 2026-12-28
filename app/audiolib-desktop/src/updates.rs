// app/audiolib-desktop/src/updates.rs
//! Background release discovery and a consented, drained desktop update handoff.
use crate::{AppWindow, controller::Controller};
use anyhow::{Context, Result};
use audiolib_update::{PreparedUpdate, Product, ReleaseUpdate, UpdateClient};
use slint::ComponentHandle;
use std::sync::{
    Arc, Mutex, OnceLock,
    atomic::{AtomicBool, Ordering},
};

type ServerUpgradeHook = Arc<dyn Fn(String) + Send + Sync>;

fn server_upgrade_hook() -> &'static Mutex<Option<ServerUpgradeHook>> {
    static HOOK: OnceLock<Mutex<Option<ServerUpgradeHook>>> = OnceLock::new();
    HOOK.get_or_init(Default::default)
}

/// Open the existing update dialog with a server-prompted message and run a check
/// (never auto-installs). No-op when updates were not installed for this process.
pub(crate) fn offer_client_upgrade_check(message: impl Into<String>) {
    let message = message.into();
    if let Some(hook) = server_upgrade_hook()
        .lock()
        .unwrap_or_else(|poisoned| poisoned.into_inner())
        .clone()
    {
        hook(message);
    }
}

#[derive(Default)]
struct State {
    busy: bool,
    release: Option<ReleaseUpdate>,
    prepared: Option<PreparedUpdate>,
    consent: bool,
    rollback: bool,
}

/// Retains downloaded files until the existing Metadata/scan close barrier succeeds.
pub struct DesktopUpdates {
    state: Arc<Mutex<State>>,
    stopped: Arc<AtomicBool>,
}

impl DesktopUpdates {
    /// Bind manual actions and check once per ordinary startup without blocking Slint.
    pub fn install(
        ui: &AppWindow,
        controller: Arc<Controller>,
        arguments: &[String],
    ) -> Option<Self> {
        ui.set_app_version(env!("CARGO_PKG_VERSION").into());
        ui.set_update_supported(!cfg!(target_os = "macos"));
        if cfg!(target_os = "macos") {
            ui.set_update_enabled(false);
            ui.set_update_message(
                text(
                    ui,
                    "Download a new Mac client from GitHub Releases, then close the app and replace it.",
                    "请从 GitHub Releases 下载新版 Mac 客户端，关闭应用后替换。",
                )
                .into(),
            );
            return None;
        }
        let executable = match std::env::current_exe() {
            Ok(path) => path,
            Err(error) => {
                tracing::warn!(%error, "Locate application for release check");
                ui.set_update_enabled(false);
                ui.set_update_message(format!("Update configuration / 更新配置: {error}").into());
                return None;
            }
        };
        let directory = executable.parent()?.to_path_buf();
        let client = match UpdateClient::for_install(
            Product::Desktop,
            env!("CARGO_PKG_VERSION"),
            &directory,
        ) {
            Ok(client) => Arc::new(client),
            Err(error) => {
                tracing::warn!(%error, "Configure release check");
                ui.set_update_enabled(false);
                ui.set_update_message(format!("Update configuration / 更新配置: {error}").into());
                return None;
            }
        };
        if !apply_update_policy(
            ui,
            &client,
            std::env::var("AUDIOLIB_UPDATE_DISABLE").as_deref() == Ok("1"),
        ) {
            // Leave startup and manual check/install callbacks unbound for local
            // development builds, including direct EXE launches without a launcher.
            return None;
        }
        if arguments.iter().any(|arg| {
            arg == "--smoke-ui" || arg == "--headless-smoke" || arg.starts_with("--gui-search-")
        }) {
            return None;
        }
        let prefs = directory.clone();
        ui.set_up_start(!prefs.join("disable-startup-check.txt").exists());
        ui.set_up_notify(!prefs.join("disable-update-prompt.txt").exists());
        ui.set_up_auto(prefs.join("prefetch-update.txt").exists());
        ui.set_up_backup(!prefs.join("disable-version-backup.txt").exists());
        let handle=ui.as_weak();
        ui.on_update_option(move |key, value| {
            let Some(ui)=handle.upgrade() else{return};
            if key==5 {
                #[cfg(windows)]
                if std::process::Command::new("explorer.exe").arg("https://github.com/annwangahg-hub/OKSoundVault/releases").spawn().is_err(){ui.set_update_message("无法打开发布页".into())}
                return;
            }
            let file=prefs.join(match key {1=>"disable-startup-check.txt",2=>"disable-update-prompt.txt",3=>"prefetch-update.txt",_=>"disable-version-backup.txt"});
            let create=if key==3{value}else{!value};
            let result=if create {
                std::fs::File::create_new(&file).map(|_|()).or_else(|e|if e.kind()==std::io::ErrorKind::AlreadyExists{Ok(())}else{Err(e)})
            }else{std::fs::remove_file(&file).or_else(|e|if e.kind()==std::io::ErrorKind::NotFound{Ok(())}else{Err(e)})};
            let actual=if key==3{file.exists()}else{!file.exists()};
            match key{1=>ui.set_up_start(actual),2=>ui.set_up_notify(actual),3=>ui.set_up_auto(actual),_=>ui.set_up_backup(actual)}
            if let Err(e)=result{ui.set_update_message(format!("设置未保存 · {e}").into());}
        });
        let state = Arc::new(Mutex::new(State::default()));
        let stopped = Arc::new(AtomicBool::new(false));
        let weak = ui.as_weak();
        let check_client = client.clone();
        let check_state = state.clone();
        let check_stopped = stopped.clone();
        ui.on_update_check_requested(move || {
            #[cfg(windows)] crate::reaper_dock::sync();
            if let Some(ui) = weak.upgrade() {
                ui.set_update_visible(true);
                check(
                    &ui,
                    check_client.clone(),
                    check_state.clone(),
                    check_stopped.clone(),
                );
            }
        });
        let rollback_ui=ui.as_weak();
        let previous_client=client.clone();
        let previous_state=state.clone();
        let previous_stop=stopped.clone();
        ui.on_previous_requested(move ||{
            if let Some(ui)=rollback_ui.upgrade(){
                check_mode(&ui,previous_client.clone(),previous_state.clone(),previous_stop.clone(),true);
            }
        });
        let prompt_ui = ui.as_weak();
        let prompt_client = client.clone();
        let prompt_state = state.clone();
        let prompt_stopped = stopped.clone();
        *server_upgrade_hook()
            .lock()
            .unwrap_or_else(|poisoned| poisoned.into_inner()) =
            Some(Arc::new(move |message: String| {
                let Some(ui) = prompt_ui.upgrade() else {
                    return;
                };
                if ui.get_closing() {
                    return;
                }
                ui.set_update_visible(true);
                ui.set_update_message(message.into());
                check(
                    &ui,
                    prompt_client.clone(),
                    prompt_state.clone(),
                    prompt_stopped.clone(),
                );
            }));

        let weak = ui.as_weak();
        let install_state = state.clone();
        let install_stopped = stopped.clone();
        let startup_client = client.clone();
        let startup_enabled = !directory.join("disable-startup-check.txt").exists();
        ui.on_update_install_requested(move || {
            let Some(ui) = weak.upgrade() else { return };
            if ui.get_closing() || ui.get_library_busy() {
                return;
            }
            let automatic=ui.get_up_prefetching();
            let keep_backup=ui.get_up_backup();
            let (release, rollback) = {
                let mut state = install_state.lock().unwrap();
                if state.busy {
                    return;
                }
                if state.prepared.is_some() {
                    if automatic{return}
                    state.consent=true;
                    drop(state);
                    ui.set_update_visible(false);
                    controller.request_close(&ui);
                    return;
                }
                let Some(release) = state.release.clone() else {
                    return;
                };
                state.busy = true;
                (release,state.rollback)
            };
            ui.set_update_busy(true);
            ui.set_update_message(
                text(
                    &ui,
                    "Downloading and verifying the update…",
                    "正在下载并校验更新…",
                )
                .into(),
            );
            let client = client.clone();
            let state = install_state.clone();
            let stopped = install_stopped.clone();
            let directory = directory.clone();
            let weak = ui.as_weak();
            let controller = controller.clone();
            std::thread::spawn(move || {
                let result = (|| -> Result<PreparedUpdate> {
                    let prepared=if rollback{client.restore_desktop(&release,&directory)?}else{client.prepare(&release,&directory)?};
                    if keep_backup { backup_program(&directory)?; }
                    Ok(prepared)
                })();
                if stopped.load(Ordering::Acquire) {
                    return;
                }
                let message = match result {
                    Ok(prepared) => {
                        let mut shared=state.lock().unwrap();
                        shared.prepared=Some(prepared);
                        shared.consent=!automatic;
                        None
                    }
                    Err(error) => Some(error.to_string()),
                };
                state.lock().unwrap().busy = false;
                let _ = weak.upgrade_in_event_loop(move |ui| {
                    if stopped.load(Ordering::Acquire) {
                        return;
                    }
                    ui.set_update_busy(false);
                    if automatic && message.is_none(){
                        ui.set_up_ready(true);
                        ui.set_update_message("已下载并校验。点击安装后重启，退出程序会清除预下载包。".into());
                        return;
                    }
                    if let Some(error) = message {
                        ui.set_update_message(
                            format!(
                                "{}: {error}",
                                text(
                                    &ui,
                                    "Update failed; retry when ready",
                                    "更新失败，可稍后重试"
                                )
                            )
                            .into(),
                        );
                    } else {
                        ui.set_update_message(
                            text(
                                &ui,
                                "Verified. Saving changes before restarting…",
                                "校验完成，正在保存更改并重启…",
                            )
                            .into(),
                        );
                        ui.set_update_visible(false);
                        controller.request_close(&ui);
                    }
                });
            });
        });
        if startup_enabled {
            check(ui, startup_client, state.clone(), stopped.clone());
        }
        Some(Self { state, stopped })
    }

    /// Called only after the normal event-loop exit, shutdown and audio teardown.
    pub fn deploy_after_shutdown(self) -> Result<()> {
        self.stopped.store(true, Ordering::Release);
        let mut state=self.state.lock().unwrap();
        if !state.consent{return Ok(())}
        if let Some(prepared) = state.prepared.take() {
            prepared
                .deploy_and_restart(&std::env::args_os().skip(1).collect::<Vec<_>>())
                .context("Deploy verified application update")?;
        }
        Ok(())
    }
}

impl Drop for DesktopUpdates {
    fn drop(&mut self) {
        self.stopped.store(true, Ordering::Release);
        *server_upgrade_hook()
            .lock()
            .unwrap_or_else(|poisoned| poisoned.into_inner()) = None;
    }
}

fn text<'a>(ui: &AppWindow, english: &'a str, chinese: &'a str) -> &'a str {
    if ui.get_chinese() { chinese } else { english }
}

/// Show the full installed identity before applying local update restrictions.
fn apply_update_policy(ui: &AppWindow, client: &UpdateClient, environment_disabled: bool) -> bool {
    ui.set_app_version(client.current_version().into());
    let development = client.is_development();
    ui.set_update_enabled(!development && !environment_disabled);
    if development {
        ui.set_update_message(
            text(
                ui,
                "Local development build. Install newer test builds manually; published releases will not replace this build.",
                "本地开发测试版，请手动安装新的测试构建；已发布版本不会覆盖此构建。",
            )
            .into(),
        );
    } else if environment_disabled {
        ui.set_update_message(
            text(
                ui,
                "Update checks are disabled for this installation.",
                "此安装已关闭更新检查。",
            )
            .into(),
        );
    }
    !development && !environment_disabled
}

fn backup_program(dir:&std::path::Path)->Result<()> {
    let mut files:Vec<String>=serde_json::from_str(include_str!("../../../tools/portable-files.json"))?;
    files.extend(["OKSoundVault.exe","AudioLibCli.exe","Start-OKSoundVault.cmd","update-version.txt"].map(String::from));
    let backup=dir.join(format!("OKSoundVault-backup-{}-{}",env!("CARGO_PKG_VERSION"),std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH)?.as_millis()));
    std::fs::create_dir(&backup)?;
    for name in files{
        let src=dir.join(&name);
        if src.is_file() && src.canonicalize()?.starts_with(dir.canonicalize()?) {
            let dest=backup.join(name);
            std::fs::create_dir_all(dest.parent().unwrap())?;
            std::fs::copy(src,dest)?;
        }
    }
    Ok(())
}

fn check(ui:&AppWindow,client:Arc<UpdateClient>,state:Arc<Mutex<State>>,stopped:Arc<AtomicBool>){
    check_mode(ui,client,state,stopped,false);
}

fn check_mode(
    ui: &AppWindow,
    client: Arc<UpdateClient>,
    state: Arc<Mutex<State>>,
    stopped: Arc<AtomicBool>,
    rollback: bool,
) {
    {
        let mut state = state.lock().unwrap();
        if state.busy || state.prepared.is_some() {
            return;
        }
        state.busy = true;
        state.release = None;
    }
    ui.set_update_busy(true);
    ui.set_update_available(false);
    ui.set_update_message(text(ui, "Checking GitHub Releases…", "正在检查 GitHub Release…").into());
    let weak = ui.as_weak();
    std::thread::spawn(move || {
        let result = if rollback{client.previous_desktop()}else{client.check()};
        if stopped.load(Ordering::Acquire) {
            return;
        }
        let mut shared = state.lock().unwrap();
        shared.busy = false;
        let message = match result {
            Ok(release) => {
                shared.rollback=rollback;
                shared.release = release.clone();
                Ok(release)
            }
            Err(error) => Err(error.to_string()),
        };
        drop(shared);
        let _ = weak.upgrade_in_event_loop(move |ui| {
            if stopped.load(Ordering::Acquire) {
                return;
            }
            ui.set_update_busy(false);
            match message {
                Ok(Some(release)) => {
                    ui.set_up_rollback(rollback);
                    ui.set_update_version(release.tag.into());
                    ui.set_update_available(true);
                    ui.set_update_message(
                        if rollback{"将从 GitHub 下载上一发行版。确认版本后点击回退并重启。".into()}else{text(&ui, "A new version is available.", "发现新版本。").into()},
                    );
                    if rollback||ui.get_up_notify(){ui.set_update_visible(true);}
                    if !rollback && ui.get_up_auto(){
                        ui.set_up_prefetching(true);
                        ui.invoke_update_install_requested();
                        ui.set_up_prefetching(false);
                    }
                }
                Ok(None) if rollback=>ui.set_update_message("未找到可回退的历史版本".into()),
                Ok(None) => ui.set_update_message(
                    text(&ui, "You are up to date.", "当前已是最新版本。").into(),
                ),
                Err(error) => {
                    tracing::warn!(%error, "Startup release check failed");
                    ui.set_update_message(
                        format!(
                            "{}: {error}",
                            text(&ui, "Unable to check updates", "暂时无法检查更新")
                        )
                        .into(),
                    );
                }
            }
        });
    });
}

#[cfg(test)]
mod tests {
    use super::*;
    use audiolib_update::Channel;

    #[test]
    fn development_identity_blocks_desktop_updates_without_a_launcher_environment() {
        i_slint_backend_testing::init_no_event_loop();
        for chinese in [false, true] {
            for version in ["0.8.6-0", "0.8.6-0+local.0123456789ab"] {
                let ui = AppWindow::new().unwrap();
                ui.set_chinese(chinese);
                let client = UpdateClient::new(Product::Desktop, Channel::Beta, version).unwrap();
                assert!(!apply_update_policy(&ui, &client, false));
                assert_eq!(ui.get_app_version(), version);
                assert!(!ui.get_update_enabled());
                assert!(!ui.get_update_message().is_empty());
            }
        }
    }

    #[test]
    fn published_desktop_versions_keep_the_normal_update_policy_and_identity() {
        i_slint_backend_testing::init_no_event_loop();
        for version in ["0.8.6", "0.8.7-beta.1", "0.8.7-rc.1"] {
            for environment_disabled in [false, true] {
                let ui = AppWindow::new().unwrap();
                let client = UpdateClient::new(Product::Desktop, Channel::Beta, version).unwrap();
                assert_eq!(
                    apply_update_policy(&ui, &client, environment_disabled),
                    !environment_disabled
                );
                assert_eq!(ui.get_app_version(), version);
                assert_eq!(ui.get_update_enabled(), !environment_disabled);
            }
        }
    }
}
