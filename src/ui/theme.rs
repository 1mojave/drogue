use eframe::egui::{Color32, Context, CornerRadius, FontId, Stroke, TextStyle, Visuals, vec2};

use crate::settings::Theme;

#[derive(Clone, Copy)]
pub struct Palette {
    pub base: Color32,
    pub panel: Color32,
    pub raised: Color32,
    pub hover: Color32,
    pub selected: Color32,
    pub line: Color32,
    pub text: Color32,
    pub strong: Color32,
    pub weak: Color32,
    pub link: Color32,
    pub alert: Color32,
    pub mention: Color32,
    pub badge: Color32,
    pub badge_text: Color32,
}

struct Base {
    window: u32,
    text: u32,
    highlight: u32,
    highlighted: u32,
    base: u32,
    alternate: u32,
}

pub fn palette(theme: Theme) -> Palette {
    let light = theme.is_light();
    let source = match theme {
        Theme::Carbon => {
            Base { window: 0x3c3d40, text: 0xd0d1d4, highlight: 0xbfc7d5, highlighted: 0x2d2c27, base: 0x2e2f31, alternate: 0x29292b }
        }
        Theme::Stealth => {
            Base { window: 0x1e1f20, text: 0xd4d1d0, highlight: 0xd3d2d0, highlighted: 0x2d2c27, base: 0x171819, alternate: 0x131316 }
        }
        Theme::Polar => {
            Base { window: 0xdddde2, text: 0x121218, highlight: 0x5a616f, highlighted: 0xffffff, base: 0xfbfcfe, alternate: 0xeaeaee }
        }
        Theme::Sakura => {
            Base { window: 0xf8edf2, text: 0x181212, highlight: 0x9c769c, highlighted: 0xffffff, base: 0xfff7fc, alternate: 0xf2eaed }
        }
    };
    let (base, text, highlight) = (rgb(source.base), rgb(source.text), rgb(source.highlight));
    let selected = base.lerp_to_gamma(if light { highlight } else { text }, if light { 0.24 } else { 0.17 });
    let amber = Color32::from_rgb(240, 170, 40);
    Palette {
        base,
        panel: rgb(source.alternate),
        raised: rgb(source.window),
        hover: base.lerp_to_gamma(selected, 0.5),
        selected,
        line: base.lerp_to_gamma(text, 0.13),
        text,
        strong: text.lerp_to_gamma(if light { Color32::BLACK } else { Color32::WHITE }, 0.75),
        weak: text.lerp_to_gamma(base, 0.36),
        link: if light { Color32::from_rgb(20, 95, 190) } else { Color32::from_rgb(110, 176, 255) },
        alert: if light { Color32::from_rgb(200, 40, 40) } else { Color32::from_rgb(237, 92, 92) },
        mention: base.lerp_to_gamma(amber, 0.13),
        badge: highlight,
        badge_text: rgb(source.highlighted),
    }
}

pub fn status(name: &str, colors: &Palette) -> Color32 {
    match name {
        "online" => Color32::from_rgb(76, 175, 99),
        "idle" => Color32::from_rgb(235, 174, 60),
        "dnd" => colors.alert,
        _ => colors.weak,
    }
}

pub fn apply(ctx: &Context, theme: Theme) {
    let light = theme.is_light();
    let colors = palette(theme);
    let mut visuals = if light { Visuals::light() } else { Visuals::dark() };
    visuals.override_text_color = None;
    visuals.panel_fill = colors.base;
    visuals.window_fill = colors.panel;
    visuals.window_stroke = Stroke::new(1.0, colors.line);
    visuals.extreme_bg_color = colors.panel;
    visuals.faint_bg_color = colors.hover;
    visuals.hyperlink_color = colors.link;
    visuals.error_fg_color = colors.alert;
    visuals.weak_text_color = Some(colors.weak);
    visuals.window_corner_radius = CornerRadius::same(4);
    visuals.menu_corner_radius = CornerRadius::same(4);
    visuals.selection.bg_fill = colors.link.gamma_multiply(0.35);
    for (widget, fill, text) in [
        (&mut visuals.widgets.noninteractive, colors.base, colors.text),
        (&mut visuals.widgets.inactive, colors.raised, colors.text),
        (&mut visuals.widgets.hovered, colors.selected, colors.strong),
        (&mut visuals.widgets.active, colors.selected, colors.strong),
        (&mut visuals.widgets.open, colors.raised, colors.strong),
    ] {
        widget.bg_fill = fill;
        widget.weak_bg_fill = fill;
        widget.fg_stroke = Stroke::new(1.0, text);
        widget.corner_radius = CornerRadius::same(3);
        widget.expansion = 0.0;
    }
    visuals.widgets.noninteractive.bg_stroke = Stroke::new(1.0, colors.line);
    ctx.set_theme(if light { eframe::egui::Theme::Light } else { eframe::egui::Theme::Dark });
    ctx.set_visuals(visuals);
    ctx.all_styles_mut(|style| {
        style.text_styles.insert(TextStyle::Body, FontId::proportional(14.0));
        style.text_styles.insert(TextStyle::Button, FontId::proportional(13.5));
        style.text_styles.insert(TextStyle::Small, FontId::proportional(11.5));
        style.text_styles.insert(TextStyle::Monospace, FontId::monospace(13.0));
        style.text_styles.insert(TextStyle::Heading, FontId::proportional(19.0));
        style.spacing.item_spacing = vec2(6.0, 4.0);
        style.spacing.button_padding = vec2(7.0, 3.0);
    });
}

pub fn rgb(color: u32) -> Color32 {
    Color32::from_rgb((color >> 16) as u8, (color >> 8) as u8, color as u8)
}

pub fn readable(color: u32, light: bool) -> Color32 {
    let color = rgb(color);
    let luma = 0.299 * f32::from(color.r()) + 0.587 * f32::from(color.g()) + 0.114 * f32::from(color.b());
    if light && luma > 110.0 {
        color.lerp_to_gamma(Color32::BLACK, 0.45)
    } else if !light && luma < 95.0 {
        color.lerp_to_gamma(Color32::WHITE, 0.45)
    } else {
        color
    }
}
