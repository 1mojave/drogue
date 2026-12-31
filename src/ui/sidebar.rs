use eframe::egui::{
    self, Align2, Color32, CornerRadius, FontId, Frame, Image, Panel, Rect, Response, ScrollArea, Sense, Ui, Vec2, pos2,
    vec2,
};

use super::message::round_image;
use super::{Action, App};
use crate::media::Look;
use crate::model::*;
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
            ui.painter().rect_filled(badge, CornerRadius::same(8), colors.alert);
            ui.painter().text(badge.center(), Align2::CENTER_CENTER, text, FontId::proportional(11.0), Color32::WHITE);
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

    fn channel_line(&mut self, ui: &mut Ui, id: Id, indent: f32) {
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
            self.actions.push(Action::Open(id));
        }
        if response.middle_clicked() && openable {
            self.actions.push(Action::OpenTab(id));
        }
        response.context_menu(|ui| {
            if openable && ui.button("Open in new tab").clicked() {
                self.actions.push(Action::OpenTab(id));
            }
            if ui.button("Mark as read").clicked() {
                self.actions.push(Action::MarkRead(id));
            }
        });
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
            let spot = pos2(rect.left() + 14.0, rect.center().y);
            let corners = if open { [(-3.5, -2.0), (3.5, -2.0), (0.0, 2.5)] } else { [(-2.0, -3.5), (2.5, 0.0), (-2.0, 3.5)] };
            let points = corners.map(|(x, y)| spot + vec2(x, y)).to_vec();
            ui.painter().add(egui::Shape::convex_polygon(points, self.colors.weak, egui::Stroke::NONE));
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
                if self.header(ui, 0, "Direct messages", None) {
                    for id in self.store.direct_messages() {
                        self.channel_line(ui, id, 28.0);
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
                            ui.add_space(4.0);
                            let (rect, _) = ui.allocate_exact_size(vec2(ui.available_width(), 17.0), Sense::hover());
                            if ui.is_rect_visible(rect) {
                                let font = FontId::proportional(10.5);
                                let text = elide(ui, &name, font, self.colors.weak, rect.width() - 26.0);
                                ui.painter().galley(rect.min + vec2(20.0, 2.0), text, self.colors.weak);
                            }
                        }
                        for channel in channels {
                            self.channel_line(ui, channel, 28.0);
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
                let dot = match status.as_str() {
                    "online" => Color32::from_rgb(76, 175, 99),
                    "idle" => Color32::from_rgb(235, 174, 60),
                    "dnd" => self.colors.alert,
                    _ => self.colors.weak,
                };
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

    pub fn tabs(&mut self, ui: &mut Ui) {
        let frame = Frame::new().fill(self.colors.panel).inner_margin(egui::Margin { left: 4, right: 4, top: 4, bottom: 0 });
        frame.show(ui, |ui| {
            ScrollArea::horizontal().id_salt("tabs").auto_shrink([false, true]).show(ui, |ui| {
                ui.horizontal(|ui| {
                    ui.spacing_mut().item_spacing.x = 2.0;
                    for (index, id) in self.settings.tabs.clone().into_iter().enumerate() {
                        self.tab(ui, index, id);
                    }
                });
            });
        });
    }

    fn tab(&mut self, ui: &mut Ui, index: usize, id: Id) {
        let dm = self.store.channels.get(&id).is_none_or(Channel::is_dm);
        let title = format!("{}{}", if dm { "" } else { "#" }, self.store.title(id));
        let selected = self.settings.active == index;
        let unread = self.store.unread(id);
        let color = if selected || unread { self.colors.strong } else { self.colors.weak };
        let text = elide(ui, &title, FontId::proportional(13.0), color, 150.0);
        let (rect, response) = ui.allocate_exact_size(vec2(text.size().x + 38.0, 26.0), Sense::click());
        let fill = if selected { self.colors.base } else if response.hovered() { self.colors.hover } else { self.colors.panel };
        ui.painter().rect_filled(rect, CornerRadius { nw: 4, ne: 4, sw: 0, se: 0 }, fill);
        ui.painter().galley(pos2(rect.left() + 10.0, rect.center().y - text.size().y / 2.0), text, color);
        let close = Rect::from_center_size(pos2(rect.right() - 13.0, rect.center().y), Vec2::splat(16.0));
        let button = ui.interact(close, response.id.with("close"), Sense::click());
        let color = if button.hovered() { self.colors.strong } else { self.colors.weak };
        ui.painter().text(close.center(), Align2::CENTER_CENTER, "✕", FontId::proportional(11.0), color);
        if button.clicked() || response.middle_clicked() {
            self.actions.push(Action::Close(index));
        } else if response.clicked() {
            self.actions.push(Action::Open(id));
        }
    }
}
