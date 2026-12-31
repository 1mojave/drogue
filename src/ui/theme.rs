use eframe::egui::{Color32, Context, CornerRadius, FontId, Stroke, TextStyle, Visuals, vec2};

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
}

const DARK: Palette = Palette {
    base: Color32::from_rgb(45, 46, 48),
    panel: Color32::from_rgb(38, 39, 41),
    raised: Color32::from_rgb(60, 61, 65),
    hover: Color32::from_rgb(54, 55, 59),
    selected: Color32::from_rgb(74, 75, 82),
    line: Color32::from_rgb(66, 67, 71),
    text: Color32::from_rgb(208, 209, 212),
    strong: Color32::from_rgb(245, 245, 247),
    weak: Color32::from_rgb(154, 156, 163),
    link: Color32::from_rgb(110, 176, 255),
    alert: Color32::from_rgb(237, 92, 92),
    mention: Color32::from_rgb(66, 58, 40),
};

const LIGHT: Palette = Palette {
    base: Color32::from_rgb(252, 252, 252),
    panel: Color32::from_rgb(240, 240, 242),
    raised: Color32::from_rgb(228, 228, 232),
    hover: Color32::from_rgb(232, 232, 236),
    selected: Color32::from_rgb(208, 212, 222),
    line: Color32::from_rgb(214, 214, 219),
    text: Color32::from_rgb(45, 46, 50),
    strong: Color32::from_rgb(10, 10, 12),
    weak: Color32::from_rgb(98, 100, 108),
    link: Color32::from_rgb(20, 95, 190),
    alert: Color32::from_rgb(200, 40, 40),
    mention: Color32::from_rgb(255, 244, 214),
};

pub fn palette(light: bool) -> Palette {
    if light { LIGHT } else { DARK }
}

pub fn apply(ctx: &Context, light: bool) {
    let colors = palette(light);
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
    if light && luma > 150.0 {
        color.lerp_to_gamma(Color32::BLACK, 0.45)
    } else if !light && luma < 95.0 {
        color.lerp_to_gamma(Color32::WHITE, 0.45)
    } else {
        color
    }
}
