#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

mod diary;
mod markdown;
mod media;
mod model;
mod net;
mod page;
mod proto;
mod settings;
mod store;
mod ui;

use eframe::egui::ViewportBuilder;

#[allow(deprecated)]
fn main() -> eframe::Result {
    if std::env::args().any(|argument| argument == "--version") {
        println!("Pullcord {}", env!("CARGO_PKG_VERSION"));
        return Ok(());
    }
    rustls::crypto::ring::default_provider().install_default().expect("encryption should be available");
    let icon = eframe::icon_data::from_png_bytes(include_bytes!("../assets/icon.png")).expect("the icon should be valid");
    let viewport = ViewportBuilder::default()
        .with_icon(icon)
        .with_title("Pullcord")
        .with_app_id("pullcord")
        .with_inner_size([1120.0, 720.0])
        .with_min_inner_size([560.0, 360.0]);
    let options = eframe::NativeOptions { viewport, renderer: eframe::Renderer::Glow, ..Default::default() };
    eframe::run_native("Pullcord", options, Box::new(|creation| Ok(Box::new(ui::App::new(&creation.egui_ctx)))))
}
