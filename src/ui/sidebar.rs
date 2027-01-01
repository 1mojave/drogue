use eframe::egui::{
    self, Align2, Color32, CornerRadius, FontId, Frame, Image, Panel, Rect, Response, ScrollArea, Sense, Ui, Vec2, pos2,
    vec2,
};

use super::message::{advanced, round_image};
use super::pages::{Ask, Naming};
use super::theme;
use super::{Action, App};
use crate::media::Look;
use crate::model::*;
use crate::settings::{Page, Place};
use crate::store::Row;

struct Line<'a> {
    text: &'a str,
    indent: f32,
    selected: bool,
    strong: bool,
    mentions: u32,
    color: Option<Color32>,
}

pub fn elide(ui: &Ui, text: &str, font: FontId, color: Color32, width: f32) -> std::sync::Arc<egui::Galley> {
    let mut job = egui::text::LayoutJob::simple_singleline(text.replace('\n', " "), font, color);
    job.wrap = egui::text::TextWrapping::truncate_at_width(width.max(10.0));
    ui.painter().layout_job(job)
}

impl App {
    fn line(&self, ui: &mut Ui, line: &Line<'_>) -> Response {
        let (rect, response) = ui.allocate_exact_size(vec2(ui.available_width(), 23.0), Sense::click());
        if !ui.is_rect_visible(rect) {
            return response;
        }
        let colors = &self.colors;
        if line.selected || response.hovered() {
            let fill = if line.selected { colors.selected } else { colors.hover };
            ui.painter().rect_filled(rect, CornerRadius::same(3), fill);
        }
        let color = if line.strong || line.selected { colors.strong } else { line.color.unwrap_or(colors.weak) };
        let mut right = rect.right() - 6.0;
        if line.mentions > 0 {
            let text = line.mentions.min(99).to_string();
            let badge = Rect::from_min_max(pos2(right - 20.0, rect.center().y - 8.0), pos2(right, rect.center().y + 8.0));
            ui.painter().rect_filled(badge, CornerRadius::same(8), colors.badge);
            ui.painter().text(badge.center(), Align2::CENTER_CENTER, text, FontId::proportional(11.0), colors.badge_text);
            right -= 26.0;
        }
        let left = rect.left() + line.indent;
        let text = elide(ui, line.text, FontId::proportional(13.5), color, right - left);
        ui.painter().galley(pos2(left, rect.center().y - text.size().y / 2.0), text, color);
        if line.strong && !line.selected {
            ui.painter().circle_filled(pos2(rect.left() + 4.0, rect.center().y), 2.5, colors.strong);
        }
        response
    }

    fn channel_line(&mut self, ui: &mut Ui, id: Id, indent: f32, folder: Option<usize>) {
        let Some(channel) = self.store.channels.get(&id) else { return };
        let title = self.store.title(id);
        let mark = match channel.kind {
            1 | 3 => String::new(),
            5 => "📢 ".to_owned(),
            15 => "💬 ".to_owned(),
            10..=12 => "↳ ".to_owned(),
            _ => "# ".to_owned(),
        };
        let openable = channel.is_text();
        let response = self.line(ui, &Line {
            text: &format!("{mark}{title}"),
            indent: if channel.is_thread() { indent + 12.0 } else { indent },
            selected: self.active() == Some(id),
            strong: self.store.unread(id),
            mentions: self.store.mention_count(id),
            color: None,
        });
        if response.clicked() && openable {
            let apart = ui.input(|input| input.modifiers.command);
            self.actions.push(if apart { Action::OpenBehind(id) } else { Action::Open(id) });
        }
        if response.middle_clicked() && openable {
            self.actions.push(Action::OpenBehind(id));
        }
        response.context_menu(|ui| self.channel_menu(ui, id, folder));
    }

    fn channel_menu(&mut self, ui: &mut Ui, id: Id, folder: Option<usize>) {
        let Some(channel) = self.store.channels.get(&id) else { return };
        let (kind, guild) = (channel.kind, channel.guild_id);
        if channel.is_text() && ui.button("Open in new tab").clicked() {
            self.actions.push(Action::OpenTab(id));
        }
        if ui.button("Mark as read").clicked() {
            self.actions.push(Action::MarkRead(id));
        }
        let muted = self.store.muted.contains(&id);
        if ui.button(if muted { "Unmute" } else { "Mute" }).clicked() {
            self.actions.push(Action::Mute { guild, channel: Some(id), on: !muted });
        }
        ui.menu_button("Add bookmark", |ui| {
            for (at, folder) in self.settings.folders.iter().enumerate() {
                if ui.add_enabled(!folder.items.contains(&id), egui::Button::new(&folder.name)).clicked() {
                    self.actions.push(Action::Bookmark { folder: at, channel: id, add: true });
                }
            }
            if ui.button("New folder…").clicked() {
                self.actions.push(Action::Name(Naming::Folder(None, Some(id))));
            }
        });
        if let Some(at) = folder {
            ui.separator();
            for (text, up) in [("Move up", true), ("Move down", false)] {
                if ui.button(text).clicked() {
                    self.actions.push(Action::ShiftBookmark { folder: at, channel: id, up });
                }
            }
            if ui.button("Remove bookmark").clicked() {
                self.actions.push(Action::Bookmark { folder: at, channel: id, add: false });
            }
        }
        ui.separator();
        match kind {
            1 if ui.button("Close direct message").clicked() => self.command(crate::net::Command::CloseChannel(id)),
            3 if ui.button("Leave group chat…").clicked() => self.actions.push(Action::Ask(Ask::LeaveGroup(id))),
            _ => {}
        }
        if ui.button("Properties").clicked() {
            self.actions.push(Action::Details(id));
        }
        ui.menu_button("Advanced", |ui| advanced(ui, "channel", id));
    }

    fn guild_menu(&mut self, ui: &mut Ui, id: Id, name: &str) {
        if ui.button(format!("Mark {name} as read")).clicked() {
            self.actions.push(Action::ReadGuild(id));
        }
        let muted = self.store.muted.contains(&id);
        if ui.button(if muted { "Unmute" } else { "Mute" }).clicked() {
            self.actions.push(Action::Mute { guild: Some(id), channel: None, on: !muted });
        }
        ui.separator();
        let inside: Vec<Id> = self.store.guild_channels(id).into_iter().filter_map(|(category, _)| category).collect();
        if ui.button("Expand categories").clicked() {
            self.settings.shut_categories.retain(|known| !inside.contains(known));
        }
        if ui.button("Collapse categories").clicked() {
            self.settings.shut_categories.retain(|known| !inside.contains(known));
            self.settings.shut_categories.extend(inside);
        }
        if ui.button("Collapse all servers").clicked() {
            self.settings.open_guilds.clear();
        }
        ui.separator();
        if ui.button(format!("Leave {name}…")).clicked() {
            self.actions.push(Action::Ask(Ask::LeaveGuild(id)));
        }
        ui.menu_button("Advanced", |ui| advanced(ui, "server", id));
    }

    fn arrow(&self, ui: &Ui, spot: egui::Pos2, open: bool) {
        let corners = if open { [(-3.5, -2.0), (3.5, -2.0), (0.0, 2.5)] } else { [(-2.0, -3.5), (2.5, 0.0), (-2.0, 3.5)] };
        let points = corners.map(|(x, y)| spot + vec2(x, y)).to_vec();
        ui.painter().add(egui::Shape::convex_polygon(points, self.colors.weak, egui::Stroke::NONE));
    }

    fn section(&self, ui: &mut Ui, name: &str, open: bool, loud: bool) -> Response {
        ui.add_space(4.0);
        let (rect, response) = ui.allocate_exact_size(vec2(ui.available_width(), 18.0), Sense::click());
        if ui.is_rect_visible(rect) {
            self.arrow(ui, pos2(rect.left() + 14.0, rect.center().y), open);
            let color = if loud || response.hovered() { self.colors.strong } else { self.colors.weak };
            let text = elide(ui, name, FontId::proportional(10.5), color, rect.width() - 30.0);
            ui.painter().galley(pos2(rect.left() + 24.0, rect.center().y - text.size().y / 2.0), text, color);
        }
        response
    }

    fn bookmarks(&mut self, ui: &mut Ui) {
        let heading = self.section(ui, "BOOKMARKS", self.settings.bookmarks, false);
        if heading.clicked() {
            self.settings.bookmarks = !self.settings.bookmarks;
        }
        heading.context_menu(|ui| {
            if ui.button("New folder…").clicked() {
                self.actions.push(Action::Name(Naming::Folder(None, None)));
            }
            for (text, open) in [("Expand all", true), ("Collapse all", false)] {
                if ui.button(text).clicked() {
                    self.settings.folders.iter_mut().for_each(|folder| folder.open = open);
                }
            }
        });
        if !self.settings.bookmarks {
            return;
        }
        for at in 0..self.settings.folders.len() {
            let Some(folder) = self.settings.folders.get(at) else { continue };
            let (name, open, items) = (folder.name.clone(), folder.open, folder.items.clone());
            let (unread, mentions) = items.iter().fold((false, 0), |(unread, mentions), id| {
                (unread | self.store.unread(*id), mentions + self.store.mention_count(*id))
            });
            let response = self.line(ui, &Line {
                text: &name,
                indent: 28.0,
                selected: false,
                strong: unread && !open,
                mentions: if open { 0 } else { mentions },
                color: Some(self.colors.text),
            });
            self.arrow(ui, pos2(response.rect.left() + 14.0, response.rect.center().y), open);
            if response.clicked() {
                self.settings.folders[at].open = !open;
            }
            response.context_menu(|ui| {
                if ui.button("Rename…").clicked() {
                    self.actions.push(Action::Name(Naming::Folder(Some(at), None)));
                }
                if ui.button("New folder…").clicked() {
                    self.actions.push(Action::Name(Naming::Folder(None, None)));
                }
                if ui.button(format!("Delete {name}…")).clicked() {
                    self.actions.push(Action::Ask(Ask::DropFolder(at)));
                }
            });
            if open {
                ui.push_id(("folder", at), |ui| {
                    for id in items {
                        self.channel_line(ui, id, 36.0, Some(at));
                    }
                });
            }
        }
    }

    fn header(&mut self, ui: &mut Ui, id: Id, name: &str, icon: Option<String>) -> bool {
        let open = self.settings.open_guilds.contains(&id);
        let channels = self.store.channels.values().filter(|channel| {
            if id == 0 { channel.is_dm() } else { channel.guild_id == Some(id) }
        });
        let (mut unread, mut mentions) = (false, 0);
        for channel in channels {
            unread |= channel.is_text() && self.store.unread(channel.id);
            mentions += self.store.mention_count(channel.id);
        }
        unread &= !self.store.muted.contains(&id) || id == 0;
        let response = self.line(ui, &Line {
            text: name,
            indent: 48.0,
            selected: false,
            strong: unread && !open,
            mentions: if open { 0 } else { mentions },
            color: Some(self.colors.text),
        });
        let rect = response.rect;
        if ui.is_rect_visible(rect) {
            self.arrow(ui, pos2(rect.left() + 14.0, rect.center().y), open);
            let place = Rect::from_center_size(pos2(rect.left() + 33.0, rect.center().y), Vec2::splat(18.0));
            let texture = icon.map(|url| self.media.get(ui.ctx(), &url, false));
            if let Some(Look::Ready(texture)) = texture {
                Image::from_texture(&texture).corner_radius(CornerRadius::same(4)).paint_at(ui, place);
            } else {
                ui.painter().rect_filled(place, CornerRadius::same(4), self.colors.raised);
                let letter = if id == 0 { "✉".to_owned() } else { name.chars().next().unwrap_or('?').to_string() };
                ui.painter().text(place.center(), Align2::CENTER_CENTER, letter, FontId::proportional(11.0), self.colors.text);
            }
        }
        if id != 0 {
            response.context_menu(|ui| self.guild_menu(ui, id, name));
        }
        if response.clicked() {
            if open {
                self.settings.open_guilds.retain(|known| *known != id);
            } else {
                self.settings.open_guilds.push(id);
            }
            return !open;
        }
        open
    }

    pub fn sidebar(&mut self, ui: &mut Ui) {
        let frame = Frame::new().fill(self.colors.panel).inner_margin(egui::Margin::symmetric(4, 4));
        Panel::left("sidebar").frame(frame).default_size(235.0).min_size(150.0).max_size(420.0).show(ui, |ui| {
            ScrollArea::vertical().id_salt("sidebar").auto_shrink(false).show(ui, |ui| {
                ui.spacing_mut().item_spacing.y = 1.0;
                for (page, name, count) in [
                    (Page::Notifications, "Notifications", self.alerts.len()),
                    (Page::Friends, "Friends", self.store.related(&[3]).len()),
                ] {
                    let selected = self.found.is_none() && self.place() == Place::Page(page);
                    let color = Some(self.colors.text);
                    let line = Line { text: name, indent: 14.0, selected, strong: false, mentions: count as u32, color };
                    if self.line(ui, &line).clicked() {
                        self.actions.push(Action::Visit(page));
                    }
                }
                self.bookmarks(ui);
                self.section(ui, "DISCORD", true, false);
                if self.header(ui, 0, "Direct messages", None) {
                    for id in self.store.direct_messages() {
                        self.channel_line(ui, id, 28.0, None);
                    }
                }
                for id in self.store.ordered_guilds() {
                    let Some(guild) = self.store.guilds.get(&id) else { continue };
                    let icon = guild.icon.as_ref().map(|hash| format!("https://cdn.discordapp.com/icons/{id}/{hash}.png?size=64"));
                    let name = guild.name.clone();
                    if !self.header(ui, id, &name, icon) {
                        continue;
                    }
                    for (category, channels) in self.store.guild_channels(id) {
                        if let Some(category) = category {
                            let name = self.store.title(category).to_uppercase();
                            let shut = self.settings.shut_categories.contains(&category);
                            let loud = shut && channels.iter().any(|id| self.store.unread(*id));
                            if self.section(ui, &name, !shut, loud).clicked() {
                                if shut {
                                    self.settings.shut_categories.retain(|known| *known != category);
                                } else {
                                    self.settings.shut_categories.push(category);
                                }
                            }
                            if shut {
                                continue;
                            }
                        }
                        for channel in channels {
                            self.channel_line(ui, channel, 28.0, None);
                        }
                    }
                }
            });
        });
    }

    pub fn members(&mut self, ui: &mut Ui) {
        let Some(channel) = self.active().and_then(|id| self.store.channels.get(&id)) else { return };
        if !self.settings.members || channel.kind == 1 {
            return;
        }
        let guild = channel.guild_id;
        let rows: Vec<Row> = match guild {
            Some(guild) => self.store.rows.get(&guild).cloned().unwrap_or_default(),
            None => {
                let status = |id: &Id| self.store.presence.get(id).cloned().unwrap_or_else(|| "offline".into());
                channel.recipients.iter().map(|user| Row::Person { user: user.id, status: status(&user.id) }).collect()
            }
        };
        let frame = Frame::new().fill(self.colors.panel).inner_margin(egui::Margin::symmetric(4, 4));
        Panel::right("members").frame(frame).default_size(185.0).min_size(120.0).max_size(320.0).show(ui, |ui| {
            ScrollArea::vertical().id_salt("members").auto_shrink(false).show_rows(ui, 25.0, rows.len(), |ui, range| {
                for index in range {
                    let row = &rows[index];
                    ui.push_id(index, |ui| self.member_row(ui, guild, row));
                }
            });
        });
    }

    fn member_row(&mut self, ui: &mut Ui, guild: Option<Id>, row: &Row) {
        let (rect, response) = ui.allocate_exact_size(vec2(ui.available_width(), 25.0), Sense::click());
        match row {
            Row::Group(name) => {
                let text = elide(ui, name, FontId::proportional(11.5), self.colors.weak, rect.width() - 8.0);
                ui.painter().galley(rect.min + vec2(4.0, 7.0), text, self.colors.weak);
            }
            Row::Person { user, status } => {
                if response.hovered() {
                    ui.painter().rect_filled(rect, CornerRadius::same(3), self.colors.hover);
                }
                let avatar = self.store.users.get(user).map(User::avatar_url).unwrap_or_default();
                let place = Rect::from_min_size(rect.min + vec2(4.0, 2.5), Vec2::splat(20.0));
                let mut inner = ui.new_child(egui::UiBuilder::new().max_rect(place));
                round_image(&mut inner, &mut self.media, &avatar, 20.0, self.colors.raised);
                let dot = theme::status(status, &self.colors);
                ui.painter().circle_filled(place.right_bottom() - vec2(2.5, 2.5), 5.0, self.colors.panel);
                ui.painter().circle_filled(place.right_bottom() - vec2(2.5, 2.5), 3.5, dot);
                let name = self.store.name_in(guild, *user).unwrap_or_else(|| "Unknown".into());
                let mut color = self.paint(guild).author_color(*user);
                if status == "offline" {
                    color = color.gamma_multiply(0.55);
                }
                let text = elide(ui, &name, FontId::proportional(13.0), color, rect.width() - 36.0);
                ui.painter().galley(pos2(rect.left() + 30.0, rect.center().y - text.size().y / 2.0), text, color);
                let user = *user;
                response.context_menu(|ui| self.paint(guild).person_menu(ui, user));
            }
        }
    }

    fn place_title(&self, place: Place) -> String {
        match place {
            Place::Channel(id) => self.store.title(id),
            Place::Page(Page::Blank) => "New tab".into(),
            Place::Page(Page::Friends) => "Friends".into(),
            Place::Page(Page::Notifications) => "Notifications".into(),
        }
    }

    fn place_icon(&self, place: Place) -> Option<String> {
        let Place::Channel(id) = place else { return None };
        let channel = self.store.channels.get(&id)?;
        match channel.guild_id {
            Some(guild) => {
                let hash = self.store.guilds.get(&guild)?.icon.as_ref()?;
                Some(format!("https://cdn.discordapp.com/icons/{guild}/{hash}.png?size=64"))
            }
            None => channel.recipients.first().map(User::avatar_url),
        }
    }

    pub fn tabs(&mut self, ui: &mut Ui) {
        let frame = Frame::new().fill(self.colors.panel).inner_margin(egui::Margin { left: 4, right: 4, top: 4, bottom: 0 });
        Panel::top("tabs").frame(frame).show_separator_line(false).show(ui, |ui| {
            ScrollArea::horizontal().id_salt("tabs").auto_shrink([false, true]).show(ui, |ui| {
                ui.horizontal(|ui| {
                    ui.spacing_mut().item_spacing.x = 2.0;
                    for index in 0..self.settings.tabs.len() {
                        let place = self.settings.tabs[index].place;
                        ui.push_id(index, |ui| self.tab(ui, index, place));
                    }
                    let (rect, response) = ui.allocate_exact_size(Vec2::splat(26.0), Sense::click());
                    let color = if response.hovered() { self.colors.strong } else { self.colors.weak };
                    let stroke = egui::Stroke::new(2.0, color);
                    ui.painter().hline(rect.center().x - 5.0..=rect.center().x + 5.0, rect.center().y, stroke);
                    ui.painter().vline(rect.center().x, rect.center().y - 5.0..=rect.center().y + 5.0, stroke);
                    if response.on_hover_text("New tab (Ctrl+T)").clicked() {
                        self.actions.push(Action::NewTab);
                    }
                });
            });
        });
    }

    fn tab(&mut self, ui: &mut Ui, index: usize, place: Place) {
        let title = self.place_title(place);
        let selected = self.settings.active == index;
        let unread = matches!(place, Place::Channel(id) if self.store.unread(id));
        let color = if selected || unread { self.colors.strong } else { self.colors.weak };
        let text = elide(ui, &title, FontId::proportional(13.0), color, 150.0);
        let icon = self.place_icon(place);
        let (left, right) = (if icon.is_some() { 30.0 } else { 10.0 }, if self.settings.close_buttons { 28.0 } else { 10.0 });
        let (rect, response) = ui.allocate_exact_size(vec2(text.size().x + left + right, 26.0), Sense::click());
        let fill = if selected { self.colors.raised } else if response.hovered() { self.colors.hover } else { self.colors.panel };
        ui.painter().rect_filled(rect, CornerRadius { nw: 4, ne: 4, sw: 0, se: 0 }, fill);
        if let Some(Look::Ready(texture)) = icon.map(|url| self.media.get(ui.ctx(), &url, false)) {
            let place = Rect::from_center_size(pos2(rect.left() + 17.0, rect.center().y), Vec2::splat(16.0));
            Image::from_texture(&texture).corner_radius(CornerRadius::same(4)).paint_at(ui, place);
        }
        ui.painter().galley(pos2(rect.left() + left, rect.center().y - text.size().y / 2.0), text, color);
        let mut close = response.middle_clicked();
        if self.settings.close_buttons {
            let spot = Rect::from_center_size(pos2(rect.right() - 14.0, rect.center().y), Vec2::splat(16.0));
            let button = ui.interact(spot, response.id.with("close"), Sense::click());
            let color = if button.hovered() { self.colors.strong } else { self.colors.weak };
            ui.painter().text(spot.center(), Align2::CENTER_CENTER, "✕", FontId::proportional(11.0), color);
            close |= button.clicked();
        }
        if close {
            self.actions.push(Action::Close(index));
        } else if response.clicked() {
            self.actions.push(Action::Switch(index));
        }
        response.context_menu(|ui| {
            if ui.button("New tab").clicked() {
                self.actions.push(Action::NewTab);
            }
            if ui.button("Duplicate tab").clicked() {
                self.actions.push(Action::Duplicate(index));
            }
            ui.separator();
            if ui.button("Close tab").clicked() {
                self.actions.push(Action::Close(index));
            }
            if ui.button("Close other tabs").clicked() {
                self.actions.push(Action::CloseOthers(index));
            }
        });
    }
}
