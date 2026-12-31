use std::time::{Duration, Instant};

use eframe::egui::{Align2, Context, CursorIcon, RichText, ScrollArea, Sense, TextEdit, Ui, Vec2, Window, vec2};

use super::{Action, App};
use crate::markdown;
use crate::media::Look;
use crate::model::*;
use crate::net::Command;

const COMMON: &str = "👍 👎 ❤️ 😂 😭 😍 🥰 😊 😅 😉 😎 🤔 🙄 😐 😢 😡 🤯 😱 🥳 😴 🤡 💀 👀 🙏 👏 🤝 💪 🫡 🫠 🤷 🔥 ✨ 🎉 💯 ✅ ❌ ❓ ❗ ⭐ 🚀 ☕ 🍕 🍺 🐱 🐶 🌈 💔 🖤 💙 💚";

enum Mode {
    Emoji(Option<(Id, Id)>),
    Favorites,
    Search,
}

pub struct Picker {
    mode: Mode,
    query: String,
    changed: Option<Instant>,
    asked: bool,
    pub results: Option<Vec<GifResult>>,
}

impl Picker {
    fn new(mode: Mode) -> Self {
        Self { mode, query: String::new(), changed: None, asked: false, results: None }
    }

    pub fn emoji(target: Option<(Id, Id)>) -> Self {
        Self::new(Mode::Emoji(target))
    }

    pub fn gifs() -> Self {
        Self::new(Mode::Favorites)
    }

    pub fn is_emoji(&self) -> bool {
        matches!(self.mode, Mode::Emoji(_))
    }
}

impl App {
    pub fn show_picker(&mut self, ctx: &Context) {
        let Some(mut picker) = self.picker.take() else { return };
        let mut open = true;
        let title = match picker.mode {
            Mode::Emoji(Some(_)) => "Add a reaction",
            Mode::Emoji(None) => "Emoji",
            _ => "GIFs",
        };
        let before = self.actions.len();
        Window::new(title)
            .open(&mut open)
            .collapsible(false)
            .resizable(false)
            .anchor(Align2::RIGHT_BOTTOM, vec2(-14.0, -90.0))
            .show(ctx, |ui| {
                ui.set_width(410.0);
                ui.set_height(400.0);
                if picker.is_emoji() { self.emoji_page(ui, &mut picker) } else { self.gif_page(ui, &mut picker) }
            });
        let chosen = self.actions[before..].iter().any(|action| matches!(action, Action::SendGif(_) | Action::React { .. }));
        if open && !chosen && !ctx.input(|input| input.key_pressed(eframe::egui::Key::Escape)) {
            self.picker = Some(picker);
        }
    }

    fn emoji_page(&mut self, ui: &mut Ui, picker: &mut Picker) {
        let Mode::Emoji(target) = picker.mode else { return };
        ui.add(TextEdit::singleline(&mut picker.query).hint_text("Find a server emoji").desired_width(f32::INFINITY));
        let query = picker.query.to_lowercase();
        let here = self.active().and_then(|id| self.store.channels.get(&id)?.guild_id);
        let mut groups: Vec<(String, Vec<Emoji>)> = Vec::new();
        if query.is_empty() {
            let common = COMMON.split(' ').map(|name| Emoji { name: name.to_owned(), ..Emoji::default() });
            groups.push(("Common".into(), common.collect()));
        }
        let mut order = self.store.ordered_guilds();
        order.sort_by_key(|id| Some(*id) != here);
        for guild in order.iter().filter_map(|id| self.store.guilds.get(id)) {
            let fits = |emoji: &&Emoji| emoji.name.to_lowercase().contains(&query);
            let found: Vec<Emoji> = guild.emojis.iter().filter(fits).cloned().collect();
            if !found.is_empty() {
                groups.push((guild.name.clone(), found));
            }
        }
        ScrollArea::vertical().auto_shrink(false).show(ui, |ui| {
            for (name, emojis) in groups {
                ui.label(RichText::new(name).small().weak());
                ui.horizontal_wrapped(|ui| {
                    ui.spacing_mut().item_spacing = Vec2::splat(4.0);
                    for emoji in emojis {
                        let (rect, response) = ui.allocate_exact_size(Vec2::splat(32.0), Sense::click());
                        if !ui.is_rect_visible(rect) {
                            continue;
                        }
                        let url = match emoji.id {
                            Some(id) => format!("https://cdn.discordapp.com/emojis/{id}.png?size=48"),
                            None => markdown::emoji_url(&emoji.name),
                        };
                        if response.hovered() {
                            ui.painter().rect_filled(rect, 4.0, self.colors.selected);
                        }
                        if let Look::Ready(texture) = self.media.get(ui.ctx(), &url, false) {
                            eframe::egui::Image::from_texture(&texture).paint_at(ui, rect.shrink(3.0));
                        }
                        if response.on_hover_text(&emoji.name).clicked() {
                            self.actions.push(match target {
                                Some((channel, message)) => Action::React { channel, message, emoji, add: true },
                                None => Action::InsertEmoji(emoji),
                            });
                        }
                    }
                });
            }
        });
    }

    fn gif_page(&mut self, ui: &mut Ui, picker: &mut Picker) {
        ui.horizontal(|ui| {
            if ui.selectable_label(matches!(picker.mode, Mode::Favorites), "★ Favourites").clicked() {
                picker.mode = Mode::Favorites;
            }
            if ui.selectable_label(matches!(picker.mode, Mode::Search), "Search").clicked() {
                picker.mode = Mode::Search;
            }
        });
        let gifs: Vec<FavoriteGif> = if matches!(picker.mode, Mode::Favorites) {
            self.favorites.clone()
        } else {
            let edit = TextEdit::singleline(&mut picker.query).hint_text("Search GIFs").desired_width(f32::INFINITY);
            if ui.add(edit).changed() {
                picker.changed = Some(Instant::now());
            }
            let settled = picker.changed.is_none_or(|at| at.elapsed() > Duration::from_millis(350));
            if settled && (picker.changed.take().is_some() || !picker.asked) {
                picker.asked = true;
                picker.results = None;
                self.command(Command::Gifs(picker.query.trim().to_owned()));
            } else if !settled {
                ui.ctx().request_repaint_after(Duration::from_millis(100));
            }
            let found = picker.results.iter().flatten().map(|gif| FavoriteGif {
                url: gif.url.clone(),
                src: gif.src.clone(),
                video: true,
                width: gif.width,
                height: gif.height,
                order: 0,
            });
            found.collect()
        };
        if gifs.is_empty() {
            let text = match picker.mode {
                Mode::Favorites if self.favorites_known => "No favourites yet. Point at a GIF in chat and click its star.",
                Mode::Search if picker.results.is_some() => "Nothing found",
                _ => "Loading…",
            };
            ui.centered_and_justified(|ui| ui.label(RichText::new(text).weak()));
            return;
        }
        ScrollArea::vertical().auto_shrink(false).id_salt("gifs").show(ui, |ui| {
            let width = (ui.available_width() - 8.0) / 2.0;
            let origin = ui.cursor().min;
            let mut bottoms = [0.0f32; 2];
            for (index, gif) in gifs.into_iter().enumerate() {
                let side = usize::from(bottoms[1] < bottoms[0]);
                let ratio = gif.height.max(1) as f32 / gif.width.max(1) as f32;
                let size = vec2(width, width * ratio.clamp(0.3, 1.8));
                let place = origin + vec2(side as f32 * (width + 8.0), bottoms[side]);
                bottoms[side] += size.y + 8.0;
                let rect = eframe::egui::Rect::from_min_size(place, size);
                let mut child = ui.new_child(eframe::egui::UiBuilder::new().id_salt(("gif", index)).max_rect(rect));
                let mut paint = self.paint(None);
                let response = paint.picture(&mut child, &gif.src, size, true).on_hover_cursor(CursorIcon::PointingHand);
                let url = gif.url.clone();
                paint.star(&child, &response, gif);
                if response.clicked() {
                    self.actions.push(Action::SendGif(url));
                }
            }
            ui.allocate_space(vec2(width, bottoms[0].max(bottoms[1])));
        });
    }
}
