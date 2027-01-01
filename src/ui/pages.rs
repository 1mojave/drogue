use eframe::egui::{
    self, Align, Align2, Button, Context, CornerRadius, FontId, Frame, Key, Label, Layout, Modal, Modifiers, Pos2, Rect,
    RichText, ScrollArea, Sense, Slider, TextEdit, Ui, Vec2, pos2, vec2,
};

use super::message::{advanced, created, round_image};
use super::sidebar::elide;
use super::theme;
use super::{Action, App};
use crate::model::*;
use crate::net::Command;
use crate::settings::{Folder, Moving, Page, Place, Theme};
use crate::store::MANAGE_MESSAGES;

#[derive(Clone, Debug)]
pub struct Alert {
    pub place: Place,
    pub title: String,
    pub body: String,
    pub message: Id,
}

#[derive(Clone, Copy, Debug)]
pub enum Ask {
    LeaveGuild(Id),
    LeaveGroup(Id),
    Unfriend(Id),
    DropFolder(usize),
}

#[derive(Clone, Copy, Debug)]
pub enum Naming {
    Folder(Option<usize>, Option<Id>),
    Person(Id),
}

const STATUSES: [(&str, &str); 4] =
    [("online", "Online"), ("idle", "Idle"), ("dnd", "Do Not Disturb"), ("invisible", "Invisible")];

fn shortcut(ui: &mut Ui, text: &str, keys: &str) -> bool {
    ui.add(Button::new(text).shortcut_text(keys)).clicked()
}

impl App {
    pub fn menu(&mut self, ui: &mut Ui) {
        egui::MenuBar::new().ui(ui, |ui| {
            ui.menu_button("View", |ui| {
                ui.add_enabled_ui(self.ready, |ui| {
                    if shortcut(ui, "New tab", "Ctrl+T") {
                        self.actions.push(Action::NewTab);
                    }
                    if shortcut(ui, "Notifications", "Ctrl+D") {
                        self.actions.push(Action::Visit(Page::Notifications));
                    }
                    if shortcut(ui, "Friends", "Ctrl+G") {
                        self.actions.push(Action::Visit(Page::Friends));
                    }
                    if shortcut(ui, "Mentions", "Ctrl+Shift+2") {
                        self.actions.push(Action::Mentions);
                    }
                    if ui.button("Mark all servers as read").clicked() {
                        self.actions.extend(self.store.guilds.keys().map(|id| Action::ReadGuild(*id)));
                    }
                });
                ui.separator();
                ui.checkbox(&mut self.settings.sidebar, "Show sidebar (Alt+0)");
                ui.checkbox(&mut self.settings.members, "Show users list (Ctrl+U)");
                ui.checkbox(&mut self.settings.status_bar, "Show status bar");
            });
            ui.menu_button("Account", |ui| {
                if self.signed {
                    ui.label(RichText::new(self.store.me.display()).strong());
                    self.status_choices(ui);
                    ui.separator();
                    if ui.button("Sign out").clicked() {
                        self.sign_out();
                    }
                } else {
                    ui.label("Not signed in");
                }
            });
            ui.menu_button("Tools", |ui| {
                if ui.add_enabled(self.ready, Button::new("Jump to…").shortcut_text("Ctrl+K")).clicked() {
                    self.switcher = Some((String::new(), 0));
                }
                if ui.button("Preferences").clicked() {
                    self.show_settings = true;
                }
            });
            ui.menu_button("Help", |ui| {
                if ui.button("About Pullcord").clicked() {
                    self.show_about = true;
                }
            });
        });
    }

    fn status_choices(&mut self, ui: &mut Ui) {
        for (status, name) in STATUSES {
            if ui.selectable_label(self.own_status() == status, name).clicked() {
                self.settings.presence = Some(status.to_owned());
                self.away = false;
                self.set_status(status.to_owned(), false);
            }
        }
    }

    pub fn status_line(&mut self, ui: &mut Ui) {
        ui.horizontal(|ui| {
            ui.label(RichText::new(if self.signed { self.status } else { "Signed out" }).small().weak());
            ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
                if !self.ready {
                    return;
                }
                let status = self.own_status().to_owned();
                let name = RichText::new(self.store.me.display()).small();
                ui.menu_button(name, |ui| self.status_choices(ui));
                let (rect, _) = ui.allocate_exact_size(Vec2::splat(9.0), Sense::hover());
                ui.painter().circle_filled(rect.center(), 4.0, theme::status(&status, &self.colors));
            });
        });
    }

    pub fn settings_window(&mut self, ctx: &Context) {
        let mut open = self.show_settings;
        let before = self.settings.clone();
        let settings = &mut self.settings;
        egui::Window::new("Preferences").open(&mut open).resizable(false).collapsible(false).show(ctx, |ui| {
            ui.set_width(400.0);
            let height = (ctx.content_rect().height() - 110.0).clamp(160.0, 680.0);
            let area = ScrollArea::vertical().auto_shrink([false, true]).max_height(height).min_scrolled_height(height);
            area.show(ui, |ui| {
                ui.strong("Style");
                ui.horizontal(|ui| {
                    ui.label("Theme");
                    let name = Theme::ALL.iter().find(|(theme, _)| *theme == settings.theme).map_or("", |(_, name)| name);
                    egui::ComboBox::from_id_salt("theme").selected_text(name).width(170.0).show_ui(ui, |ui| {
                        for (theme, name) in Theme::ALL {
                            ui.selectable_value(&mut settings.theme, theme, name);
                        }
                    });
                });
                ui.horizontal(|ui| {
                    ui.label("Size");
                    for (scale, name) in [(0.85, "Small"), (1.0, "Normal"), (1.2, "Large"), (1.5, "Huge")] {
                        ui.selectable_value(&mut settings.scale, scale, name);
                    }
                });
                ui.add_space(8.0);
                ui.strong("Chat");
                ui.checkbox(&mut settings.images, "Show images and GIFs");
                ui.horizontal(|ui| {
                    ui.label("Play GIFs");
                    ui.selectable_value(&mut settings.moving, Moving::Always, "Always");
                    ui.selectable_value(&mut settings.moving, Moving::Hover, "When pointed at");
                });
                ui.checkbox(&mut settings.previews, "Show link previews");
                ui.checkbox(&mut settings.nicknames, "Show nicknames");
                ui.checkbox(&mut settings.status_in_chat, "Show user status next to names");
                ui.checkbox(&mut settings.every_time, "Show the time on every message");
                ui.checkbox(&mut settings.show_typing, "Show when users are typing");
                ui.checkbox(&mut settings.code_return, "Return makes a new line inside code blocks");
                ui.checkbox(&mut settings.avatars, "Show avatars in chat");
                ui.add(Slider::new(&mut settings.avatar_size, 16.0..=64.0).step_by(2.0).text("Avatar size"));
                ui.add(Slider::new(&mut settings.spacing, 0.0..=24.0).step_by(1.0).text("Extra message spacing"));
                ui.add(Slider::new(&mut settings.scroll_speed, 0.25..=5.0).step_by(0.25).text("Scrolling speed"));
                ui.add_space(8.0);
                ui.strong("Tabs and window");
                ui.checkbox(&mut settings.restore_tabs, "Restore tabs from previous session");
                ui.checkbox(&mut settings.reuse_tabs, "Avoid creating redundant tabs");
                ui.checkbox(&mut settings.close_buttons, "Show close button on tabs");
                ui.checkbox(&mut settings.sidebar, "Show sidebar");
                ui.checkbox(&mut settings.members, "Show users list");
                ui.checkbox(&mut settings.status_bar, "Show status bar");
                ui.add_space(8.0);
                ui.strong("Notifications and privacy");
                ui.checkbox(&mut settings.notifications, "Desktop notifications");
                ui.checkbox(&mut settings.friend_alerts, "Notify on incoming friend requests");
                ui.checkbox(&mut settings.send_typing, "Report typing status to servers");
                ui.checkbox(&mut settings.auto_idle, "Show me as idle after 5 minutes away");
            });
        });
        self.show_settings = open;
        if before != self.settings {
            self.views.values_mut().for_each(|view| view.heights.clear());
        }
        let mut open = self.show_about;
        egui::Window::new("About Pullcord").open(&mut open).resizable(false).collapsible(false).show(ctx, |ui| {
            ui.label(format!("Pullcord {}", env!("CARGO_PKG_VERSION")));
            ui.label("An independent client. Not made or approved by Discord.");
        });
        self.show_about = open;
    }

    pub fn step_buttons(&mut self, ui: &mut Ui) {
        let tab = self.settings.tabs.get(self.settings.active);
        let can = [true, false].map(|back| tab.is_some_and(|tab| tab.can_step(back)));
        for (back, tip, enabled) in [(true, "Back (Alt+Left)", can[0]), (false, "Forward (Alt+Right)", can[1])] {
            let (rect, response) = ui.allocate_exact_size(Vec2::splat(20.0), if enabled { Sense::click() } else { Sense::hover() });
            let color = match (enabled, response.hovered()) {
                (false, _) => self.colors.line,
                (true, true) => self.colors.strong,
                _ => self.colors.text,
            };
            let way = if back { 1.0 } else { -1.0 };
            let points = [vec2(3.0 * way, -6.0), vec2(-3.0 * way, 0.0), vec2(3.0 * way, 6.0)].map(|step| rect.center() + step);
            ui.painter().line(points.to_vec(), egui::Stroke::new(2.0, color));
            if response.on_hover_text(tip).clicked() {
                self.actions.push(Action::Step(back));
            }
        }
    }

    fn page_head(&mut self, ui: &mut Ui, title: &str, extra: impl FnOnce(&mut Self, &mut Ui)) {
        Frame::new().fill(self.colors.raised).inner_margin(egui::Margin::symmetric(10, 5)).show(ui, |ui| {
            ui.horizontal(|ui| {
                self.step_buttons(ui);
                ui.label(RichText::new(title).strong());
                ui.with_layout(Layout::right_to_left(Align::Center), |ui| extra(self, ui));
            });
        });
    }

    fn wide_row(&self, ui: &mut Ui, height: f32) -> (Rect, egui::Response) {
        let (rect, response) = ui.allocate_exact_size(vec2(ui.available_width(), height), Sense::click());
        if response.hovered() {
            ui.painter().rect_filled(rect, CornerRadius::ZERO, self.colors.hover);
        }
        ui.painter().hline(rect.x_range(), rect.bottom(), egui::Stroke::new(1.0, self.colors.line));
        (rect, response)
    }

    pub fn alerts_page(&mut self, ui: &mut Ui) {
        self.page_head(ui, "Notifications", |app, ui| {
            if ui.add_enabled(!app.alerts.is_empty(), Button::new("Dismiss all")).clicked() {
                app.actions.push(Action::Dismiss(None));
            }
        });
        if self.alerts.is_empty() {
            ui.centered_and_justified(|ui| ui.label(RichText::new("Nothing new").weak()));
            return;
        }
        ScrollArea::vertical().id_salt("alerts").auto_shrink(false).show(ui, |ui| {
            ui.spacing_mut().item_spacing.y = 0.0;
            for (at, alert) in self.alerts.iter().enumerate() {
                let (rect, response) = self.wide_row(ui, 46.0);
                let width = rect.width() - 24.0;
                let title = elide(ui, &alert.title, FontId::proportional(13.5), self.colors.strong, width - 90.0);
                ui.painter().galley(rect.min + vec2(12.0, 5.0), title, self.colors.strong);
                let body = elide(ui, &alert.body, FontId::proportional(13.0), self.colors.weak, width);
                ui.painter().galley(rect.min + vec2(12.0, 24.0), body, self.colors.weak);
                if alert.message != 0 {
                    let time = super::message::when(super::message::local((alert.message >> 22) as i64 + 1_420_070_400_000));
                    let spot = rect.right_top() + vec2(-12.0, 6.0);
                    ui.painter().text(spot, Align2::RIGHT_TOP, time, FontId::proportional(11.5), self.colors.weak);
                }
                if response.clicked() {
                    self.actions.push(match alert.place {
                        Place::Channel(id) => Action::OpenTab(id),
                        Place::Page(page) => Action::Visit(page),
                    });
                }
                response.context_menu(|ui| {
                    if ui.button("Dismiss").clicked() {
                        self.actions.push(Action::Dismiss(Some(at)));
                    }
                });
            }
        });
    }

    pub fn friends_page(&mut self, ui: &mut Ui) {
        self.page_head(ui, "Friends", |app, ui| {
            for (at, name) in [(2, "Pending"), (1, "All"), (0, "Online")] {
                ui.selectable_value(&mut app.friends, at, name);
            }
        });
        let mut people = self.store.related(if self.friends == 2 { &[3, 4] } else { &[1] });
        if self.friends == 0 {
            people.retain(|id| !matches!(self.store.status(*id), "offline" | "invisible"));
        }
        if people.is_empty() {
            ui.centered_and_justified(|ui| ui.label(RichText::new("Nobody here right now").weak()));
            return;
        }
        ScrollArea::vertical().id_salt("friends").auto_shrink(false).show_rows(ui, 36.0, people.len(), |ui, range| {
            ui.spacing_mut().item_spacing.y = 0.0;
            for user in people[range].iter().copied() {
                let (rect, response) = self.wide_row(ui, 36.0);
                let avatar = self.store.users.get(&user).map(User::avatar_url).unwrap_or_default();
                let place = Rect::from_min_size(rect.min + vec2(12.0, 6.0), Vec2::splat(24.0));
                let mut inner = ui.new_child(egui::UiBuilder::new().max_rect(place));
                round_image(&mut inner, &mut self.media, &avatar, 24.0, self.colors.raised);
                let status = self.store.status(user);
                let spot = place.right_bottom() - vec2(3.0, 3.0);
                ui.painter().circle_filled(spot, 5.5, self.colors.base);
                ui.painter().circle_filled(spot, 4.0, theme::status(status, &self.colors));
                let name = self.store.name_in(None, user).unwrap_or_else(|| "Unknown".into());
                let name = elide(ui, &name, FontId::proportional(14.0), self.colors.text, rect.width() - 220.0);
                ui.painter().galley(pos2(rect.left() + 46.0, rect.center().y - name.size().y / 2.0), name, self.colors.text);
                let kind = self.store.relations.get(&user).copied().unwrap_or_default();
                let note = match kind {
                    3 => "Wants to be friends",
                    4 => "Request sent",
                    _ => STATUSES.iter().find(|(key, _)| *key == status).map_or("Offline", |(_, name)| name),
                };
                let mut edge = rect.right() - 12.0;
                if kind == 3 {
                    let size = vec2(64.0, 24.0);
                    for (text, action) in [("Decline", Action::Ask(Ask::Unfriend(user))), ("Accept", Action::Accept(user))] {
                        let spot = Rect::from_min_size(pos2(edge - size.x, rect.center().y - size.y / 2.0), size);
                        let mut inner = ui.new_child(egui::UiBuilder::new().id_salt((user, text)).max_rect(spot));
                        if inner.add_sized(size, Button::new(text)).clicked() {
                            self.actions.push(action);
                        }
                        edge -= size.x + 6.0;
                    }
                }
                ui.painter().text(pos2(edge, rect.center().y), Align2::RIGHT_CENTER, note, FontId::proportional(12.0), self.colors.weak);
                if response.double_clicked() && kind == 1 {
                    self.actions.push(Action::Person(user));
                }
                response.context_menu(|ui| self.paint(None).person_menu(ui, user));
            }
        });
    }

    pub fn message_menu(&mut self, ctx: &Context) {
        let Some((message, at)) = self.menu_for.take() else { return };
        let mine = message.author.id == self.store.me.id;
        let plain = message.system_text().is_none();
        let guild = self.store.channels.get(&message.channel_id).and_then(|channel| channel.guild_id);
        let mut keep = true;
        let area = egui::Area::new(egui::Id::unique("message menu")).order(egui::Order::Foreground).fixed_pos(at);
        let shown = area.constrain(true).show(ctx, |ui| {
            Frame::menu(ui.style()).show(ui, |ui| {
                egui::containers::menu::menu_style(ui.style_mut());
                ui.with_layout(Layout::top_down_justified(Align::Min), |ui| {
                    ui.set_width(210.0);
                    let before = self.actions.len();
                    let mut copy = None;
                    if self.store.can_send(message.channel_id) {
                        if plain && shortcut(ui, "Reply", "Ctrl+R") {
                            self.actions.push(Action::Reply(message.clone()));
                        }
                        if plain && mine && shortcut(ui, "Edit message", "Ctrl+E") {
                            self.actions.push(Action::Edit(message.clone()));
                        }
                    }
                    if ui.button("Add reaction…").clicked() {
                        self.actions.push(Action::PickEmoji(Some((message.channel_id, message.id))));
                    }
                    if !message.content.is_empty() && ui.button("Copy text").clicked() {
                        copy = Some(message.content.clone());
                    }
                    if (mine || guild.is_some() && self.store.can(message.channel_id, MANAGE_MESSAGES))
                        && ui.button("Delete message…").clicked()
                    {
                        self.actions.push(Action::AskDelete(message.clone()));
                    }
                    ui.separator();
                    if ui.button("Copy link to message").clicked() {
                        let place = guild.map_or_else(|| "@me".to_owned(), |id| id.to_string());
                        copy = Some(format!("https://discord.com/channels/{place}/{}/{}", message.channel_id, message.id));
                    }
                    if ui.button("Copy message ID").clicked() {
                        copy = Some(message.id.to_string());
                    }
                    if let Some(text) = copy {
                        self.actions.push(Action::Copy(text));
                    }
                    keep = self.actions.len() == before;
                });
            });
        });
        let outside = ctx.input(|input| {
            let spot = input.pointer.interact_pos();
            input.pointer.any_pressed() && spot.is_some_and(|spot: Pos2| !shown.response.rect.contains(spot))
        });
        if keep && !outside && !ctx.input(|input| input.key_pressed(Key::Escape)) {
            self.menu_for = Some((message, at));
        }
    }

    pub fn dialogs(&mut self, ctx: &Context) {
        if let Some(ask) = self.ask {
            let person = |id: Id| self.store.name_in(None, id).unwrap_or_else(|| "this person".into());
            let (text, button) = match ask {
                Ask::LeaveGuild(id) => {
                    let name = self.store.guilds.get(&id).map_or("this server", |guild| guild.name.as_str());
                    (format!("Leave {name}? You'll need a new invite to come back."), "Leave")
                }
                Ask::LeaveGroup(id) => (format!("Leave the group \"{}\"?", self.store.title(id)), "Leave"),
                Ask::Unfriend(id) if self.store.relations.get(&id) == Some(&3) => {
                    (format!("Decline the friend request from {}?", person(id)), "Decline")
                }
                Ask::Unfriend(id) => (format!("Remove {} from your friends?", person(id)), "Remove"),
                Ask::DropFolder(at) => {
                    let name = self.settings.folders.get(at).map_or("this folder", |folder| folder.name.as_str());
                    (format!("Delete the bookmark folder \"{name}\"? The channels themselves aren't affected."), "Delete")
                }
            };
            let shown = Modal::new(egui::Id::unique("ask")).show(ctx, |ui| {
                ui.set_max_width(380.0);
                ui.add(Label::new(text).wrap());
                ui.add_space(6.0);
                ui.horizontal(|ui| {
                    let go = ui.button(RichText::new(button).color(self.colors.alert)).clicked();
                    (go, ui.button("Cancel").clicked())
                })
                .inner
            });
            if shown.inner.0 {
                match ask {
                    Ask::LeaveGuild(id) => self.command(Command::LeaveGuild(id)),
                    Ask::LeaveGroup(id) => self.command(Command::CloseChannel(id)),
                    Ask::Unfriend(id) => self.command(Command::Unfriend(id)),
                    Ask::DropFolder(at) => {
                        if at < self.settings.folders.len() {
                            self.settings.folders.remove(at);
                        }
                    }
                }
            }
            if shown.should_close() || shown.inner.0 || shown.inner.1 {
                self.ask = None;
            }
        }
        if let Some((naming, mut text)) = self.naming.take() {
            let title = match naming {
                Naming::Folder(None, _) => "New bookmark folder",
                Naming::Folder(Some(_), _) => "Rename bookmark folder",
                Naming::Person(_) => "Name override (only you see this; leave empty to remove it)",
            };
            let enter = ctx.input_mut(|input| input.consume_key(Modifiers::NONE, Key::Enter));
            let shown = Modal::new(egui::Id::unique("naming")).show(ctx, |ui| {
                ui.set_width(320.0);
                ui.label(title);
                ui.add(TextEdit::singleline(&mut text).char_limit(80).desired_width(f32::INFINITY)).request_focus();
                ui.add_space(6.0);
                ui.horizontal(|ui| (ui.button("Save").clicked(), ui.button("Cancel").clicked())).inner
            });
            if shown.inner.0 || enter {
                let text = text.trim().to_owned();
                match naming {
                    Naming::Person(user) if text.is_empty() => drop(self.settings.names.remove(&user)),
                    Naming::Person(user) => drop(self.settings.names.insert(user, text)),
                    Naming::Folder(_, _) if text.is_empty() => {}
                    Naming::Folder(Some(at), _) => {
                        if let Some(folder) = self.settings.folders.get_mut(at) {
                            folder.name = text;
                        }
                    }
                    Naming::Folder(None, channel) => {
                        let mut folder = Folder::new(&text);
                        folder.items.extend(channel);
                        self.settings.folders.push(folder);
                    }
                }
            } else if !shown.should_close() && !shown.inner.1 {
                self.naming = Some((naming, text));
            }
        }
        let Some(channel) = self.details.and_then(|id| self.store.channels.get(&id)) else { return };
        let mut open = true;
        let title = format!("{} properties", self.store.title(channel.id));
        egui::Window::new(title).id(egui::Id::unique("details")).open(&mut open).collapsible(false).resizable(false).show(ctx, |ui| {
            ui.set_width(340.0);
            if let Some(guild) = channel.guild_id.and_then(|id| self.store.guilds.get(&id)) {
                ui.label(format!("Server: {}", guild.name));
            }
            ui.label(format!("Created: {}", created(channel.id)));
            if !channel.topic.is_empty() {
                ui.separator();
                ui.add(Label::new(&channel.topic).wrap());
            }
            ui.separator();
            advanced(ui, "channel", channel.id);
        });
        if !open {
            self.details = None;
        }
    }
}
