use std::{fs, io::Write, path::Path, process::Command};

// The project path is Lua data, never a command or a raw source-code fragment.
fn lua_path(path: &Path) -> Result<String, String> {
    let s = path.to_str().ok_or("REAPER 工程或临时文件路径不是有效的 Unicode")?;
    Ok(format!("\"{}\"", s.replace('\\', "\\\\")
        .replace('"', "\\\"").replace('\n', "\\n").replace('\r', "\\r")))
}

fn script(project: &Path, request: &Path) -> Result<String, String> {
    let target = lua_path(project)?;
    let cleanup = lua_path(request)?;
    Ok(format!("local target = {target}\nos.remove({cleanup})\n{}", include_str!("reaper_project.lua")))
}

fn command(exe: &Path, request: &Path) -> Command {
    let mut cmd = Command::new(exe);
    cmd.arg("-nonewinst").arg(request);
    cmd
}

pub fn launch(exe: &Path, project: &Path, request: &Path) -> Result<(), String> {
    let target = std::path::absolute(project).map_err(|e| e.to_string())?;
    if !target.is_file() || !target.extension().is_some_and(|ext| ext.eq_ignore_ascii_case("rpp")) {
        return Err("未找到导出的 REAPER 工程".into());
    }
    let contents = script(&target, request)?;
    let mut file = fs::File::create_new(request).map_err(|e| format!("无法创建 REAPER 临时脚本，{e}"))?;
    let written = file.write_all(contents.as_bytes());
    drop(file);
    // The forwarding process can exit before the running instance reads the
    // request. Let the script remove itself when loaded, even on a tab switch.
    if let Err(e) = written.and_then(|_| command(exe, request).spawn()) {
        let _ = fs::remove_file(request);
        return Err(format!("无法发送到 REAPER，{e}"));
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::OsStr;

    #[test]
    fn script_is_a_single_argument() {
        let request = Path::new(r"C:\有 空格\OKSoundVault-1.lua");
        let cmd = command(Path::new(r"C:\Program Files\REAPER\reaper.exe"), request);
        assert_eq!(cmd.get_args().collect::<Vec<_>>(), [OsStr::new("-nonewinst"), request.as_os_str()]);
    }

    #[test]
    fn escaped_unicode_paths_are_data() {
        let path = Path::new("C:\\中文 音效\\a\"b\r\n]]\\测试's.RPP");
        assert_eq!(lua_path(path).unwrap(), r#""C:\\中文 音效\\a\"b\r\n]]\\测试's.RPP""#);
    }

    #[test]
    fn failed_request_leaves_the_project_and_removes_only_its_own_script() {
        let dir = std::env::temp_dir().join(format!("oksv-reaper-test-{}", std::process::id()));
        fs::create_dir(&dir).unwrap();
        let project = dir.join("测试 工程.rpp");
        let request = dir.join("request.lua");
        let exe = dir.join("absent.exe");
        assert!(launch(&exe, &project, &request).is_err());
        assert!(!request.exists());
        fs::write(&project, b"original").unwrap();
        assert!(launch(&exe, &project, &request).is_err());
        assert!(!request.exists());
        fs::write(&request, b"other").unwrap();
        assert!(launch(&exe, &project, &request).is_err());
        assert_eq!(fs::read(&request).unwrap(), b"other");
        assert_eq!(fs::read(&project).unwrap(), b"original");
        fs::remove_file(request).unwrap();
        fs::remove_file(project).unwrap();
        fs::remove_dir(dir).unwrap();
    }
}
