//! Colors and sizes: today's (`plugin/src/ui/Theme.hpp`) with more room than egui's defaults.

use egui::{Color32, CornerRadius, FontFamily, FontId, Stroke, TextStyle, vec2};

pub const BACK: Color32 = Color32::from_rgb(29, 31, 34);
pub const PANEL: Color32 = Color32::from_rgb(37, 40, 44);
pub const LINE: Color32 = Color32::from_rgb(51, 54, 59);
pub const TEXT: Color32 = Color32::from_rgb(216, 218, 221);
pub const DIM: Color32 = Color32::from_rgb(154, 160, 166);
pub const ACCENT: Color32 = Color32::from_rgb(91, 154, 194);

pub const ROW: f32 = 34.0;
pub const NAME: f32 = 150.0;
pub const VALUE: f32 = 108.0;
/// a column's least width: two fit from twice this on
pub const COLUMN: f32 = 400.0;

pub fn apply(ctx: &egui::Context) {
    ctx.set_theme(egui::Theme::Dark);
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
        s.spacing.item_spacing = vec2(10.0, 6.0);
        s.spacing.button_padding = vec2(10.0, 5.0);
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
