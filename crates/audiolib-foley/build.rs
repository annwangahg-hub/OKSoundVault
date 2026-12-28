fn main(){
 println!("cargo:rerun-if-changed=pose.c");
 println!("cargo:rerun-if-changed=onnxruntime_c_api.h");
 if std::env::var_os("CARGO_CFG_WINDOWS").is_some(){cc::Build::new().file("pose.c").compile("pose");}
}