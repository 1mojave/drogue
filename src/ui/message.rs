use std::collections::HashSet;

use chrono::{DateTime, Local, TimeZone};
use eframe::egui::{
    self, Align2, Color32, CornerRadius, CursorIcon, FontId, Frame, Image, Label, Rect, Response, RichText, Sense,
    Stroke, Ui, Vec2, pos2, vec2,
};

use super::Action;
use super::pages::{Ask, Naming};
use super::theme::{self, Palette};
use crate::markdown::{self, Block, Kind, Span};
use crate::media::{Look, Media};
use crate::model::*;
use crate::settings::{Moving, Settings};
use crate::store::{MANAGE_MESSAGES, Store};

const MAX_WIDTH: f32 = 420.0;
const MAX_HEIGHT: f32 = 320.0;

pub struct Paint<'a> {
    pub store: &'a Store,
    pub media: &'a mut Media,
    pub settings: &'a Settings,
    pub favorites: &'a [FavoriteGif],
    pub revealed: &'a mut HashSet<Id>,
    pub actions: &'a mut Vec<Action>,
    pub colors: Palette,
    pub guild: Option<Id>,
}

pub fn local(millis: i64) -> DateTime<Local> {
    Local.timestamp_millis_opt(millis).single().unwrap_or_else(Local::now)
}

pub fn when(time: DateTime<Local>) -> String {
    let days = (Local::now().date_naive() - time.date_naive()).num_days();
    match days {
        0 => time.format("%H:%M").to_string(),
        1 => time.format("Yesterday %H:%M").to_string(),
        _ => time.format("%Y-%m-%d %H:%M").to_string(),
    }
}

fn stamp(seconds: i64, form: char) -> String {
    let time = local(seconds.saturating_mul(1000));
    let format = match form {
        't' => "%H:%M",
        'T' => "%H:%M:%S",
        'd' => "%Y-%m-%d",
        'D' => "%e %B %Y",
        'F' => "%A, %e %B %Y %H:%M",
        'R' => {
            let gap = seconds.saturating_sub(Local::now().timestamp());
            let size = gap.unsigned_abs();
            let units = [(31_536_000, "year"), (2_592_000, "month"), (86_400, "day"), (3600, "hour"), (60, "minute")];
            let (count, unit) =
                units.iter().find(|(length, _)| size >= *length).map_or((size, "second"), |(length, unit)| (size / length, *unit));
            let plural = if count == 1 { "" } else { "s" };
            return if gap < 0 { format!("{count} {unit}{plural} ago") } else { format!("in {count} {unit}{plural}") };
        }
        _ => "%e %B %Y %H:%M",
    };
    time.format(format).to_string().trim_start().to_owned()
}

pub fn fit(width: u32, height: u32, limit: Vec2) -> Vec2 {
    let size = vec2(width.max(1) as f32, height.max(1) as f32);
    size * (limit.x / size.x).min(limit.y / size.y).min(1.0)
}

fn sized(url: &str, size: Vec2, scale: f32) -> String {
    let joiner = if url.contains('?') { '&' } else { '?' };
    let size = (size * scale).ceil();
    format!("{url}{joiner}width={}&height={}", size.x as u32, size.y as u32)
}

fn is_gif(url: &str) -> bool {
    let path = url.split('?').next().unwrap_or_default().to_ascii_lowercase();
    path.ends_with(".gif")
}

fn file_size(bytes: u64) -> String {
    match bytes {
        0..1_000 => format!("{bytes} B"),
        1_000..1_000_000 => format!("{:.0} KB", bytes as f64 / 1e3),
        _ => format!("{:.1} MB", bytes as f64 / 1e6),
    }
}

pub fn round_image(ui: &mut Ui, media: &mut Media, url: &str, size: f32, color: Color32) -> Response {
    let (rect, response) = ui.allocate_exact_size(Vec2::splat(size), Sense::click());
    if ui.is_rect_visible(rect) {
        match media.get(ui.ctx(), url, false) {
            Look::Ready(texture) => {
                Image::from_texture(&texture).corner_radius(CornerRadius::same((size / 2.0) as u8)).paint_at(ui, rect);
            }
            _ => {
                ui.painter().circle_filled(rect.center(), size / 2.0, color);
            }
        }
    }
    response
}

impl Paint<'_> {
    pub fn picture(&mut self, ui: &mut Ui, url: &str, size: Vec2, moving: bool) -> Response {
        let (rect, response) = ui.allocate_exact_size(size, Sense::click());
        if !ui.is_rect_visible(rect) {
            return response;
        }
        let play = moving && (self.settings.moving == Moving::Always || response.hovered());
        let radius = CornerRadius::same(4);
        match self.media.get(ui.ctx(), url, play) {
            Look::Ready(texture) => {
                Image::from_texture(&texture).corner_radius(radius).paint_at(ui, rect);
                if moving && !play {
                    let badge = Rect::from_min_size(rect.min + vec2(6.0, 6.0), vec2(30.0, 17.0));
                    ui.painter().rect_filled(badge, radius, Color32::from_black_alpha(170));
                    ui.painter().text(badge.center(), Align2::CENTER_CENTER, "GIF", FontId::proportional(11.0), Color32::WHITE);
                }
            }
            Look::Loading => {
                ui.painter().rect_filled(rect, radius, self.colors.hover);
            }
            Look::Failed => {
                ui.painter().rect_filled(rect, radius, self.colors.hover);
                let text = "Couldn't load. Click to retry";
                ui.painter().text(rect.center(), Align2::CENTER_CENTER, text, FontId::proportional(11.5), self.colors.weak);
                if response.clicked() {
                    self.media.retry(url);
                }
            }
        }
        response
    }

    pub fn star(&mut self, ui: &Ui, picture: &Response, gif: FavoriteGif) {
        let saved = self.favorites.iter().any(|known| known.url == gif.url);
        let rect = Rect::from_min_size(picture.rect.right_top() + vec2(-32.0, 6.0), Vec2::splat(26.0));
        let over = ui.rect_contains_pointer(picture.rect);
        if !over || !ui.is_rect_visible(rect) {
            return;
        }
        let tip = if saved { "Remove from favourites" } else { "Add to favourites" };
        let response = ui.interact(rect, picture.id.with("star"), Sense::click()).on_hover_text(tip);
        let color = if saved { Color32::from_rgb(255, 204, 77) } else { Color32::WHITE };
        ui.painter().rect_filled(rect, CornerRadius::same(4), Color32::from_black_alpha(180));
        let star = if saved { "★" } else { "☆" };
        ui.painter().text(rect.center(), Align2::CENTER_CENTER, star, FontId::proportional(18.0), color);
        if response.on_hover_cursor(CursorIcon::PointingHand).clicked() {
            self.actions.push(Action::Favorite { gif, add: !saved });
        }
    }

    fn emoji(&mut self, ui: &mut Ui, url: &str, name: &str, size: f32, moving: bool) {
        let (rect, response) = ui.allocate_exact_size(Vec2::splat(size), Sense::hover());
        if ui.is_rect_visible(rect) {
            let play = self.settings.moving == Moving::Always || response.hovered();
            if let Look::Ready(texture) = self.media.get(ui.ctx(), url, moving && play) {
                let actual = texture.resolution_vec2();
                let size = actual * (size / actual.max_elem());
                Image::from_texture(&texture).paint_at(ui, Rect::from_center_size(rect.center(), size));
            } else {
                ui.painter().text(rect.center(), Align2::CENTER_CENTER, "·", FontId::proportional(size), self.colors.weak);
            }
        }
        response.on_hover_text(name);
    }

    fn custom(&mut self, ui: &mut Ui, id: Id, name: &str, animated: bool, size: f32) {
        let kind = if animated { "gif" } else { "png" };
        let url = format!("https://cdn.discordapp.com/emojis/{id}.{kind}?size=48");
        self.emoji(ui, &url, &format!(":{name}:"), size, animated);
    }

    pub fn any_emoji(&mut self, ui: &mut Ui, emoji: &Emoji, size: f32) {
        match emoji.id {
            Some(id) => self.custom(ui, id, &emoji.name, emoji.animated, size),
            None => self.emoji(ui, &markdown::emoji_url(&emoji.name), &emoji.name, size, false),
        }
    }

    fn spans(&mut self, ui: &mut Ui, spans: &[Span], message: Id, size: f32) {
        let hidden = !self.revealed.contains(&message);
        for span in spans {
            let style = span.style;
            let cover = style.spoiler && hidden;
            let dress = |text: String| {
                let mut text = RichText::new(text).size(size);
                if style.code {
                    text = text.monospace().size(size - 1.0).background_color(self.colors.panel);
                }
                if style.bold {
                    text = text.color(self.colors.strong).strong();
                }
                if style.italic {
                    text = text.italics();
                }
                if style.underline {
                    text = text.underline();
                }
                if style.strike {
                    text = text.strikethrough();
                }
                text
            };
            if cover {
                let length = match &span.kind {
                    Kind::Text(text) | Kind::Link { text, .. } => text.chars().count().min(60),
                    _ => 4,
                };
                let text = RichText::new("█".repeat(length)).size(size).color(self.colors.raised);
                let response = ui.add(Label::new(text).selectable(false).sense(Sense::click())).on_hover_text("Show spoiler");
                if response.clicked() {
                    self.revealed.insert(message);
                }
                continue;
            }
            let tag = |text: String| dress(text).color(self.colors.link).background_color(self.colors.link.gamma_multiply(0.14));
            match &span.kind {
                Kind::Text(text) => {
                    ui.label(dress(text.clone()));
                }
                Kind::Link { text, url } => {
                    let label = Label::new(dress(text.clone()).color(self.colors.link)).sense(Sense::click());
                    let response = ui.add(label).on_hover_cursor(CursorIcon::PointingHand).on_hover_text(url);
                    if response.clicked() {
                        self.actions.push(Action::Browse(url.clone()));
                    }
                    response.context_menu(|ui| {
                        if ui.button("Copy link").clicked() {
                            ui.ctx().copy_text(url.clone());
                        }
                    });
                }
                Kind::User(id) => {
                    let name = self.store.name_in(self.guild, *id).unwrap_or_else(|| "unknown user".into());
                    ui.label(tag(format!("@{name}")));
                }
                Kind::Role(id) => {
                    let guild = self.guild.and_then(|guild| self.store.guilds.get(&guild));
                    let role = guild.and_then(|guild| guild.roles.iter().find(|role| role.id == *id));
                    ui.label(tag(format!("@{}", role.map_or("unknown role", |role| &role.name))));
                }
                Kind::Channel(id) => {
                    let label = Label::new(tag(format!("#{}", self.store.title(*id)))).sense(Sense::click());
                    if ui.add(label).on_hover_cursor(CursorIcon::PointingHand).clicked() && self.store.channels.contains_key(id) {
                        self.actions.push(Action::Open(*id));
                    }
                }
                Kind::Custom { id, name, animated } => self.custom(ui, *id, name, *animated, size * 1.45),
                Kind::Unicode(text) => self.emoji(ui, &markdown::emoji_url(text), text, size * 1.35, false),
                Kind::Time(seconds, form) => {
                    ui.label(dress(stamp(*seconds, *form)).background_color(self.colors.hover))
                        .on_hover_text(stamp(*seconds, 'F'));
                }
            }
        }
    }

    pub fn text(&mut self, ui: &mut Ui, source: &str, message: Id, edited: bool) {
        let blocks = markdown::parse(source);
        let only_emoji = blocks.len() == 1
            && matches!(&blocks[0], Block::Line { spans, .. } if spans.len() < 30 && spans.iter().all(|span| match &span.kind {
                Kind::Custom { .. } | Kind::Unicode(_) => true,
                Kind::Text(text) => text.trim().is_empty(),
                _ => false,
            }));
        let count = blocks.len();
        for (index, block) in blocks.iter().enumerate() {
            match block {
                Block::Code(code) => {
                    let frame = Frame::new().fill(self.colors.panel).stroke(Stroke::new(1.0, self.colors.line));
                    frame.corner_radius(CornerRadius::same(4)).inner_margin(6).show(ui, |ui| {
                        ui.add(Label::new(RichText::new(code).monospace()).wrap());
                    });
                }
                Block::Line { spans, quote, heading } => {
                    let size = match heading {
                        1 => 21.0,
                        2 => 18.0,
                        3 => 16.0,
                        4 => 11.5,
                        _ if only_emoji => 28.0,
                        _ => 14.0,
                    };
                    let start = ui.cursor().min;
                    ui.horizontal_wrapped(|ui| {
                        ui.spacing_mut().item_spacing = vec2(0.0, 2.0);
                        if *quote {
                            ui.add_space(12.0);
                        }
                        if spans.is_empty() {
                            ui.label(RichText::new(" ").size(size));
                        }
                        self.spans(ui, spans, message, size);
                        if edited && index + 1 == count {
                            ui.label(RichText::new("  (edited)").small().weak());
                        }
                    });
                    if *quote {
                        let bottom = ui.min_rect().bottom();
                        let bar = Rect::from_min_max(pos2(start.x, start.y), pos2(start.x + 3.0, bottom));
                        ui.painter().rect_filled(bar, CornerRadius::same(1), self.colors.selected);
                    }
                }
            }
        }
    }

    fn attachment(&mut self, ui: &mut Ui, file: &Attachment, limit: Vec2) {
        let kind = file.content_type.as_deref().unwrap_or_default();
        let image = kind.starts_with("image/") && !kind.contains("svg");
        if let (true, true, Some(width), Some(height)) = (self.settings.images, image, file.width, file.height) {
            let size = fit(width, height, limit);
            let moving = kind == "image/gif" || is_gif(&file.url);
            let proxy = file.proxy_url.as_deref().unwrap_or(&file.url);
            let url = if moving { file.url.clone() } else { sized(proxy, size, ui.ctx().pixels_per_point()) };
            let response = self.picture(ui, &url, size, moving).on_hover_cursor(CursorIcon::PointingHand);
            if moving {
                let gif = FavoriteGif { url: file.url.clone(), src: proxy.to_owned(), video: false, width, height, order: 0 };
                self.star(ui, &response, gif);
            }
            if response.clicked() {
                self.actions.push(Action::Preview { url: file.url.clone(), width, height });
            }
            response.context_menu(|ui| self.link_menu(ui, &file.url));
            return;
        }
        let frame = Frame::new().fill(self.colors.panel).stroke(Stroke::new(1.0, self.colors.line));
        frame.corner_radius(CornerRadius::same(4)).inner_margin(8).show(ui, |ui| {
            ui.horizontal(|ui| {
                let icon = if kind.starts_with("video/") { "🎞" } else if kind.starts_with("audio/") { "🎵" } else { "📄" };
                ui.label(icon);
                let label = Label::new(RichText::new(&file.filename).color(self.colors.link)).truncate().sense(Sense::click());
                if ui.add(label).on_hover_cursor(CursorIcon::PointingHand).on_hover_text("Open in your browser").clicked() {
                    self.actions.push(Action::Browse(file.url.clone()));
                }
                ui.label(RichText::new(file_size(file.size)).small().weak());
            });
        });
    }

    fn link_menu(&mut self, ui: &mut Ui, url: &str) {
        if ui.button("Open in browser").clicked() {
            self.actions.push(Action::Browse(url.to_owned()));
        }
        if ui.button("Copy link").clicked() {
            ui.ctx().copy_text(url.to_owned());
        }
    }

    fn embed_media(&mut self, ui: &mut Ui, embed: &Embed, limit: Vec2) -> bool {
        let page = embed.url.clone().unwrap_or_default();
        if embed.kind == "gifv"
            && let Some(video) = &embed.video
            && let (Some(url), Some(width), Some(height)) = (video.source(), video.width, video.height)
        {
            let response = self.picture(ui, url, fit(width, height, limit), true);
            let gif = FavoriteGif { url: page.clone(), src: url.to_owned(), video: true, width, height, order: 0 };
            self.star(ui, &response, gif);
            response.context_menu(|ui| self.link_menu(ui, &page));
            return true;
        }
        let media = embed.image.as_ref().or(embed.thumbnail.as_ref());
        let Some(media) = media else { return false };
        let (Some(url), Some(width), Some(height)) = (media.source(), media.width, media.height) else { return false };
        let moving = is_gif(url) || media.url.as_deref().is_some_and(is_gif);
        let size = fit(width, height, limit);
        let shown = if moving { url.to_owned() } else { sized(url, size, ui.ctx().pixels_per_point()) };
        let response = self.picture(ui, &shown, size, moving).on_hover_cursor(CursorIcon::PointingHand);
        let link = media.url.clone().unwrap_or_else(|| url.to_owned());
        if moving {
            let key = if page.is_empty() { link.clone() } else { page.clone() };
            self.star(ui, &response, FavoriteGif { url: key, src: url.to_owned(), video: false, width, height, order: 0 });
        }
        if response.clicked() {
            if embed.video.is_some() {
                self.actions.push(Action::Browse(if page.is_empty() { link.clone() } else { page }));
            } else {
                self.actions.push(Action::Preview { url: url.to_owned(), width, height });
            }
        }
        response.context_menu(|ui| self.link_menu(ui, &link));
        true
    }

    fn embed(&mut self, ui: &mut Ui, embed: &Embed, message: Id, limit: Vec2) {
        if !self.settings.images && matches!(embed.kind.as_str(), "gifv" | "image") {
            return;
        }
        if matches!(embed.kind.as_str(), "gifv" | "image") && self.embed_media(ui, embed, limit) {
            return;
        }
        let bar = embed.color.map_or(self.colors.selected, theme::rgb);
        let frame = Frame::new().fill(self.colors.panel).corner_radius(CornerRadius::same(4));
        let shown = frame.inner_margin(egui::Margin { left: 12, right: 10, top: 8, bottom: 8 }).show(ui, |ui| {
            ui.set_max_width(limit.x + 40.0);
            ui.vertical(|ui| {
                if let Some(name) = embed.provider.as_ref().and_then(|provider| provider.name.as_ref()) {
                    ui.label(RichText::new(name).small().weak());
                }
                if let Some(name) = embed.author.as_ref().and_then(|author| author.name.as_ref()) {
                    ui.label(RichText::new(name).strong());
                }
                if let Some(title) = &embed.title {
                    let color = if embed.url.is_some() { self.colors.link } else { self.colors.strong };
                    let response = ui.add(Label::new(RichText::new(title).color(color)).wrap().sense(Sense::click()));
                    if let Some(url) = &embed.url
                        && response.on_hover_cursor(CursorIcon::PointingHand).clicked()
                    {
                        self.actions.push(Action::Browse(url.clone()));
                    }
                }
                if let Some(text) = &embed.description {
                    self.text(ui, text, message, false);
                }
                for field in &embed.fields {
                    ui.label(RichText::new(&field.name).strong());
                    self.text(ui, &field.value, message, false);
                }
                if self.settings.images {
                    let limit = if embed.image.is_some() || embed.video.is_some() { limit } else { limit * 0.6 };
                    self.embed_media(ui, embed, limit);
                }
                if let Some(text) = embed.footer.as_ref().and_then(|footer| footer.text.as_ref()) {
                    ui.label(RichText::new(text).small().weak());
                }
            });
        });
        let rect = shown.response.rect;
        let strip = Rect::from_min_max(rect.min, pos2(rect.left() + 3.0, rect.bottom()));
        ui.painter().rect_filled(strip, CornerRadius { nw: 4, sw: 4, ne: 0, se: 0 }, bar);
    }

    fn content(&mut self, ui: &mut Ui, message: &Message) {
        let limit = vec2(ui.available_width().min(MAX_WIDTH), MAX_HEIGHT);
        let link_only = message.embeds.len() == 1
            && matches!(message.embeds[0].kind.as_str(), "gifv" | "image")
            && self.settings.images
            && message.embeds[0].url.as_deref() == Some(message.content.trim());
        if !message.content.is_empty() && !link_only {
            self.text(ui, &message.content, message.id, message.edited_timestamp.is_some());
        }
        for file in &message.attachments {
            self.attachment(ui, file, limit);
        }
        let plain = |embed: &&Embed| matches!(embed.kind.as_str(), "gifv" | "image") || message.author.bot;
        for embed in message.embeds.iter().filter(|embed| self.settings.previews || plain(embed)) {
            self.embed(ui, embed, message.id, limit);
        }
        for sticker in &message.sticker_items {
            if sticker.format_type == 3 {
                ui.label(RichText::new(format!("[Sticker: {}]", sticker.name)).weak());
            } else {
                let kind = if sticker.format_type == 4 { "gif" } else { "png" };
                let url = format!("https://media.discordapp.net/stickers/{}.{kind}", sticker.id);
                self.picture(ui, &url, Vec2::splat(140.0), sticker.format_type != 1).on_hover_text(&sticker.name);
            }
        }
        for snapshot in &message.message_snapshots {
            ui.label(RichText::new("↪ Forwarded").small().weak());
            let mut inner = (*snapshot.message).clone();
            inner.message_snapshots.clear();
            self.content(ui, &inner);
        }
    }

    fn reactions(&mut self, ui: &mut Ui, message: &Message) {
        if message.reactions.is_empty() {
            return;
        }
        ui.horizontal_wrapped(|ui| {
            ui.spacing_mut().item_spacing = vec2(4.0, 4.0);
            for (index, reaction) in message.reactions.iter().enumerate() {
                let stroke = Stroke::new(1.0, if reaction.me { self.colors.link } else { self.colors.line });
                let fill = if reaction.me { self.colors.link.gamma_multiply(0.18) } else { self.colors.panel };
                let frame = Frame::new().fill(fill).stroke(stroke).corner_radius(CornerRadius::same(4));
                let shown = frame.inner_margin(egui::Margin::symmetric(6, 2)).show(ui, |ui| {
                    ui.horizontal(|ui| {
                        self.any_emoji(ui, &reaction.emoji, 16.0);
                        ui.add(Label::new(RichText::new(reaction.count.to_string()).size(12.5)).selectable(false));
                    });
                });
                let id = ui.scope_id().with(("reaction", message.id, index));
                let response = ui.interact(shown.response.rect, id, Sense::click());
                if response.on_hover_cursor(CursorIcon::PointingHand).clicked() {
                    let (channel, emoji) = (message.channel_id, reaction.emoji.clone());
                    self.actions.push(Action::React { channel, message: message.id, emoji, add: !reaction.me });
                }
            }
        });
    }

    fn name(&self, user: &User) -> String {
        self.store.name_in(self.guild, user.id).unwrap_or_else(|| user.display().to_owned())
    }

    pub fn author_color(&self, user: Id) -> Color32 {
        let color = self.store.color_in(self.guild, user);
        color.map_or(self.colors.strong, |color| theme::readable(color, self.settings.theme.is_light()))
    }

    pub fn message(&mut self, ui: &mut Ui, message: &Message, grouped: bool, tools: bool, selected: bool) {
        let mentioned = self.store.mentions_me(message);
        let full = ui.max_rect();
        let background = ui.painter().add(egui::Shape::Noop);
        let avatar = self.settings.avatar_size.clamp(16.0, 64.0);
        let gutter = if self.settings.avatars { avatar + 10.0 } else { 4.0 };
        let padding = self.settings.spacing.clamp(0.0, 40.0);
        if self.settings.ignored.contains(&message.author.id) {
            ui.horizontal(|ui| {
                ui.add_space(gutter + 6.0);
                ui.label(RichText::new(format!("Ignored message from {}", self.name(&message.author))).small().weak())
                    .context_menu(|ui| self.person_menu(ui, message.author.id));
            });
            return;
        }
        if !grouped {
            ui.painter().hline(full.x_range(), full.top(), Stroke::new(1.0, self.colors.line));
        }
        ui.add_space(if grouped { 1.0 } else { 5.0 + padding });
        if let Some(original) = &message.referenced_message
            && message.kind == 19
        {
            ui.horizontal(|ui| {
                ui.add_space(gutter + 6.0);
                let name = self.name(&original.author);
                let line = original.content.lines().next().unwrap_or_default();
                let line = if line.is_empty() { "an attachment" } else { line };
                ui.add(Label::new(RichText::new(format!("↱ {name}: {line}")).small().weak()).truncate());
            });
        }
        ui.horizontal_top(|ui| {
            ui.spacing_mut().item_spacing.x = 0.0;
            ui.add_space(6.0);
            if self.settings.avatars {
                if grouped {
                    ui.add_space(gutter);
                } else {
                    let color = self.colors.raised;
                    let response = round_image(ui, self.media, &message.author.avatar_url(), avatar, color);
                    let user = message.author.id;
                    response.context_menu(|ui| self.person_menu(ui, user));
                    ui.add_space(gutter - avatar);
                }
            } else {
                ui.add_space(gutter);
            }
            ui.vertical(|ui| {
                let aside = if self.settings.every_time { 74.0 } else { 14.0 };
                let header = ui.available_width() - 14.0;
                ui.set_max_width((ui.available_width() - aside).max(80.0));
                ui.spacing_mut().item_spacing = vec2(6.0, 3.0);
                if !grouped {
                    ui.horizontal(|ui| {
                        ui.set_max_width(header);
                        if self.settings.status_in_chat {
                            let (rect, _) = ui.allocate_exact_size(Vec2::splat(9.0), Sense::hover());
                            let color = theme::status(self.store.status(message.author.id), &self.colors);
                            ui.painter().circle_filled(rect.center(), 4.0, color);
                        }
                        let name = RichText::new(self.name(&message.author)).color(self.author_color(message.author.id)).strong();
                        let response = ui.add(Label::new(name).sense(Sense::click()));
                        let user = message.author.id;
                        response.context_menu(|ui| self.person_menu(ui, user));
                        if message.author.bot {
                            ui.label(RichText::new("BOT").size(9.5).color(self.colors.link));
                        }
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                            let time = local(message.unix_millis());
                            ui.label(RichText::new(when(time)).small().weak())
                                .on_hover_text(time.format("%A, %e %B %Y %H:%M:%S").to_string());
                        });
                    });
                }
                match message.system_text() {
                    Some(text) => {
                        ui.label(RichText::new(text).italics().weak());
                    }
                    None => self.content(ui, message),
                }
                self.reactions(ui, message);
            });
        });
        ui.add_space(3.0);
        if grouped && self.settings.every_time {
            let text = when(local(message.unix_millis()));
            let spot = pos2(full.right() - 14.0, full.top() + 4.0);
            ui.painter().text(spot, Align2::RIGHT_TOP, text, FontId::proportional(11.5), self.colors.weak);
        }
        let area = Rect::from_min_max(full.min, pos2(full.right(), ui.min_rect().bottom()));
        let hovered = ui.rect_contains_pointer(area);
        let fill = match (mentioned, hovered) {
            (true, _) => Some(self.colors.mention),
            (false, true) => Some(self.colors.hover.gamma_multiply(0.55)),
            _ => None,
        };
        if let Some(fill) = fill {
            ui.painter().set(background, egui::Shape::rect_filled(area, CornerRadius::ZERO, fill));
        }
        if tools && selected {
            let edge = Rect::from_min_max(area.min, pos2(area.left() + 3.0, area.bottom()));
            ui.painter().rect_filled(edge, CornerRadius::ZERO, self.colors.badge);
        }
        if tools && hovered {
            self.tools(ui, message, area);
            let (click, menu, spot) = ui.input(|input| {
                (input.pointer.primary_clicked(), input.pointer.secondary_clicked(), input.pointer.interact_pos())
            });
            if click {
                self.actions.push(Action::Select { channel: message.channel_id, message: message.id });
            }
            if let Some(spot) = spot.filter(|_| menu && !egui::Popup::is_any_open(ui.ctx())) {
                self.actions.push(Action::Menu(message.clone(), spot));
            }
        }
    }

    fn tools(&mut self, ui: &mut Ui, message: &Message, area: Rect) {
        let mine = message.author.id == self.store.me.id;
        let mut buttons = vec![("😀", "Add a reaction", Action::PickEmoji(Some((message.channel_id, message.id))))];
        if self.store.can_send(message.channel_id) {
            buttons.push(("↩", "Reply", Action::Reply(message.clone())));
        }
        if mine && message.system_text().is_none() {
            buttons.push(("✏", "Edit", Action::Edit(message.clone())));
        }
        if !message.content.is_empty() {
            buttons.push(("📋", "Copy text", Action::Copy(message.content.clone())));
        }
        if mine || self.guild.is_some() && self.store.can(message.channel_id, MANAGE_MESSAGES) {
            buttons.push(("🗑", "Delete", Action::AskDelete(message.clone())));
        }
        let size = 24.0;
        let width = size * buttons.len() as f32;
        let place = Rect::from_min_size(pos2(area.right() - width - 12.0, area.top() + 1.0), vec2(width, size));
        ui.painter().rect_filled(place.expand(1.0), CornerRadius::same(4), self.colors.raised);
        for (index, (icon, tip, action)) in buttons.into_iter().enumerate() {
            let rect = Rect::from_min_size(place.min + vec2(size * index as f32, 0.0), Vec2::splat(size));
            let response = ui.interact(rect, ui.scope_id().with(("tool", message.id, index)), Sense::click()).on_hover_text(tip);
            if response.hovered() {
                ui.painter().rect_filled(rect, CornerRadius::same(4), self.colors.selected);
            }
            ui.painter().text(rect.center(), Align2::CENTER_CENTER, icon, FontId::proportional(14.0), self.colors.text);
            if response.clicked() {
                self.actions.push(action);
            }
        }
    }

    pub fn person_menu(&mut self, ui: &mut Ui, user: Id) {
        let me = user == self.store.me.id;
        if !me && ui.button("Direct message").clicked() {
            self.actions.push(Action::Person(user));
        }
        if let Some(person) = self.store.users.get(&user) {
            if ui.button(format!("Copy username ({})", person.username)).clicked() {
                ui.ctx().copy_text(person.username.clone());
            }
            if ui.button("View avatar").clicked() {
                let url = person.avatar_url().replace("size=64", "size=512");
                self.actions.push(Action::Preview { url, width: 512, height: 512 });
            }
        }
        ui.separator();
        if ui.button("Name override…").clicked() {
            self.actions.push(Action::Name(Naming::Person(user)));
        }
        if !me {
            let ignored = self.settings.ignored.contains(&user);
            if ui.button(if ignored { "Stop ignoring messages" } else { "Ignore messages" }).clicked() {
                self.actions.push(Action::Ignore(user));
            }
        }
        match self.store.relations.get(&user) {
            Some(1) if ui.button("Remove friend…").clicked() => self.actions.push(Action::Ask(Ask::Unfriend(user))),
            Some(3) if ui.button("Accept friend request").clicked() => self.actions.push(Action::Accept(user)),
            _ => {}
        }
        ui.menu_button("Advanced", |ui| advanced(ui, "user", user));
    }
}

pub fn created(id: Id) -> String {
    local((id >> 22) as i64 + 1_420_070_400_000).format("%e %B %Y").to_string().trim().to_owned()
}

pub fn advanced(ui: &mut Ui, kind: &str, id: Id) {
    if ui.button(format!("Copy {kind} ID: {id}")).clicked() {
        ui.ctx().copy_text(id.to_string());
    }
    ui.label(RichText::new(format!("Created {}", created(id))).small().weak());
}
