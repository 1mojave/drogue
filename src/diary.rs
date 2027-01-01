use std::io::Write;

const LIMIT: u64 = 256 << 10;

pub fn plain(path: &str) -> String {
    let path = path.split('?').next().unwrap_or_default();
    let parts = path.split('/').map(|part| {
        let kept = part.bytes().all(|byte| byte.is_ascii_lowercase() || byte == b'-' || byte == b'@');
        if kept { part } else { "…" }
    });
    parts.collect::<Vec<_>>().join("/")
}

pub fn note(text: &str) {
    let Some(path) = crate::settings::folder().map(|folder| folder.join("log.txt")) else { return };
    let fresh = std::fs::metadata(&path).is_ok_and(|file| file.len() > LIMIT);
    let mut options = std::fs::OpenOptions::new();
    options.create(true).write(true).append(!fresh).truncate(fresh);
    #[cfg(unix)]
    std::os::unix::fs::OpenOptionsExt::mode(&mut options, 0o600);
    if let Ok(mut file) = options.open(path) {
        let _ = writeln!(file, "{} {text}", chrono::Local::now().format("%Y-%m-%d %H:%M:%S"));
    }
}

#[cfg(test)]
mod tests {
    #[test]
    fn the_log_leaves_out_ids_and_searches() {
        assert_eq!(super::plain("/channels/123/messages?limit=50"), "/channels/…/messages");
        assert_eq!(super::plain("/users/@me/settings-proto/2"), "/users/@me/settings-proto/…");
        assert_eq!(super::plain("/guilds/5/messages/search?content=secret"), "/guilds/…/messages/search");
    }
}
