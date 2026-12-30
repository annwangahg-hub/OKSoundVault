$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
Set-Location (Split-Path $PSScriptRoot)
if ((Get-Content app/audiolib-desktop/Cargo.toml -Raw) -notmatch '(?m)^version = "1\.0\.36"\s*$') { throw 'Wrong version' }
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
. ./crates/audiolib-foley/fetch-model.ps1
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
$env:SLINT_EMIT_DEBUG_INFO='0'
clang-cl /nologo /utf-8 /EHsc /std:c++17 /MT /D_CRT_SECURE_NO_WARNINGS app/audiolib-desktop/whoosh/quick_test.cpp "/Fe:$work/quick.exe"
& "$work/quick.exe"
rustc +stable --edition=2024 --test app/audiolib-desktop/src/whoosh_scope.rs -o "$work/scope.exe"
& "$work/scope.exe"
cargo +stable build --config 'profile.release.package.audiolib-desktop.opt-level=0' --config 'profile.release.package.audiolib-desktop.codegen-units=256' --locked --release -j 2 -p audiolib-desktop -p audiolib-cli --features audiolib-desktop/asio,audiolib-cli/asio
$repo='https://github.com/annwangahg-hub/OKSoundVault/releases/download'
$old='OKSoundVault-v1.0.35-win-x64-portable.zip'
function Get-VerifiedAsset($name,$path,$digest) {
    Invoke-WebRequest "$repo/v1.0.35/$name" -OutFile $path
    if ((Get-FileHash $path).Hash -ne $digest) { throw "Invalid $name" }
}
Get-VerifiedAsset $old "$work/old.zip" 'deecde3d2029b5ce612cb5918fb102a71ad354233ec4bd51549325dc15ae95c5'
Get-VerifiedAsset 'OKSoundVault-updates.json' "$work/history.json" 'dc549d89cfb26a61469552d8d01c3311825884991cc9018b9788fa82009282d1'
$pack="$work/package"
Expand-Archive "$work/old.zip" $pack
foreach ($exe in 'OKSoundVault.exe','AudioLibCli.exe') {
    $src="target/x86_64-pc-windows-msvc/release/$exe"
    if ($exe -eq 'OKSoundVault.exe' -and (Get-FileHash $src).Hash -eq (Get-FileHash "$pack/$exe").Hash) { throw 'Stale executable' }
    Copy-Item $src $pack -Force
}
Copy-Item README.md,LICENSE,THIRD_PARTY.md,tools/reaper/OKSoundVault-Replace.lua $pack -Force
$out=New-Item -ItemType Directory dist/1.0.36
$zip='OKSoundVault-v1.0.36-win-x64-portable.zip'
$env:OKSOUNDVAULT_TEST_ZIP=Join-Path $out.FullName $zip
[IO.Compression.ZipFile]::CreateFromDirectory($pack,$env:OKSOUNDVAULT_TEST_ZIP)
cargo +stable test --locked -p audiolib-update --lib oksoundvault_release_fixture
$hash=(Get-FileHash "$out/$zip").Hash.ToLowerInvariant()
Set-Content "$out/$zip.sha256" "$hash  $zip" -Encoding ascii
$assets=foreach($file in $zip,"$zip.sha256") {
    @{name=$file;browser_download_url="$repo/v1.0.36/$file";size=(Get-Item "$out/$file").Length;digest="sha256:$((Get-FileHash "$out/$file").Hash.ToLowerInvariant())"}
}
$notes='Windows x64 · OKWhoosh 新增 Clean、Impact 和 Hybrid 模式，强化独立撞击的起音和低频。双声道波形显示落点和播放位置。请退出旧版后完整解压到新目录运行。'
$entry=@{tag_name='v1.0.36';draft=$false;prerelease=$false;assets=$assets;body=$notes}
$history=Get-Content "$work/history.json" -Raw | ConvertFrom-Json
ConvertTo-Json -InputObject (@($entry)+@($history)) -Depth 10 | Set-Content "$out/OKSoundVault-updates.json" -Encoding utf8NoBOM
Set-Content "$out/notes.txt" $notes -Encoding utf8NoBOM
Copy-Item README.md,Whoosh-zh.txt $out
Copy-Item BUILD-Whoosh.txt "$out/BUILD.txt"
