#![cfg_attr(windows, windows_subsystem = "windows")]

use std::io::{BufRead, Write};
use std::time::{Duration, Instant};

use tao::dpi::LogicalSize;
use tao::event::{Event, WindowEvent};
use tao::event_loop::{ControlFlow, EventLoopBuilder};
use tao::window::WindowBuilder;
use wry::{NewWindowResponse, WebContext, WebViewBuilder};

const DISCORD: &str = "https://discord.com";
const PATIENCE: Duration = Duration::from_secs(20);

enum Note {
    Page(String),
    Job(String),
    Finished,
}

fn site(wanted: Option<String>) -> String {
    wanted.filter(|site| is_local(site)).unwrap_or_else(|| DISCORD.into())
}

fn is_local(site: &str) -> bool {
    site.strip_prefix("http://127.0.0.1:")
        .is_some_and(|port| !port.is_empty() && port.bytes().all(|byte| byte.is_ascii_digit()))
}

fn within(site: &str, page: &str) -> bool {
    page.strip_prefix(site).is_some_and(|rest| rest.is_empty() || rest.starts_with('/'))
}

fn say(text: &str) -> bool {
    let mut out = std::io::stdout().lock();
    writeln!(out, "{text}").and_then(|()| out.flush()).is_ok()
}

fn main() -> wry::Result<()> {
    let site = site(std::env::var("PULLCORD_SITE").ok());
    let desk = format!("{site}/robots.txt");
    let door = format!("{site}/login");
    let events = EventLoopBuilder::<Note>::with_user_event().build();
    let mut context = WebContext::new(std::env::args_os().nth(1).map(Into::into));
    let (pages, jobs) = (events.create_proxy(), events.create_proxy());
    let window = WindowBuilder::new()
        .with_title("Sign in to Discord - discord.com")
        .with_inner_size(LogicalSize::new(900.0, 680.0))
        .with_visible(false)
        .build(&events)
        .expect("the sign-in window should open");
    let script = include_str!("session.js").replace("SITE", &format!("{site:?}"));
    let trusted = site.clone();
    let builder = WebViewBuilder::new_with_web_context(&mut context)
        .with_url(&desk)
        .with_initialization_script_for_main_only(script, true)
        .with_ipc_handler(move |request| {
            if within(&trusted, &request.uri().to_string()) {
                let _ = pages.send_event(Note::Page(request.into_body()));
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
    std::thread::spawn(move || {
        for line in std::io::stdin().lock().lines().map_while(Result::ok) {
            if jobs.send_event(Note::Job(line)).is_err() {
                return;
            }
        }
        let _ = jobs.send_event(Note::Finished);
    });
    let mut overdue = Some(Instant::now() + PATIENCE);
    events.run(move |event, _, flow| {
        let settle = || {
            window.set_visible(false);
            let _ = view.load_url(&desk);
            Some(Instant::now() + PATIENCE)
        };
        match event {
            Event::UserEvent(Note::Page(text)) if text == "i" => overdue = settle(),
            Event::UserEvent(Note::Page(text)) => {
                overdue = None;
                if !say(&text) {
                    *flow = ControlFlow::Exit;
                    return;
                }
            }
            Event::UserEvent(Note::Job(job)) if job == "show" => {
                overdue = None;
                let _ = view.load_url(&door);
                window.set_visible(true);
                window.set_focus();
            }
            Event::UserEvent(Note::Job(job)) if job == "forget" => {
                let _ = view.evaluate_script("localStorage.clear()");
                let _ = view.clear_all_browsing_data();
                overdue = settle();
            }
            Event::UserEvent(Note::Job(job)) => {
                let _ = view.evaluate_script(&format!("window.pullcord?.({job})"));
            }
            Event::UserEvent(Note::Finished) => {
                *flow = ControlFlow::Exit;
                return;
            }
            Event::WindowEvent { event: WindowEvent::CloseRequested, .. } => overdue = settle(),
            _ => {}
        }
        if overdue.is_some_and(|at| at <= Instant::now()) {
            say("x");
            overdue = settle();
        }
        *flow = overdue.map_or(ControlFlow::Wait, ControlFlow::WaitUntil);
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn only_a_local_address_can_replace_discord() {
        let pick = |text: &str| site(Some(text.into()));
        assert_eq!(pick("http://127.0.0.1:9100"), "http://127.0.0.1:9100");
        assert_eq!(pick("http://127.0.0.1:9100@evil.example"), DISCORD);
        assert_eq!(pick("https://evil.example"), DISCORD);
        assert_eq!(site(None), DISCORD);
    }

    #[test]
    fn listens_only_to_its_own_site() {
        assert!(within(DISCORD, "https://discord.com/login"));
        assert!(within(DISCORD, "https://discord.com"));
        assert!(!within(DISCORD, "http://discord.com/login"));
        assert!(!within(DISCORD, "https://discord.com.evil.example/"));
    }
}
