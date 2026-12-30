//! Colors and sizes: one dark theme, with more room than egui's defaults.

use egui::{Color32, CornerRadius, FontFamily, FontId, Stroke, TextStyle, vec2};

pub const BACK: Color32 = Color32::from_rgb(29, 31, 34);
pub const PANEL: Color32 = Color32::from_rgb(37, 40, 44);
pub const LINE: Color32 = Color32::from_rgb(51, 54, 59);
pub const TEXT: Color32 = Color32::from_rgb(216, 218, 221);
pub const DIM: Color32 = Color32::from_rgb(154, 160, 166);
pub const ACCENT: Color32 = Color32::from_rgb(91, 154, 194);
pub const ACCENT_TEXT: Color32 = Color32::from_rgb(156, 204, 228);
/// beyond what was recorded, and a lowered Detail
pub const AMBER: Color32 = Color32::from_rgb(204, 150, 84);
// the drawings' instruments
pub const WOOD: Color32 = Color32::from_rgb(58, 53, 48);
pub const EDGE: Color32 = Color32::from_rgb(107, 96, 85);
pub const KEYS: Color32 = Color32::from_rgb(85, 85, 85);
pub const MARKER: Color32 = Color32::from_rgb(90, 94, 99);

pub const ROW: f32 = 30.0;
pub const NAME: f32 = 130.0; // at least, where there is room
pub const KNOB: f32 = 8.0;
pub const TIP: f32 = 380.0;
pub const PAD: i8 = 16;
/// under this height everything scrolls, the header too
pub const LOW: f32 = 260.0;
/// from this width on the drawing stands beside the tabs, with this share
pub const WIDE: f32 = 760.0;
pub const SHARE: f32 = 0.46;
/// a column's least width: two fit from twice this on
pub const COLUMN: f32 = 400.0;

/// a value's room: less where the window is as small as it gets
pub fn value(ctx: &egui::Context) -> f32 {
    if ctx.content_rect().width() < 300.0 { 60.0 } else { 128.0 }
}

pub fn apply(ctx: &egui::Context) {
    ctx.set_theme(egui::Theme::Dark);
    ctx.add_plugin(crate::widgets::Held::default());
    // Inter 4.1's regular weight at its text size (fonts/), not fitted to the pixels, which made its strokes uneven;
    // the arrows and the ⋯ are in egui's own second font alone
    let mut inter = egui::FontData::from_static(include_bytes!("../fonts/Inter-Regular.ttf"));
    inter.tweak.hinting = Some(false);
    let mut fonts = egui::FontDefinitions::default();
    fonts.font_data.insert("Inter".into(), std::sync::Arc::new(inter));
    let second = fonts.families[&FontFamily::Monospace].clone();
    let text = fonts.families.entry(FontFamily::Proportional).or_default();
    text.insert(0, "Inter".into());
    text.extend(second);
    ctx.set_fonts(fonts);
    ctx.all_styles_mut(|s| {
        s.text_styles = [
            (TextStyle::Heading, 19.0),
            (TextStyle::Body, 14.5),
            (TextStyle::Button, 14.5),
            (TextStyle::Small, 12.0),
        ]
        .map(|(t, size)| (t, FontId::new(size, FontFamily::Proportional)))
        .into();
        s.text_styles.insert(TextStyle::Monospace, FontId::new(13.5, FontFamily::Monospace));
        s.spacing.item_spacing = vec2(10.0, 4.0);
        s.spacing.button_padding = vec2(10.0, 4.0);
        s.spacing.interact_size = vec2(44.0, 26.0);
        s.spacing.slider_rail_height = 5.0;
        s.spacing.combo_height = 420.0;
        s.interaction.selectable_labels = false;
        s.interaction.tooltip_delay = 0.6;
        s.spacing.tooltip_width = 380.0;
        let v = &mut s.visuals;
        v.panel_fill = BACK;
        v.window_fill = PANEL;
        v.window_stroke = Stroke::new(1.0, LINE);
        v.override_text_color = Some(TEXT);
        v.selection.bg_fill = ACCENT;
        v.selection.stroke = Stroke::new(1.5, Color32::WHITE);
        v.slider_trailing_fill = true;
        v.extreme_bg_color = Color32::from_rgb(22, 24, 26);
        for w in [&mut v.widgets.inactive, &mut v.widgets.hovered, &mut v.widgets.active, &mut v.widgets.open] {
            w.corner_radius = CornerRadius::same(5);
        }
        v.widgets.inactive.bg_fill = LINE;
        v.widgets.inactive.weak_bg_fill = PANEL;
        v.widgets.inactive.bg_stroke = Stroke::new(1.0, LINE);
        v.widgets.noninteractive.bg_stroke = Stroke::new(1.0, LINE);
    });
}
