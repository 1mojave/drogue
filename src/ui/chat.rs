use std::time::{Duration, Instant};

use eframe::egui::{
    self, Align2, CornerRadius, Event as Input, FontId, Frame, Key, KeyboardShortcut, Label, Modifiers, Panel, Rect,
    RichText, ScrollArea, Stroke, TextEdit, Ui, UiBuilder, pos2, vec2,
};

use super::message::local;
use super::{Action, App, SEND, View, read_file};
use crate::media;
use crate::model::*;
use crate::net::{Command, Upload};
use crate::store::Store;

const GROUP_GAP: i64 = 7 * 60 * 1000;
const LINE_HEIGHT: f32 = 24.0;

pub fn editable(store: &Store, guild: Option<Id>, text: &str) -> String {
    let mut shown = String::with_capacity(text.len());
    let mut rest = text;
    while let Some(at) = rest.find("<@") {
        shown.push_str(&rest[..at]);
        let tail = &rest[at..];
        let found = tail.find('>').and_then(|end| Some((end, store.users.get(&tail[2..end].parse().ok()?)?)));
        let (skip, name) = found.map_or((2, "<@".to_owned()), |(end, user)| (end + 1, format!("@{}", user.username)));
        shown.push_str(&name);
        rest = &tail[skip..];
    }
    shown.push_str(rest);
    if outgoing(store, guild, &shown) == text { shown } else { text.to_owned() }
}

pub fn outgoing(store: &Store, guild: Option<Id>, text: &str) -> String {
    let mut out = String::new();
    let mut rest = text;
    let mut boundary = true;
    let mut code = false;
    while let Some(first) = rest.chars().next() {
        if first == '`' {
            code = !code;
        }
        let word = |c: char| c.is_alphanumeric() || matches!(c, '_' | '.' | '-');
        let end = rest[first.len_utf8()..].find(|c| !word(c)).map_or(rest.len(), |at| at + first.len_utf8());
        if !code && first == ':' && rest[end..].starts_with(':') && end > 1 {
            let name = &rest[1..end];
            let own = guild.and_then(|id| store.guilds.get(&id));
            let mut all = own.into_iter().chain(store.guilds.values()).flat_map(|guild| &guild.emojis);
            if let Some(emoji) = all.find(|emoji| emoji.name == name) {
                let mark = if emoji.animated { "a" } else { "" };
                out.push_str(&format!("<{mark}:{name}:{}>", emoji.id.unwrap_or_default()));
                rest = &rest[end + 1..];
                boundary = true;
                continue;
            }
        }
        if !code && first == '@' && boundary {
            let name = rest[1..end].trim_end_matches('.');
            let known = store.users.values().find(|user| !name.is_empty() && user.username == name);
            if let Some(user) = known {
                out.push_str(&format!("<@{}>", user.id));
                rest = &rest[1 + name.len()..];
                boundary = false;
                continue;
            }
        }
        out.push(first);
        boundary = !first.is_alphanumeric();
        rest = &rest[first.len_utf8()..];
    }
    out
}

impl App {
    pub fn chat(&mut self, ui: &mut Ui, id: Id) {
        let Some(channel) = self.store.channels.get(&id) else { return };
        let (topic, guild) = (channel.topic.lines().next().unwrap_or_default().to_owned(), channel.guild_id);
        let line = Stroke::new(1.0, self.colors.line);
        let head = Panel::top("head").frame(Frame::new().fill(self.colors.raised).inner_margin(egui::Margin::symmetric(10, 5)));
        head.show(ui, |ui| {
            ui.horizontal(|ui| {
                self.step_buttons(ui);
                ui.label(RichText::new(self.store.title(id)).strong());
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    let view = self.views.entry(id).or_default();
                    let edit = TextEdit::singleline(&mut view.search).hint_text("Search").desired_width(130.0);
                    let response = ui.add(edit);
                    if response.lost_focus() && ui.input(|input| input.key_pressed(Key::Enter)) && !view.search.trim().is_empty() {
                        self.actions.push(Action::Search { channel: id, query: view.search.trim().to_owned() });
                    }
                    if ui.selectable_label(self.settings.members, "Users").on_hover_text("Users list (Ctrl+U)").clicked() {
                        self.settings.members = !self.settings.members;
                    }
                    if ui.button("📌").on_hover_text("Pinned messages").clicked() {
                        self.actions.push(Action::Pins(id));
                    }
                    ui.add(Label::new(RichText::new(&topic).small().weak()).truncate()).on_hover_text(&topic);
                });
            });
        });
        let foot = Panel::bottom("composer").frame(Frame::new().fill(self.colors.base).inner_margin(egui::Margin::symmetric(8, 6)));
        foot.show_separator_line(false).show(ui, |ui| self.composer(ui, id, guild));
        ui.painter().hline(ui.max_rect().x_range(), ui.max_rect().top(), line);
        self.log(ui, id, guild);
    }

    fn log(&mut self, ui: &mut Ui, id: Id, guild: Option<Id>) {
        let Some(mut log) = self.store.logs.remove(&id) else { return };
        let mut view = self.views.remove(&id).unwrap_or_default();
        if log.messages.is_empty() {
            let text = if log.loading { "Loading…" } else { "No messages here yet" };
            ui.centered_and_justified(|ui| ui.label(RichText::new(text).weak()));
        } else {
            let first = log.messages[0].id;
            let grown = view.first != 0 && first < view.first && view.anchor.is_some() && !view.bottom;
            view.first = first;
            let mut area = ScrollArea::vertical().id_salt(("log", id)).auto_shrink(false).stick_to_bottom(true).animated(false);
            if let Some(offset) = view.jump.take() {
                area = area.vertical_scroll_offset(offset.clamp(0.0, view.end));
            }
            let output = area.show_viewport(ui, |ui, visible| {
                let width = ui.available_width();
                if (view.width - width).abs() > 0.5 {
                    view.heights.clear();
                    view.width = width;
                }
                let origin = ui.max_rect().min;
                let mut y = 0.0;
                let mut anchor = None;
                let mut shift = None;
                let mut previous: Option<&Message> = None;
                for message in &log.messages {
                    let known = view.heights.get(&message.id).copied();
                    let near = |height: f32| y + height >= visible.top() - 100.0 && y <= visible.bottom() + 100.0;
                    let mark = |view: &View, y: f32| {
                        view.anchor.filter(|(id, _)| grown && *id == message.id).map(|(_, distance)| y - distance)
                    };
                    shift = shift.or_else(|| mark(&view, y));
                    if let Some(height) = known.filter(|height| !near(*height)) {
                        y += height;
                        previous = Some(message);
                        continue;
                    }
                    let time = local(message.unix_millis());
                    let new_day = previous.is_none_or(|old| local(old.unix_millis()).date_naive() != time.date_naive());
                    let fresh = view.fresh.is_some_and(|last| {
                        message.id > last && previous.is_none_or(|old| old.id <= last)
                    });
                    let grouped = !new_day
                        && !fresh
                        && message.referenced_message.is_none()
                        && previous.is_some_and(|old| {
                            old.author.id == message.author.id
                                && message.unix_millis() - old.unix_millis() < GROUP_GAP
                                && old.system_text().is_none()
                                && message.system_text().is_none()
                        });
                    let height = {
                        let lines = [new_day.then(|| time.format("%e %B %Y").to_string()), fresh.then(|| "New".to_owned())];
                        let top = pos2(origin.x, origin.y + y);
                        let mut offset = 0.0;
                        for (index, text) in lines.into_iter().enumerate() {
                            let Some(text) = text else { continue };
                            let color = if index == 0 { self.colors.weak } else { self.colors.alert };
                            let rule = if index == 0 { self.colors.line } else { self.colors.alert };
                            let middle = top.y + offset + LINE_HEIGHT / 2.0;
                            ui.painter().hline(top.x + 10.0..=top.x + width - 14.0, middle, Stroke::new(1.0, rule));
                            let text = ui.painter().layout_no_wrap(text.trim().to_owned(), FontId::proportional(11.5), color);
                            let place = Rect::from_center_size(pos2(top.x + width / 2.0, middle), text.size() + vec2(14.0, 0.0));
                            ui.painter().rect_filled(place, CornerRadius::ZERO, self.colors.base);
                            ui.painter().galley(place.min + vec2(7.0, 0.0), text, color);
                            offset += LINE_HEIGHT;
                        }
                        let rect = Rect::from_min_size(top + vec2(0.0, offset), vec2(width, 0.0));
                        let mut child = ui.new_child(UiBuilder::new().id_salt(message.id).max_rect(rect));
                        self.paint(guild).message(&mut child, message, grouped, true, view.selected == Some(message.id));
                        child.min_rect().height() + offset
                    };
                    view.heights.insert(message.id, height);
                    if anchor.is_none() && y + height > visible.top() {
                        anchor = Some((message.id, y - visible.top()));
                    }
                    y += height;
                    previous = Some(message);
                }
                ui.allocate_space(vec2(width, y + 6.0));
                view.end = (y + 6.0 - visible.height()).max(0.0);
                match shift {
                    Some(offset) => {
                        view.jump = Some(offset.max(0.0));
                        ui.ctx().request_discard("older messages were added");
                    }
                    None => view.anchor = anchor,
                }
            });
            let hidden = output.content_size.y - output.inner_rect.height() - output.state.clamped_offset().y;
            view.bottom = hidden < 24.0;
            view.offset = output.state.clamped_offset().y;
            view.page = output.inner_rect.height();
            if !self.covered() {
                let pressed = |key| ui.input_mut(|input| input.consume_key(Modifiers::NONE, key));
                if pressed(Key::PageUp) {
                    view.jump = Some(view.offset - view.page * 0.9);
                }
                if pressed(Key::PageDown) {
                    view.jump = Some(view.offset + view.page * 0.9);
                }
            }
            if output.state.clamped_offset().y < 400.0 && !log.loading && !log.complete && view.jump.is_none() {
                self.actions.push(Action::Older(id));
            }
            let focused = ui.input(|input| input.viewport().focused.unwrap_or(true));
            if view.bottom && focused && self.store.unread(id) {
                self.actions.push(Action::MarkRead(id));
            }
            if hidden > 500.0 {
                let place = Rect::from_center_size(output.inner_rect.center_bottom() - vec2(0.0, 24.0), vec2(150.0, 28.0));
                if ui.put(place, egui::Button::new("⬇ Newest messages")).clicked() {
                    view.jump = Some(view.end);
                }
            }
        }
        if view.heights.len() > log.messages.len() * 2 + 100 {
            let messages = &log.messages;
            view.heights.retain(|id, _| messages.binary_search_by_key(id, |message| message.id).is_ok());
        }
        log.messages.shrink_to(1024);
        self.store.logs.insert(id, log);
        self.views.insert(id, view);
    }

    fn collect_files(&mut self, ui: &Ui, id: Id) {
        let (dropped, pasted) = ui.input(|input| {
            let pasted: Vec<_> = input
                .events
                .iter()
                .filter_map(|event| if let Input::PasteImage(image) = event { Some(image.clone()) } else { None })
                .collect();
            (input.raw.dropped_files.clone(), pasted)
        });
        for file in dropped {
            match read_file(file.path()) {
                Some(file) => self.views.entry(id).or_default().files.push(file),
                None => self.notice("Couldn't attach that. Folders and files over 500 MB can't be sent."),
            }
        }
        for image in pasted {
            if let Some(bytes) = media::encode_png(&image) {
                self.views.entry(id).or_default().files.push(Upload { name: "pasted.png".into(), bytes });
            }
        }
    }

    fn composer(&mut self, ui: &mut Ui, id: Id, guild: Option<Id>) {
        let names: Vec<String> =
            self.store.now_typing(id).into_iter().filter_map(|user| self.store.name_in(guild, user)).collect();
        if !self.store.can_send(id) {
            ui.label(RichText::new("You can't send messages in this channel.").weak());
            return;
        }
        self.collect_files(ui, id);
        let mut view = self.views.remove(&id).unwrap_or_default();
        let mut cancel = false;
        let state = match (&view.reply, view.editing) {
            (_, Some(_)) => Some("Editing your message".to_owned()),
            (Some((_, name)), _) => Some(format!("Replying to {name}")),
            _ => None,
        };
        if let Some(state) = state {
            ui.horizontal(|ui| {
                ui.label(RichText::new(state).small().color(self.colors.link));
                cancel = ui.small_button("✕").on_hover_text("Cancel (Esc)").clicked();
            });
        }
        if !view.files.is_empty() {
            ui.horizontal_wrapped(|ui| {
                let mut remove = None;
                for (index, file) in view.files.iter().enumerate() {
                    if ui.button(format!("📎 {}  ✕", file.name)).on_hover_text("Remove").clicked() {
                        remove = Some(index);
                    }
                }
                if let Some(index) = remove {
                    view.files.remove(index);
                }
            });
        }
        let edit_id = ui.scope_id().with(("draft", id));
        let focused = ui.memory(|memory| memory.has_focus(edit_id));
        let mut complete = None;
        if focused {
            let suggestions = self.suggestions(&view.draft, guild);
            if !suggestions.is_empty() {
                let tab = ui.input_mut(|input| input.consume_key(Modifiers::NONE, Key::Tab));
                ui.horizontal_wrapped(|ui| {
                    for (index, (label, insert)) in suggestions.into_iter().enumerate() {
                        let text = if index == 0 { format!("{label}  (Tab)") } else { label };
                        if ui.small_button(text).clicked() || (tab && index == 0) {
                            complete = Some(insert);
                        }
                    }
                });
            }
        }
        let coding = self.settings.code_return && view.draft.matches("```").count() % 2 == 1;
        let send = focused && !coding && ui.input_mut(|input| input.consume_shortcut(&SEND));
        let changing = view.editing.is_some() || view.reply.is_some();
        let free = !self.covered() && self.menu_for.is_none() && !egui::Popup::is_any_open(ui.ctx());
        if changing && free && ui.input(|input| input.key_pressed(Key::Escape)) {
            cancel = true;
            view.focus = true;
        }
        let recall = focused && view.draft.is_empty() && ui.input(|input| input.key_pressed(Key::ArrowUp));
        ui.horizontal(|ui| {
            if ui.add(egui::Button::new("📎").min_size(vec2(26.0, 26.0))).on_hover_text("Attach files").clicked() {
                self.actions.push(Action::Attach(id));
            }
            let width = ui.available_width() - 84.0;
            let hint = format!("Message {}{}", if guild.is_some() { "#" } else { "" }, self.store.title(id));
            let edit = ScrollArea::vertical().id_salt("draft").max_height(170.0).min_scrolled_height(30.0).show(ui, |ui| {
                TextEdit::multiline(&mut view.draft)
                    .id(edit_id)
                    .hint_text(hint)
                    .desired_rows(1)
                    .desired_width(width)
                    .margin(egui::Margin::symmetric(8, 5))
                    .return_key(KeyboardShortcut::new(if coding { Modifiers::NONE } else { Modifiers::SHIFT }, Key::Enter))
                    .show(ui)
            });
            let mut edit = edit.inner;
            if let Some(insert) = complete {
                let start = view.draft.rfind(char::is_whitespace).map_or(0, |at| at + 1);
                view.draft.truncate(start);
                view.draft.push_str(&insert);
                view.focus = true;
            }
            if edit.response.changed() && !view.draft.is_empty() && view.editing.is_none() && self.settings.send_typing {
                let due = view.typed.is_none_or(|at| at.elapsed() > Duration::from_secs(8));
                if due {
                    view.typed = Some(Instant::now());
                    self.command(Command::Typing(id));
                }
            }
            if ui.memory(|memory| memory.focused().is_none()) && !self.covered() {
                let typed: String = ui.input(|input| {
                    let texts = input.events.iter().filter_map(|event| if let Input::Text(text) = event { Some(text.as_str()) } else { None });
                    texts.collect()
                });
                if !typed.is_empty() {
                    view.draft.push_str(&typed);
                    view.focus = true;
                }
            }
            if std::mem::take(&mut view.focus) {
                let end = egui::text::CCursor::new(view.draft.chars().count());
                edit.state.cursor.set_char_range(Some(egui::text::CCursorRange::one(end)));
                edit.state.store(ui.ctx(), edit_id);
                edit.response.request_focus();
            }
            if ui.button("GIF").on_hover_text("Favourites and search").clicked() {
                self.actions.push(Action::PickGif);
            }
            if ui.button("😀").on_hover_text("Emoji").clicked() {
                self.actions.push(Action::PickEmoji(None));
            }
        });
        let (rect, _) = ui.allocate_exact_size(vec2(ui.available_width(), 13.0), egui::Sense::hover());
        let typing = match names.as_slice() {
            _ if !self.settings.show_typing => String::new(),
            [] => String::new(),
            [one] => format!("{one} is typing…"),
            [one, two] => format!("{one} and {two} are typing…"),
            _ => "Several people are typing…".into(),
        };
        ui.painter().text(rect.left_center(), Align2::LEFT_CENTER, typing, FontId::proportional(11.0), self.colors.weak);
        if cancel {
            if view.editing.take().is_some() {
                view.draft.clear();
            }
            view.reply = None;
        }
        self.views.insert(id, view);
        if send {
            self.actions.push(Action::Submit(id));
        }
        if recall {
            let log = self.store.logs.get(&id);
            let mine = |message: &&Message| message.author.id == self.store.me.id && message.system_text().is_none();
            if let Some(last) = log.and_then(|log| log.messages.iter().rev().find(mine)) {
                self.actions.push(Action::Edit(last.clone()));
            }
        }
    }

    fn suggestions(&self, draft: &str, guild: Option<Id>) -> Vec<(String, String)> {
        let word = draft.rsplit(char::is_whitespace).next().unwrap_or_default();
        if let Some(part) = word.strip_prefix('@').filter(|part| !part.is_empty()) {
            let part = part.to_lowercase();
            let mut found: Vec<(String, String)> = self
                .store
                .users
                .values()
                .filter(|user| guild.is_none_or(|guild| self.store.members.contains_key(&(guild, user.id))))
                .filter(|user| user.username.starts_with(&part) || user.display().to_lowercase().starts_with(&part))
                .map(|user| (format!("{} (@{})", user.display(), user.username), format!("@{} ", user.username)))
                .collect();
            found.sort();
            found.truncate(6);
            return found;
        }
        if let Some(part) = word.strip_prefix(':').filter(|part| part.len() > 1 && !part.contains(':')) {
            let part = part.to_lowercase();
            let emojis = self.store.guilds.values().flat_map(|guild| &guild.emojis);
            let mut found: Vec<(String, String)> = emojis
                .filter(|emoji| emoji.name.to_lowercase().contains(&part))
                .map(|emoji| (format!(":{}:", emoji.name), format!(":{}: ", emoji.name)))
                .collect();
            found.sort();
            found.dedup();
            found.truncate(6);
            return found;
        }
        Vec::new()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn editing_shows_names_again() {
        let mut store = Store::default();
        store.users.insert(5, User { id: 5, username: "sam.k".into(), ..User::default() });
        assert_eq!(editable(&store, None, "hi <@5> and <@6>"), "hi @sam.k and <@6>");
        assert_eq!(editable(&store, None, "`<@5>` <@5>"), "`<@5>` <@5>");
        assert_eq!(editable(&store, None, "é <@ <@!5> <@>"), "é <@ <@!5> <@>");
        assert_eq!(editable(&store, None, "x<@5>"), "x<@5>");
    }

    #[test]
    fn turns_names_into_references() {
        let mut store = Store::default();
        store.users.insert(5, User { id: 5, username: "sam.k".into(), ..User::default() });
        let wow = Emoji { id: Some(9), name: "wow".into(), animated: true };
        store.guilds.insert(1, Guild { id: 1, emojis: vec![wow], ..Guild::default() });
        let send = |text: &str| outgoing(&store, Some(1), text);
        assert_eq!(send("hi @sam.k. ok"), "hi <@5>. ok");
        assert_eq!(send(":wow::wow:"), "<a:wow:9><a:wow:9>");
        assert_eq!(send("mail a@sam.k"), "mail a@sam.k");
        assert_eq!(send("`@sam.k :wow:`"), "`@sam.k :wow:`");
        assert_eq!(send("10:30:45 :nope: é: 👍"), "10:30:45 :nope: é: 👍");
    }
}
