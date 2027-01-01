param([switch]$TestWorkspace, [switch]$TestDesktop, [switch]$CompileOnly)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
Set-Location (Split-Path $PSScriptRoot)
if ((Get-Content app/audiolib-desktop/Cargo.toml -Raw) -notmatch '(?m)^version = "1\.0\.38"\s*$') { throw 'Wrong version' }
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -version '[17.0,18.0)' -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64'
$env:PATH = "C:\Program Files\LLVM\bin;$env:PATH"
$env:RUSTUP_TOOLCHAIN = 'stable'
rustc +stable --version
clang-cl --version
$work = Join-Path ([IO.Path]::GetTempPath()) ("oksv-"+[guid]::NewGuid())
New-Item -ItemType Directory $work | Out-Null
# Recover the embedded search and CLI reference documents omitted from the git tree.
Expand-Archive OKSoundVault-v1.0.15-source.zip "$work/source"
foreach ($name in 'audio-keyword-search','audiolib-explorer') {
    $dest = ".agents/skills/$name"
    if (!(Test-Path $dest)) {
        New-Item -ItemType Directory -Force .agents/skills | Out-Null
        Copy-Item "$work/source/OKSoundVault-v1.0.15/.agents/skills/$name" $dest -Recurse
    }
}
if (!(Test-Path ./crates/audiolib-foley/pose.onnx) -or (Get-FileHash ./crates/audiolib-foley/pose.onnx).Hash -ne '1AD4F8D6C2F776A9967DB3993C9CA740BC350104F9D37C151DC183FC29A464AD') { . ./crates/audiolib-foley/fetch-model.ps1 }
. ./tools/prepare-asio.ps1
$env:CXXFLAGS='/EHsc'
$env:CC='clang-cl'
$env:CXX='clang-cl'
$env:AR='llvm-lib'
$env:CARGO_TARGET_X86_64_PC_WINDOWS_MSVC_LINKER='lld-link.exe'
$env:CARGO_PROFILE_RELEASE_LTO='false'
$env:CARGO_PROFILE_RELEASE_CODEGEN_UNITS='16'
$env:CARGO_PROFILE_RELEASE_OPT_LEVEL='1'
$env:CARGO_PROFILE_RELEASE_BUILD_OVERRIDE_OPT_LEVEL='0'
$env:RUST_MIN_STACK='33554432'
if ($TestWorkspace -or $TestDesktop) {
    # GitHub Windows runners otherwise return an 8.3 alias for the profile
    # directory. Scanned files and paths supplied by fixtures must use the
    # same root, including for comparisons while a file is offline.
    $testRoot = Join-Path ($env:RUNNER_TEMP ?? $work) ("sv-" + [guid]::NewGuid().ToString("N").Substring(0,8))
    New-Item -ItemType Directory -Path $testRoot | Out-Null
    $env:TMP = $testRoot
    $env:TEMP = $testRoot
    $env:SLINT_EMIT_DEBUG_INFO='1'
    $env:CARGO_PROFILE_DEV_DEBUG='0'
    $env:CARGO_PROFILE_TEST_DEBUG='0'
    $env:CARGO_INCREMENTAL='0'
    if ($TestDesktop) {
        # Avoid running both large Slint compilations at once.
        $desktopArgs = @('test', '-p', 'audiolib-desktop', '--all-targets', '--locked', '--no-fail-fast', '-j', '1')
        if ($CompileOnly) {
            cargo +stable @desktopArgs --no-run
        } else {
            cargo +stable @desktopArgs -- --test-threads=2
        }
    } else {
        # Check that the desktop test sink consumes PCM and handles transport transitions.
        cargo +stable test --locked -p audiolib-audio --features test-output --lib -j 2 -- engine::test_output::clocked_output_advances_pcm_and_preserves_pause_resume --exact
        cargo +stable test --locked -p audiolib-db --features scanner --test scan_regressions -j 2 -- --test-threads=2
        cargo +stable test --workspace --exclude audiolib-desktop --all-targets --locked --no-fail-fast -j 2 -- --test-threads=2
    }
    return
}
$env:SLINT_EMIT_DEBUG_INFO='0'
clang-cl /nologo /utf-8 /EHsc /std:c++17 /MT /D_CRT_SECURE_NO_WARNINGS app/audiolib-desktop/whoosh/quick_test.cpp "/Fe:$work/quick.exe"
& "$work/quick.exe"
clang-cl /nologo /utf-8 /EHsc /std:c++17 /MT /D_CRT_SECURE_NO_WARNINGS app/audiolib-desktop/whoosh/smoke.cpp "/Fe:$work/smoke.exe" user32.lib gdi32.lib comdlg32.lib shell32.lib
New-Item -ItemType Directory "$work/smoke" | Out-Null
Push-Location "$work/smoke"
try { & "$work/smoke.exe" } finally { Pop-Location }
# Use the same standalone modules as the application.
$modules = 'whoosh_scope','whoosh_takes','whoosh_source','whoosh_bank','reaper_project'
foreach ($mod in $modules) { Copy-Item "app/audiolib-desktop/src/$mod.rs" $work }
Copy-Item app/audiolib-desktop/src/reaper_project.lua $work
Set-Content "$work/whoosh_tests.rs" -Value ($modules | ForEach-Object { "mod $_;" }) -Encoding ascii
rustc +stable --edition=2024 --test "$work/whoosh_tests.rs" -o "$work/whoosh_tests.exe"
& "$work/whoosh_tests.exe"
cargo +stable build --config 'profile.release.package.audiolib-desktop.opt-level=0' --config 'profile.release.package.audiolib-desktop.codegen-units=256' --locked --release -j 2 -p audiolib-desktop -p audiolib-cli --features audiolib-desktop/asio,audiolib-cli/asio
$repo='https://github.com/annwangahg-hub/OKSoundVault/releases/download'
$old='OKSoundVault-v1.0.37-win-x64-portable.zip'
function Get-VerifiedAsset($name,$path,$digest) {
    Invoke-WebRequest "$repo/v1.0.37/$name" -OutFile $path
    if ((Get-FileHash $path).Hash -ne $digest) { throw "Invalid $name" }
}
Get-VerifiedAsset $old "$work/old.zip" 'b3bb1b6e83b66795d7bc8676f8e61f1b4268f3126df12a8e0160cf02ff3ff00e'
Get-VerifiedAsset 'OKSoundVault-updates.json' "$work/history.json" '9b5ddb9178a9beb5c4e259160fb56dc73bc1daff9c2539bcf1d40ed0fedc72da'
$history = @(Get-Content "$work/history.json" -Raw | ConvertFrom-Json)
if ($history[0].tag_name -ne 'v1.0.37' -or $history.tag_name -contains 'v1.0.38') {
    throw 'Unexpected update history'
}
$pack="$work/package"
Expand-Archive "$work/old.zip" $pack
foreach ($exe in 'OKSoundVault.exe','AudioLibCli.exe') {
    $src="target/x86_64-pc-windows-msvc/release/$exe"
    if ($exe -eq 'OKSoundVault.exe' -and (Get-FileHash $src).Hash -eq (Get-FileHash "$pack/$exe").Hash) { throw 'Stale executable' }
    Copy-Item $src $pack -Force
}
Copy-Item README.md,LICENSE,THIRD_PARTY.md,tools/reaper/OKSoundVault-Replace.lua $pack -Force
$out=New-Item -ItemType Directory dist/1.0.38
$zip='OKSoundVault-v1.0.38-win-x64-portable.zip'
$env:OKSOUNDVAULT_TEST_ZIP=Join-Path $out.FullName $zip
[IO.Compression.ZipFile]::CreateFromDirectory($pack,$env:OKSOUNDVAULT_TEST_ZIP)
$start = [Diagnostics.ProcessStartInfo]::new("$pack/OKSoundVault.exe", '--version')
$start.UseShellExecute = $false
$start.RedirectStandardOutput = $true
$child = [Diagnostics.Process]::Start($start)
if (!$child.WaitForExit(15000)) { $child.Kill(); throw 'Packaged desktop did not start' }
$version = $child.StandardOutput.ReadToEnd()
if ($child.ExitCode -ne 0 -or "$version".Trim() -ne 'OKSoundVault 1.0.38') { throw "Packaged executable returned: $version" }
$hash=(Get-FileHash "$out/$zip").Hash.ToLowerInvariant()
Set-Content "$out/$zip.sha256" "$hash  $zip" -Encoding ascii
$assets=foreach($file in $zip,"$zip.sha256") {
    @{name=$file;browser_download_url="$repo/v1.0.38/$file";size=(Get-Item "$out/$file").Length;digest="sha256:$((Get-FileHash "$out/$file").Hash.ToLowerInvariant())"}
}
$notes='Windows x64 · 音效库重播和换源从头开始，Alt + 单击小波形定位试听。修复首次搜索波形加载。固定搜索栏，修复 Whoosh 换源与 REAPER 打开工程。新增运动控制及生成库，锁定后按声部保存 WAV，可直接拖入 REAPER。手动安装请退出旧版并解压至新目录。'
$entry=@{tag_name='v1.0.38';draft=$false;prerelease=$false;assets=$assets;body=$notes}
ConvertTo-Json -InputObject (@($entry)+@($history)) -Depth 10 | Set-Content "$out/OKSoundVault-updates.json" -Encoding utf8NoBOM
$env:OKSOUNDVAULT_MANIFEST = Join-Path $out.FullName 'OKSoundVault-updates.json'
cargo +stable test --locked -p audiolib-update --lib oksoundvault_release_
Set-Content "$out/notes.txt" $notes -Encoding utf8NoBOM
Copy-Item README.md,Whoosh-zh.txt $out
Copy-Item BUILD-Whoosh.txt "$out/BUILD.txt"
