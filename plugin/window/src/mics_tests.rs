//! The microphones' map, as `ui_tests` had it.

use crate::mics::*;
use dussek::ffi::{PeBellPose, PeMicGeometry};
use egui::{Pos2, Rect, pos2, vec2};

fn placed(body: u32, position: u32, spacing: f32, distance: f32) -> Option<Box<PeMicGeometry>> {
    geometry(body, &PeBellPose { ears_cm: [0, -60, 20], radius_mm: 60, ..Default::default() }, 1.0, &Pair { position, distance, spacing_cm: spacing * 100.0, ..Default::default() })
}
fn geom(body: u32, position: u32, spacing: f32, distance: f32) -> Box<PeMicGeometry> {
    placed(body, position, spacing, distance).unwrap()
}
fn rect(x: f32, y: f32, w: f32, h: f32) -> Rect {
    Rect::from_min_size(pos2(x, y), vec2(w, h))
}
#[track_caller]
fn near(a: f64, b: f64, by: f64) {
    assert!((a - b).abs() <= by, "{a} is not {b}");
}

#[test]
fn view_round_trip_and_fit() {
    let (g, r) = (geom(0, 1, 0.5, 0.0), rect(10.0, 20.0, 300.0, 200.0));
    for v in [View::Top, View::Front] {
        let t = Fit::of(&g, v, r);
        let w = t.world(t.screen([0.3, -0.4]));
        near(w[0], 0.3, 1e-4);
        near(w[1], -0.4, 1e-4);
        assert!(r.contains(t.screen(ab(&g, v, &g.mics[0]))));
    }
    let f = Fit::of(&g, View::Front, r);
    assert!(f.screen([0.0, 1.0]).y < f.screen([0.0, 0.0]).y);
}

/// no microphone and no floor line in the band the caption stands in
#[test]
fn the_drawing_keeps_clear_of_the_views_caption() {
    let r = rect(10.0, 20.0, 500.0, 215.0);
    let band = r.bottom() - CAPTION;
    for body in 0..18 {
        for (position, spacing) in (1..5).flat_map(|p| [0.2, 0.5, 2.0].map(|s| (p, s))) {
            let g = geom(body, position, spacing, 0.0);
            for v in [View::Top, View::Front] {
                let t = Fit::of(&g, v, r);
                if g.has_pair != 0 {
                    assert!(g.mics.iter().all(|m| t.screen(ab(&g, v, m)).y + 7.0 <= band));
                }
                assert!(v == View::Top || t.screen([0.0, g.floor_z]).y <= band);
            }
        }
    }
}

#[test]
fn drag_player_distance_and_spacing() {
    let g = geom(0, 1, 0.5, 0.0);
    let m = g.mics[1];
    let d = PairDrag::begin(&g, View::Top, 1, [m[0], m[1]]).unwrap();
    let (distance, spacing) = d.to([m[0] + 0.1, m[1] - 0.5]);
    near(distance, g.distance + 0.5, 1e-6);
    near(spacing, 0.7, 1e-6);
    let m = g.mics[0];
    let d = PairDrag::begin(&g, View::Top, 0, [m[0], m[1]]).unwrap();
    near(d.to([m[0] + 0.1, m[1]]).1, 0.3, 1e-6);
    near(d.to([m[0], m[1] + 5.0]).0, g.distance_min, 1e-6); // towards the piano, past the limit
    assert!(PairDrag::begin(&g, View::Front, 0, [m[0], m[2]]).is_none()); // not a height
}

#[test]
fn drag_close_height_from_the_front() {
    let g = geom(0, 3, 0.5, 0.0); // the grand's hammers
    let m = g.mics[0];
    let d = PairDrag::begin(&g, View::Front, 0, [m[0], m[2]]).unwrap();
    near(d.to([m[0], m[2] + 0.1]).0, g.distance + 0.1, 1e-6);
    near(d.to([m[0], m[2] + 5.0]).0, g.distance_max, 1e-6);
    // from above only the spacing moves
    let m = g.mics[1];
    let d = PairDrag::begin(&g, View::Top, 1, [m[0], m[1]]).unwrap();
    let (distance, spacing) = d.to([m[0] + 0.1, m[1] + 0.3]);
    near(distance, g.distance, 1e-6);
    near(spacing, 0.7, 1e-6);
    near(d.to([m[0] + 5.0, m[1]]).1, g.spacing_max, 1e-6);
}

#[test]
fn harp_has_no_lid_and_is_drawn_from_the_side() {
    let r = rect(0.0, 0.0, 300.0, 300.0);
    for position in 1..5 {
        let g = geom(2, position, 0.5, 0.0);
        assert!(g.front_axis == 1 && g.outline_front_count > 0 && !g.lid_front[0][0].is_finite());
        let t = Fit::of(&g, View::Front, r);
        assert!(g.mics.iter().all(|m| r.contains(t.screen([m[1], m[2]]))));
        assert_eq!(mic_at(&g, &t, View::Front, t.screen([g.mics[1][1], g.mics[1][2]]), 3.0), Some(1));
    }
    // the player behind, the audience in front
    assert!(geom(2, 1, 0.5, 0.0).mics[0][1] < 0.0 && geom(2, 2, 0.5, 0.0).mics[0][1] > 1.0);
    let (lever, concert) = (geom(3, 1, 0.5, 0.0), geom(2, 1, 0.5, 0.0));
    assert!(lever.front_axis == 1 && lever.outline_front_count > 0 && lever.floor_z > concert.floor_z);
}

#[test]
fn harp_close_pair_drags_in_the_side_view() {
    let g = geom(2, 3, 0.5, 0.0);
    let m = g.mics[0];
    let d = PairDrag::begin(&g, View::Front, 0, [m[1], m[2]]).unwrap();
    near(d.to([m[1] + 0.1 * g.axis[1], m[2] + 0.1 * g.axis[2]]).0, g.distance + 0.1, 1e-6);
    let c = geom(2, 5, 0.0, 0.0);
    let p = FreeDrag::begin(&c, View::Front, 0, [0.0, 0.0]).unwrap().to([0.3, -0.2]);
    (0..3).for_each(|k| near(p[k], c.mics[0][k] + [0.0, 0.3, -0.2][k], 1e-9));
}

#[test]
fn drag_upright_audience_moves_along_minus_y() {
    let g = geom(1, 2, 0.5, 0.0);
    let m = g.mics[0];
    let d = PairDrag::begin(&g, View::Top, 0, [m[0], m[1]]).unwrap();
    near(d.to([m[0], m[1] - 1.0]).0, g.distance + 1.0, 1e-6);
}

#[test]
fn no_hit_at_recording() {
    let g = geom(0, 0, 0.5, 0.0);
    let t = Fit::of(&g, View::Top, rect(0.0, 0.0, 300.0, 200.0));
    assert_eq!(mic_at(&g, &t, View::Top, pos2(150.0, 100.0), 1000.0), None);
    assert_eq!(aim_at(&g, &t, View::Top, pos2(150.0, 100.0), 1000.0), None);
    assert!(PairDrag::begin(&g, View::Top, 0, [0.0, 0.0]).is_none());
    assert!(FreeDrag::begin(&g, View::Top, 0, [0.0, 0.0]).is_none());
}

#[test]
fn markers_hit() {
    let g = geom(0, 1, 0.5, 0.0);
    let t = Fit::of(&g, View::Top, rect(0.0, 0.0, 400.0, 300.0));
    for i in 2..5 {
        assert_eq!(marker_at(&g, &t, t.screen(g.markers[i]), 6.0, 1), Some(i as u32));
    }
    // the current position's is not drawn and not clickable
    assert_eq!(marker_at(&g, &t, t.screen(g.markers[1]), 6.0, 1), None);
    assert_eq!(marker_at(&g, &t, t.screen(g.markers[1]), 6.0, 0), Some(1));
}

/// a bell's Audience stands 6 m out: the bell is framed, the marker waits at the edge, clickable
#[test]
fn a_far_marker_is_pinned_to_the_edge_and_the_bell_framed() {
    let r = rect(0.0, 0.0, 250.0, 195.0);
    let g = geometry(18, &dussek_default_bell(), 1.0, &Pair { position: 1, distance: 0.45, spacing_cm: 18.0, ..Default::default() }).unwrap();
    let t = Fit::of(&g, View::Top, r);
    let case = Rect::from_points(&g.case_top[..g.case_top_count as usize].iter().filter(|p| p[0].is_finite()).map(|p| t.screen(*p)).collect::<Vec<_>>());
    assert!(case.size().max_elem() > 40.0, "{case}");
    let m = marker(&g, &t, 2);
    assert!(r.with_max_y(r.bottom() - CAPTION).contains(m), "{m}");
    assert!(!r.contains(t.screen(g.markers[2])));
    assert_eq!(marker_at(&g, &t, m, 6.0, 1), Some(2));
    // the other bodies' are near: drawn where they are
    for (body, position) in (0..18).flat_map(|b| (0..5).map(move |p| (b, p))) {
        let h = geom(body, position, 0.5, 1.0);
        let u = Fit::of(&h, View::Top, r);
        for i in (1..5).filter(|i| h.markers[*i][0].is_finite()) {
            assert_eq!(marker(&h, &u, i), u.screen(h.markers[i]));
        }
    }
}

fn dussek_default_bell() -> PeBellPose {
    let e = dussek::mic::BellPose::DEFAULT;
    PeBellPose { azimuth: e.azimuth.into(), elevation: e.elevation.into(), ears_cm: e.ears.map(i32::from), radius_mm: e.radius_mm.into(), shape: e.shape as u32 }
}

#[test]
fn a_mic_label_stays_in_the_view() {
    let r = rect(0.0, 0.0, 180.0, 190.0);
    let at = |x, which| letter(pos2(x, 50.0), which, r);
    assert_eq!((at(90.0, 1).1, at(90.0, 0).1), (1, -1));
    let ((right, a), (left, b)) = (at(175.0, 1), at(4.0, 0));
    assert!(a == 0 && right.y > 50.0 && right.x <= 180.0);
    assert!(b == 0 && left.y > 50.0 && left.x >= 0.0);
}

#[test]
fn free_drag_moves_one_microphone_in_the_views_plane() {
    let g = geom(0, 1, 0.5, 0.0);
    let m = g.mics[1];
    let p = FreeDrag::begin(&g, View::Top, 1, [m[0] + 0.05, m[1]]).unwrap().to([m[0] + 0.55, m[1] - 0.3]); // grabbed off its middle
    (0..3).for_each(|k| near(p[k], m[k] + [0.5, -0.3, 0.0][k], 1e-9));
    let m = g.mics[0];
    let p = FreeDrag::begin(&g, View::Front, 0, [m[0], m[2]]).unwrap().to([m[0] - 1.0, m[2] + 0.4]);
    (0..3).for_each(|k| near(p[k], m[k] + [-1.0, 0.0, 0.4][k], 1e-9));
}

#[test]
fn aim_arrow_hit_and_drag() {
    let mut g = geom(0, 5, 0.0, 0.0);
    g.mics[0] = [0.0; 3];
    (g.yaw[0], g.pitch[0], g.pattern[0], g.pattern[1]) = (90.0, 0.0, 0.5, 0.0);
    let t = Fit { scale: 100.0, at: Pos2::ZERO, bounds: Rect::NOTHING };
    let tip = aim_tip(&g, &t, View::Top, 0);
    assert!(tip.distance(pos2(AIM, 0.0)) < 1e-3, "{tip}");
    assert_eq!(aim_at(&g, &t, View::Top, tip, 8.0), Some(0));
    assert_eq!(aim_at(&g, &t, View::Top, pos2(0.0, 30.0), 8.0), None);
    g.pattern[0] = 0.0; // omni: no arrow
    assert_eq!(aim_at(&g, &t, View::Top, tip, 8.0), None);
    let turned = |v, a, b| aim_towards(v, [a, b]).unwrap();
    near(turned(View::Top, 0.0, 1.0), 0.0, 1e-9);
    near(turned(View::Top, -1.0, 0.0), -90.0, 1e-9);
    near(turned(View::Front, 1.0, 1.0), 45.0, 1e-9);
    assert!(aim_towards(View::Top, [0.0, 0.0]).is_none()); // on the microphone: no direction
}

/// every outline is filled to its own area, also where it bends inwards
#[test]
fn outlines_are_filled_whole() {
    let area = |p: &[Pos2]| (0..p.len()).map(|i| (p[i], p[(i + 1) % p.len()])).map(|(a, b)| (a.x * b.y - b.x * a.y) as f64).sum::<f64>().abs() / 2.0;
    let mut bent = 0;
    for body in 0..19 {
        let g = geom(body, 1, 0.5, 0.0);
        let t = Fit { scale: 200.0, at: Pos2::ZERO, bounds: Rect::NOTHING };
        for o in [&g.case_top[..g.case_top_count as usize], &g.outline_front[..g.outline_front_count as usize]] {
            for p in polygons(o, &t) {
                let cut: f64 = triangles(&p).iter().map(|c| area(&c.map(|i| p[i]))).sum();
                near(cut, area(&p), area(&p) * 1e-3 + 0.01);
                let turn = |i: usize| (p[(i + 1) % p.len()] - p[i]).rot90().dot(p[(i + 2) % p.len()] - p[(i + 1) % p.len()]);
                bent += usize::from((0..p.len()).any(|i| turn(i) > 0.5) && (0..p.len()).any(|i| turn(i) < -0.5));
            }
        }
    }
    assert!(bent > 0, "none of them bends inwards: nothing was tested");
}
