//! The 88 keys as pictures draw them, the plugin's strip and `--video` alike: where each lies, and the
//! shaded faces that give it depth. No drawing here: each side fills the faces with what it draws with.

/// a white key's length over its width (a real one's 6.4, which would take too much of a picture's height)
pub const LENGTH: f32 = 4.6;
/// a black key's share of a white one's width and of its length
const SHARP: f32 = 0.62;

/// left, top, right, bottom
pub type Area = [f32; 4];

/// key 0 = A0 … 87 = C8
pub fn sharp(key: usize) -> bool {
    matches!((21 + key) % 12, 1 | 3 | 6 | 8 | 10)
}

/// each key's area in `room`
pub fn layout([left, top, right, bottom]: Area) -> [Area; 88] {
    let wide = (right - left) / 52.0;
    // an edge from its index, so neighbors share it
    let edge = |white: usize| left + white as f32 * wide;
    let mut white = 0;
    std::array::from_fn(|k| {
        if sharp(k) {
            let half = wide * SHARP / 2.0;
            [edge(white) - half, top, edge(white) + half, top + (bottom - top) * SHARP]
        } else {
            white += 1;
            [edge(white - 1), top, edge(white), bottom]
        }
    })
}

/// red, green, blue, 0 … 1
pub type Rgb = [f32; 3];

/// A filled area, its color straight from one side to the other.
#[derive(Clone, Copy, Debug)]
pub struct Face {
    pub area: Area,
    /// its lower corners' radius
    pub round: f32,
    /// at the top, or `across` at the left; the last number is the alpha
    pub from: [f32; 4],
    pub to: [f32; 4],
    pub across: bool,
}

fn mix(a: Rgb, b: Rgb, t: f32) -> Rgb {
    std::array::from_fn(|i| a[i] + (b[i] - a[i]) * t)
}

fn down(area: Area, round: f32, from: Rgb, to: Rgb) -> Face {
    let c = |c: Rgb| [c[0], c[1], c[2], 1.0];
    Face { area, round, from: c(from), to: c(to), across: false }
}

/// a veil of one gray, from one alpha to the other
fn veil(area: Area, round: f32, gray: f32, from: f32, to: f32, across: bool) -> Face {
    Face { area, round, from: [gray, gray, gray, from], to: [gray, gray, gray, to], across }
}

/// A soft shadow: rounded layers one over the other, each a little larger, so it fades alike at its sides, its end and
/// around its corners. `area` is where it is half as dark as inside, `soft` how wide it fades.
fn shadow([left, top, right, bottom]: Area, soft: f32, dark: f32, draw: &mut impl FnMut(Face)) {
    const LAYERS: usize = 8;
    let at = |i: usize| (i as f32 + 0.5) / LAYERS as f32;
    let weight = |i: usize| (std::f32::consts::PI * at(i)).sin();
    let all: f32 = (0..LAYERS).map(weight).sum();
    for i in 0..LAYERS {
        let grow = (0.5 - at(i)) * soft;
        // the layers' light left multiplies to 1 - dark
        let alpha = 1.0 - (1.0 - dark).powf(weight(i) / all);
        draw(veil([left - grow, top, right + grow, bottom + grow], 0.5 * soft + grow, 0.0, alpha, alpha, false));
    }
}

/// The keys' faces in the order they are drawn, seen from the player's side and lit from the upper left: each white key's
/// top and its front below it, the black keys with their sides and their shadow, the shadow of what stands behind
/// the keys. `look`: a key's color and whether it is down.
pub fn faces(room: Area, look: impl Fn(usize) -> (Rgb, bool), mut draw: impl FnMut(Face)) {
    const BLACK: Rgb = [0.0; 3];
    const WHITE: Rgb = [1.0; 3];
    let keys = layout(room);
    let [left, top, right, bottom] = room;
    let (wide, long) = ((right - left) / 52.0, bottom - top);
    let gap = (0.03 * wide).max(0.5);
    let front = 0.09 * long;
    draw(down(room, 0.0, [0.045; 3], [0.045; 3]));
    for k in (0..88).filter(|&k| !sharp(k)) {
        let [l, _, r, _] = keys[k];
        let (l, r) = (l + gap, r - gap);
        let (c, pressed) = look(k);
        // down, its top's end sinks and hides most of its front
        let end = bottom - if pressed { 0.3 * front } else { front };
        let round = 0.12 * wide;
        draw(down([l, end - round, r, bottom - 0.5], round, mix(c, BLACK, 0.42), mix(c, BLACK, 0.58)));
        let (back, near) = if pressed { (0.26, 0.06) } else { (0.10, 0.0) };
        draw(down([l, top, r, end], round, mix(c, BLACK, back), mix(c, BLACK, near)));
        // the edges: light on the left, shade on the right; a key that is down lies in its neighbor's shadow
        if pressed {
            draw(veil([l, top, l + 0.30 * wide, end], round, 0.0, 0.42, 0.0, true));
        } else {
            let light = 0.7 * c[0].max(c[1]).max(c[2]); // on ebony hardly any
            draw(veil([l, top, l + 0.10 * wide, end], round, 1.0, light, 0.0, true));
        }
        draw(veil([r - 0.14 * wide, top, r, end], round, 0.0, 0.0, 0.22, true));
    }
    for k in (0..88).filter(|&k| sharp(k)) {
        let [l, _, r, end] = keys[k];
        let (c, pressed) = look(k);
        let high = if pressed { 0.45 } else { 1.0 }; // over the white keys
        let (aside, below) = (0.14 * wide * high, 0.09 * wide * high);
        shadow([l + aside, top, r + aside, end + below], 0.30 * wide * high, 0.55, &mut draw);
        // the sides, then the slope at the end, then the top
        let (width, length) = (r - l, end - top);
        let slope = length * if pressed { 0.07 } else { 0.13 };
        let side = 0.13 * width;
        let round = 0.12 * width;
        draw(down([l, top, r, end], round, mix(c, BLACK, 0.55), mix(c, BLACK, 0.45)));
        draw(down([l + side, end - slope - round, r - side, end - 0.25 * slope], round, mix(c, WHITE, 0.10), mix(c, BLACK, 0.25)));
        let (back, near) = if pressed { (0.0, 0.07) } else { (0.03, 0.17) };
        draw(down([l + side, top, r - side, end - slope], round, mix(c, WHITE, back), mix(c, WHITE, near)));
    }
    // darkest at the back, and no line where it ends
    for (deep, dark) in [(0.20, 0.25), (0.12, 0.25), (0.06, 0.25)] {
        draw(veil([left, top, right, top + deep * long], 0.0, 0.0, dark, 0.0, false));
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const ROOM: Area = [10.0, 20.0, 10.0 + 52.0 * 20.0, 20.0 + 92.0];

    fn drawn(held: Option<usize>) -> Vec<Face> {
        let mut v = vec![];
        faces(ROOM, |k| (if sharp(k) { [0.1; 3] } else { [0.9; 3] }, held == Some(k)), |f| v.push(f));
        v
    }

    #[test]
    fn the_whites_share_their_edges_and_the_blacks_lie_over_them() {
        let keys = layout(ROOM);
        let whites: Vec<_> = (0..88).filter(|&k| !sharp(k)).map(|k| keys[k]).collect();
        assert_eq!(whites.len(), 52);
        assert!(whites.windows(2).all(|w| w[0][2] == w[1][0]));
        for k in (0..88).filter(|&k| sharp(k)) {
            assert!(((keys[k][0] + keys[k][2]) / 2.0 - keys[k - 1][2]).abs() < 1e-3 && keys[k][3] < keys[k - 1][3], "{k}");
        }
    }

    #[test]
    fn every_face_lies_in_the_room() {
        for held in [None, Some(0), Some(1), Some(39), Some(87)] {
            for f in drawn(held) {
                let [l, t, r, b] = f.area;
                assert!(l < r && t < b && l >= ROOM[0] && t >= ROOM[1] && r <= ROOM[2] + 1e-3 && b <= ROOM[3], "{f:?}");
                assert!(f.from.iter().chain(&f.to).all(|c| (0.0..=1.0).contains(c)), "{f:?}");
            }
        }
    }

    #[test]
    fn a_held_key_is_drawn_lower() {
        // its top: the longest opaque face from the top edge, on the key's middle
        let end = |held, key: usize| {
            let [l, _, r, _] = layout(ROOM)[key];
            let x = (l + r) / 2.0;
            let on = |f: &Face| f.from[3] == 1.0 && f.area[1] == ROOM[1] && f.area[0] < x && x < f.area[2] && f.area[2] - f.area[0] < 21.0;
            drawn(held).into_iter().rfind(on).unwrap().area[3]
        };
        for key in [39, 40, 41] {
            assert!(end(Some(key), key) > end(None, key) + 1.0, "{key}");
        }
    }
}
