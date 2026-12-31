#![cfg_attr(windows, windows_subsystem = "windows")]

use std::io::Write;

use tao::dpi::LogicalSize;
use tao::event::{Event, WindowEvent};
use tao::event_loop::{ControlFlow, EventLoopBuilder};
use tao::window::WindowBuilder;
use wry::{NewWindowResponse, WebViewBuilder};

const PAGE: &str = "https://discord.com/login";

fn is_token(text: &str) -> bool {
    let shape = text.bytes().all(|byte| byte.is_ascii_alphanumeric() || b"._-".contains(&byte));
    (50..=200).contains(&text.len()) && shape && text.contains('.')
}

fn from_discord(page: &str) -> bool {
    page == "https://discord.com" || page.starts_with("https://discord.com/")
}

fn main() -> wry::Result<()> {
    let events = EventLoopBuilder::<String>::with_user_event().build();
    let proxy = events.create_proxy();
    let window = WindowBuilder::new()
        .with_title("Sign in to Discord - discord.com")
        .with_inner_size(LogicalSize::new(900.0, 680.0))
        .build(&events)
        .expect("the sign-in window should open");
    let builder = WebViewBuilder::new()
        .with_url(PAGE)
        .with_incognito(true)
        .with_initialization_script_for_main_only(include_str!("capture.js"), true)
        .with_ipc_handler(move |request| {
            if from_discord(&request.uri().to_string()) && is_token(request.body()) {
                let _ = proxy.send_event(request.into_body());
            }
        })
        .with_new_window_req_handler(|_, _| NewWindowResponse::Deny);
    #[cfg(not(target_os = "linux"))]
    let view = builder.build(&window)?;
    #[cfg(target_os = "linux")]
    let view = {
        use tao::platform::unix::WindowExtUnix;
        use wry::WebViewBuilderExtUnix;
        builder.build_gtk(window.default_vbox().expect("the window should have a container"))?
    };
    events.run(move |event, _, flow| {
        let _ = &view;
        *flow = ControlFlow::Wait;
        match event {
            Event::UserEvent(token) => {
                let mut out = std::io::stdout();
                let _ = writeln!(out, "{token}").and_then(|()| out.flush());
                *flow = ControlFlow::Exit;
            }
            Event::WindowEvent { event: WindowEvent::CloseRequested, .. } => *flow = ControlFlow::Exit,
            _ => {}
        }
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn accepts_only_token_shaped_text() {
        assert!(is_token(&format!("{}.{}.{}", "a".repeat(26), "b".repeat(6), "c".repeat(38))));
        assert!(!is_token("undefined"));
        assert!(!is_token(&format!("{}.<script>", "a".repeat(60))));
    }

    #[test]
    fn trusts_only_discord() {
        assert!(from_discord("https://discord.com/login"));
        assert!(!from_discord("http://discord.com/login"));
        assert!(!from_discord("https://discord.com.evil.example/"));
    }
}
