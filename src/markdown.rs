use crate::model::Id;

#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Style {
    pub bold: bool,
    pub italic: bool,
    pub underline: bool,
    pub strike: bool,
    pub code: bool,
    pub spoiler: bool,
}

#[derive(Clone, Debug, PartialEq)]
pub enum Kind {
    Text(String),
    Link { text: String, url: String },
    User(Id),
    Channel(Id),
    Role(Id),
    Custom { id: Id, name: String, animated: bool },
    Unicode(String),
    Time(i64, char),
}

#[derive(Clone, Debug, PartialEq)]
pub struct Span {
    pub style: Style,
    pub kind: Kind,
}

#[derive(Clone, Debug, PartialEq)]
pub enum Block {
    Line { spans: Vec<Span>, quote: bool, heading: u8 },
    Code(String),
}

pub fn parse(source: &str) -> Vec<Block> {
    let mut blocks = Vec::new();
    let mut rest = source;
    while let Some(start) = rest.find("```") {
        let Some(end) = rest[start + 3..].find("```") else { break };
        lines(rest[..start].trim_end_matches('\n'), &mut blocks);
        let body = &rest[start + 3..start + 3 + end];
        let code = match body.split_once('\n') {
            Some((lang, code)) if !lang.contains(' ') && !code.trim().is_empty() => code,
            _ => body,
        };
        blocks.push(Block::Code(code.trim_matches('\n').to_owned()));
        rest = rest[start + 6 + end..].trim_start_matches('\n');
    }
    lines(rest, &mut blocks);
    blocks
}

fn lines(source: &str, blocks: &mut Vec<Block>) {
    if source.is_empty() {
        return;
    }
    let mut quoting = false;
    for line in source.split('\n') {
        let mut line = line;
        let mut quote = quoting;
        if !quoting {
            if let Some(text) = line.strip_prefix(">>> ") {
                (line, quote, quoting) = (text, true, true);
            } else if let Some(text) = line.strip_prefix("> ") {
                (line, quote) = (text, true);
            }
        }
        let mut heading = 0;
        for (mark, level) in [("# ", 1), ("## ", 2), ("### ", 3), ("-# ", 4)] {
            if let Some(text) = line.strip_prefix(mark) {
                (line, heading) = (text, level);
                break;
            }
        }
        let bullet = line.strip_prefix("- ").or_else(|| line.strip_prefix("* ")).map(|text| format!("• {text}"));
        let mut spans = Vec::new();
        inline(bullet.as_deref().unwrap_or(line), Style::default(), &mut spans);
        blocks.push(Block::Line { spans, quote, heading });
    }
}

fn push(out: &mut Vec<Span>, style: Style, text: &str) {
    if text.is_empty() {
        return;
    }
    if let Some(Span { style: last, kind: Kind::Text(existing) }) = out.last_mut()
        && *last == style
    {
        existing.push_str(text);
        return;
    }
    out.push(Span { style, kind: Kind::Text(text.to_owned()) });
}

fn inline(source: &str, style: Style, out: &mut Vec<Span>) {
    let mut rest = source;
    let mut previous = None;
    while let Some(first) = rest.chars().next() {
        if let Some((spans, used)) = token(rest, style, previous) {
            out.extend(spans);
            previous = rest[..used].chars().next_back();
            rest = &rest[used..];
            continue;
        }
        let used = if first == '\\' {
            match rest[1..].chars().next() {
                Some(next) if next.is_ascii_punctuation() => {
                    push(out, style, &rest[1..1 + next.len_utf8()]);
                    1 + next.len_utf8()
                }
                _ => {
                    push(out, style, "\\");
                    1
                }
            }
        } else {
            push(out, style, &rest[..first.len_utf8()]);
            first.len_utf8()
        };
        previous = Some(first);
        rest = &rest[used..];
    }
}

fn token(rest: &str, style: Style, previous: Option<char>) -> Option<(Vec<Span>, usize)> {
    let one = |kind, used| Some((vec![Span { style, kind }], used));
    let first = rest.chars().next()?;
    match first {
        '`' => {
            let fence = if rest.starts_with("``") { "``" } else { "`" };
            let body = &rest[fence.len()..];
            let end = body.find(fence).filter(|end| *end > 0)?;
            let style = Style { code: true, ..style };
            let kind = Kind::Text(body[..end].to_owned());
            return Some((vec![Span { style, kind }], end + fence.len() * 2));
        }
        '<' => {
            let end = rest.find('>')?;
            let body = &rest[1..end];
            let used = end + 1;
            if let Some(id) = body.strip_prefix("@&").and_then(|id| id.parse().ok()) {
                return one(Kind::Role(id), used);
            }
            if let Some(id) = body.strip_prefix('@').and_then(|id| id.trim_start_matches('!').parse().ok()) {
                return one(Kind::User(id), used);
            }
            if let Some(id) = body.strip_prefix('#').and_then(|id| id.parse().ok()) {
                return one(Kind::Channel(id), used);
            }
            if let Some(time) = body.strip_prefix("t:") {
                let (stamp, form) = time.split_once(':').unwrap_or((time, "f"));
                return one(Kind::Time(stamp.parse().ok()?, form.chars().next()?), used);
            }
            if body.starts_with("https://") || body.starts_with("http://") {
                return one(Kind::Link { text: body.to_owned(), url: body.to_owned() }, used);
            }
            let animated = body.starts_with("a:");
            let (name, id) = body.strip_prefix(if animated { "a:" } else { ":" })?.split_once(':')?;
            return one(Kind::Custom { id: id.parse().ok()?, name: name.to_owned(), animated }, used);
        }
        '[' => {
            let middle = rest.find("](")?;
            let end = middle + rest[middle..].find(')')?;
            let url = rest[middle + 2..end].trim_matches(['<', '>']);
            if !url.starts_with("https://") && !url.starts_with("http://") {
                return None;
            }
            return one(Kind::Link { text: rest[1..middle].to_owned(), url: url.to_owned() }, end + 1);
        }
        'h' if rest.starts_with("https://") || rest.starts_with("http://") => {
            let mut end = rest.find(|c: char| c.is_whitespace() || matches!(c, '<' | '>' | '"')).unwrap_or(rest.len());
            loop {
                let url = &rest[..end];
                let trailing = url.ends_with(['.', ',', ':', ';', '!', '?', '\'', '*', '|'])
                    || (url.ends_with(')') && url.matches(')').count() > url.matches('(').count());
                if !trailing {
                    break;
                }
                end -= 1;
            }
            let url = rest[..end].to_owned();
            return one(Kind::Link { text: url.clone(), url }, end);
        }
        _ => {}
    }
    for (mark, change) in [
        ("**", Style { bold: true, ..style }),
        ("__", Style { underline: true, ..style }),
        ("~~", Style { strike: true, ..style }),
        ("||", Style { spoiler: true, ..style }),
        ("*", Style { italic: true, ..style }),
        ("_", Style { italic: true, ..style }),
    ] {
        if !rest.starts_with(mark) || change == style {
            continue;
        }
        let word = |c: Option<char>| c.is_some_and(char::is_alphanumeric);
        if mark == "_" && word(previous) {
            continue;
        }
        let body = &rest[mark.len()..];
        let closes = |end: &usize| {
            let after = body[end + mark.len()..].chars().next();
            *end > 0
                && !(mark == "*" && (body.starts_with(' ') || body[..*end].ends_with(' ')))
                && !(mark == "_" && word(after))
                && after != mark.chars().next()
                && !(mark.len() == 1 && body[..*end].ends_with(mark))
        };
        let mut places = body.char_indices().map(|(at, _)| at).filter(|at| body[*at..].starts_with(mark));
        let Some(end) = places.find(closes) else { continue };
        let mut spans = Vec::new();
        inline(&body[..end], change, &mut spans);
        return Some((spans, end + mark.len() * 2));
    }
    let used = emoji_len(rest);
    if used > 0 {
        return one(Kind::Unicode(rest[..used].to_owned()), used);
    }
    None
}

fn is_pictograph(c: char) -> bool {
    matches!(c as u32,
        0x1F300..=0x1F64F | 0x1F680..=0x1F6FF | 0x1F900..=0x1F9FF | 0x1FA70..=0x1FAFF
        | 0x1F7E0..=0x1F7F0 | 0x2600..=0x27BF | 0x2B05..=0x2B07 | 0x2B1B..=0x2B1C | 0x2B50 | 0x2B55
        | 0x231A..=0x231B | 0x23E9..=0x23F3 | 0x23F8..=0x23FA | 0x25FB..=0x25FE | 0x1F004 | 0x1F0CF
        | 0x1F18E | 0x1F191..=0x1F19A)
}

fn emoji_len(text: &str) -> usize {
    let mut chars = text.char_indices().peekable();
    let Some((_, first)) = chars.next() else { return 0 };
    if matches!(first, '0'..='9' | '#' | '*') {
        let keycap = &text[1..];
        return if keycap.starts_with("\u{fe0f}\u{20e3}") { 1 + 6 } else { 0 };
    }
    let regional = |c: char| matches!(c as u32, 0x1F1E6..=0x1F1FF);
    if regional(first) {
        return match chars.next() {
            Some((at, second)) if regional(second) => at + second.len_utf8(),
            _ => 0,
        };
    }
    if !is_pictograph(first) {
        return 0;
    }
    let mut end = first.len_utf8();
    while let Some(&(at, c)) = chars.peek() {
        match c {
            '\u{fe0f}' | '\u{1F3FB}'..='\u{1F3FF}' | '\u{E0020}'..='\u{E007F}' => {
                end = at + c.len_utf8();
                chars.next();
            }
            '\u{200d}' => {
                chars.next();
                match chars.next() {
                    Some((at, joined)) => end = at + joined.len_utf8(),
                    None => break,
                }
            }
            _ => break,
        }
    }
    end
}

pub fn emoji_url(emoji: &str) -> String {
    let joined = emoji.contains('\u{200d}');
    let code: Vec<String> = emoji
        .chars()
        .filter(|c| joined || *c != '\u{fe0f}')
        .map(|c| format!("{:x}", c as u32))
        .collect();
    format!("https://cdn.jsdelivr.net/gh/jdecked/twemoji@15.1.0/assets/72x72/{}.png", code.join("-"))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn spans(source: &str) -> Vec<Span> {
        match parse(source).remove(0) {
            Block::Line { spans, .. } => spans,
            Block::Code(_) => panic!("expected a line"),
        }
    }

    fn plain(text: &str) -> Span {
        Span { style: Style::default(), kind: Kind::Text(text.into()) }
    }

    #[test]
    fn nests_styles() {
        let out = spans("a **b *c*** d");
        assert_eq!(out[0], plain("a "));
        assert!(out[1].style.bold && !out[1].style.italic);
        assert!(out.iter().any(|span| span.style.bold && span.style.italic));
        assert_eq!(out.last().unwrap(), &plain(" d"));
        let out = spans("*a **b** c*");
        assert!(out.iter().all(|span| span.style.italic) && out[1].style.bold);
    }

    #[test]
    fn leaves_ordinary_text_alone() {
        for text in ["snake_case_name", "2 * 3 * 4", "a < b", "**", "`", "[x](y)", "||", "5 # 6"] {
            assert_eq!(spans(text), vec![plain(text)], "{text}");
        }
        assert_eq!(spans(r"\*no\*"), vec![plain("*no*")]);
    }

    #[test]
    fn reads_discord_references() {
        let kinds: Vec<Kind> = spans("<@!12><@&3><#4><a:wow:5><t:60:R>").into_iter().map(|span| span.kind).collect();
        assert_eq!(kinds[0], Kind::User(12));
        assert_eq!(kinds[1], Kind::Role(3));
        assert_eq!(kinds[2], Kind::Channel(4));
        assert_eq!(kinds[3], Kind::Custom { id: 5, name: "wow".into(), animated: true });
        assert_eq!(kinds[4], Kind::Time(60, 'R'));
    }

    #[test]
    fn trims_links() {
        let out = spans("see https://a.b/c_(d)).");
        assert_eq!(out[1].kind, Kind::Link { text: "https://a.b/c_(d)".into(), url: "https://a.b/c_(d)".into() });
        assert_eq!(out[2], plain(")."));
    }

    #[test]
    fn splits_code_and_quotes() {
        let out = parse("hi\n```rs\nlet x = 1;\n```\n> q\nr");
        assert_eq!(out[1], Block::Code("let x = 1;".into()));
        assert!(matches!(&out[2], Block::Line { quote: true, .. }));
        assert!(matches!(&out[3], Block::Line { quote: false, .. }));
    }

    #[test]
    fn finds_emoji() {
        let family = "👨\u{200d}👩\u{200d}👧";
        assert_eq!(spans(&format!("a{family}b"))[1].kind, Kind::Unicode(family.into()));
        assert_eq!(spans("👍🏽")[0].kind, Kind::Unicode("👍🏽".into()));
        assert_eq!(spans("🇯🇵")[0].kind, Kind::Unicode("🇯🇵".into()));
        assert_eq!(spans("1\u{fe0f}\u{20e3}!")[0].kind, Kind::Unicode("1\u{fe0f}\u{20e3}".into()));
        assert_eq!(spans("123"), vec![plain("123")]);
        assert!(emoji_url("❤\u{fe0f}").ends_with("/2764.png"));
    }

    #[test]
    fn survives_odd_input() {
        for text in ["", "```", "``````", "<", "<@", "**__~~||", "\\", "🇯", "👨\u{200d}", "> ", "h", "[](", "é_é_", "***"] {
            parse(text);
        }
    }
}
