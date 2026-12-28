include!(concat!(env!("OUT_DIR"),"/app-window.rs"));
use std::rc::Rc;
use slint::platform::software_renderer::{MinimalSoftwareWindow,RepaintBufferType};
struct Platform(Rc<MinimalSoftwareWindow>);
impl slint::platform::Platform for Platform {
 fn create_window_adapter(&self)->Result<Rc<dyn slint::platform::WindowAdapter>,slint::PlatformError>{Ok(self.0.clone())}
}
fn main(){
 let a=MinimalSoftwareWindow::new(RepaintBufferType::NewBuffer);
 slint::platform::set_platform(Box::new(Platform(a.clone()))).unwrap();
 let ui=AppWindow::new().unwrap();
 ui.set_compact_studio(true);ui.set_chinese(true);
 ui.show().unwrap();
 let draw=|w:usize,h:usize|{
  a.set_size(slint::PhysicalSize::new(w as u32,h as u32));
  for _ in 0..4{slint::platform::update_timers_and_animations();}
  let mut buf=vec![slint::Rgb8Pixel::default();w*h];
  ui.window().request_redraw();
  a.draw_if_needed(|renderer|{renderer.render(&mut buf,w);});
  buf
 };
 ui.global::<Theme>().set_modern_style(true);
 for (w,h,extra) in [(1687,1200,200),(1366,800,0)]{
 ui.on_extend_studio(move |open,_|if open{extra as f32}else{0.});draw(w,h);ui.set_fx_visible(true);for _ in 0..4{draw(w,h+extra);}
 let wheel=|x:f32,y:f32,dy:f32|{ui.window().dispatch_event(slint::platform::WindowEvent::PointerScrolled{position:slint::LogicalPosition::new(x,y),delta_x:0.,delta_y:dy});draw(w,h+extra);println!("at {x},{y} offset {}",ui.get_studio_scroll_offset());};
 wheel(5.,10.,-60.);
 assert_eq!(ui.get_studio_scroll_offset(),-60.);
 ui.set_settings_visible(true);assert!(!ui.invoke_scroll_page(-60.));ui.set_settings_visible(false);
 assert!(ui.invoke_scroll_page(-1000.));draw(w,h+extra);assert_eq!(ui.get_studio_scroll_offset(),extra as f32-473.);
 wheel(400.,(h+extra) as f32-80.,120.);
 assert_eq!(ui.get_studio_scroll_offset(),extra as f32-353.);
 assert!(ui.invoke_scroll_page(1000.));assert_eq!(ui.get_studio_scroll_offset(),0.);
 ui.set_fx_visible(false);draw(w,h);assert!(!ui.invoke_scroll_page(-60.));
 }
}
