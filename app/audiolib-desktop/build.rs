// app/audiolib-desktop/build.rs
fn main() {
    if std::env::var("CARGO_CFG_TARGET_OS").unwrap()=="windows" {
        let dir=std::path::PathBuf::from(std::env::var_os("OUT_DIR").unwrap());
        let dock="../../tools/reaper/dock/dock.c";
        println!("cargo:rerun-if-changed={dock}");
        assert!(std::process::Command::new("clang-cl").args(["/nologo","/utf-8","/O2","/MT","/c",dock]).arg(format!("/Fo{}",dir.join("dock.obj").display())).status().unwrap().success());
        assert!(std::process::Command::new("lld-link").current_dir(&dir).args(["/dll","/Brepro","dock.obj","kernel32.lib","user32.lib","/out:reaper_oksoundvault64.dll"]).status().unwrap().success());
        let obj=dir.join("okw.obj");
        println!("cargo:rerun-if-changed=whoosh/vault.cpp");
        println!("cargo:rerun-if-changed=whoosh/engine.hpp");
        println!("cargo:rerun-if-changed=whoosh/print_master.hpp");
        println!("cargo:rerun-if-changed=whoosh/impact_body.hpp");
        println!("cargo:rerun-if-changed=whoosh/impact_burst.hpp");
        println!("cargo:rerun-if-changed=whoosh/third_party/stretch");
        assert!(std::process::Command::new("clang-cl").args(["/nologo","/utf-8","/O2","/MT","/EHsc","/std:c++17","/D_CRT_SECURE_NO_WARNINGS","/c","whoosh/vault.cpp"]).arg(format!("/Fo{}",obj.display())).status().unwrap().success());
        println!("cargo:rustc-link-arg={}",obj.display());
        for lib in ["user32","gdi32","comdlg32","shell32","libcpmt"] {println!("cargo:rustc-link-lib={lib}");}
    }

    // ElementHandle-based tests need Slint metadata even in optimized builds.
    // Unset overrides retain the normal profile-dependent packaging default.
    let emit_debug_info = match std::env::var("SLINT_EMIT_DEBUG_INFO").as_deref() {
        Ok("1") => true,
        Ok("0") => false,
        _ => std::env::var("PROFILE").as_deref() != Ok("release"),
    };
    println!("cargo:rerun-if-env-changed=SLINT_EMIT_DEBUG_INFO");
    slint_build::compile_with_config(
        "ui/app-window.slint",
        slint_build::CompilerConfiguration::new()
            .with_style("fluent".into())
            .with_debug_info(emit_debug_info),
    )
    .expect("compile AudioLib desktop UI");
    println!("cargo:rerun-if-changed=ui/app-window.slint");
    println!("cargo:rerun-if-changed=ui/timbre-panel.slint");
    println!("cargo:rerun-if-changed=ui/appearance-editor.slint");
    println!("cargo:rerun-if-changed=ui/settings-widgets.slint");
    println!("cargo:rerun-if-changed=ui/folder-breadcrumbs.slint");
    println!("cargo:rerun-if-changed=ui/search-task-tabs.slint");
    println!("cargo:rerun-if-changed=ui/audition-panel.slint");
    println!("cargo:rerun-if-changed=ui/icons");
    println!("cargo:rerun-if-changed=ui/surfaces");
    println!("cargo:rerun-if-changed=ui/theme.slint");
    println!("cargo:rerun-if-changed=app.manifest");
    println!("cargo:rerun-if-changed=../../resources/icons/AudioLibExplorer.ico");
    println!("cargo:rerun-if-changed=../../resources/icons/AudioLibExplorer.png");
    // Unoptimized builds overflow the default 1 MiB main-thread stack at startup.
    // Reserve 16 MiB (address space only, committed on use) for every profile, so
    // debug runs need no editbin and both profiles start the window the same way.
    if std::env::var("CARGO_CFG_TARGET_ENV").as_deref() == Ok("msvc") {
        println!("cargo:rustc-link-arg-bins=/STACK:16777216");
    }
    if std::env::var_os("CARGO_CFG_WINDOWS").is_some() {
        winresource::WindowsResource::new()
            .set_icon("../../resources/icons/AudioLibExplorer.ico")
            .set_manifest_file("app.manifest")
            .set("ProductName", "OKSoundVault")
            .set("FileDescription", "OKSoundVault sound library")
            .set("OriginalFilename", "OKSoundVault.exe")
            .compile()
            .expect("compile Windows application icon and manifest");
    }
}
