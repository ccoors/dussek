//! From the output's sound to the waterfall's picture.

use egui::Color32;
use std::f64::consts::TAU;

const SIZE: usize = 4096;
const HOP: usize = 1024;
const FLOOR: f32 = -120.0;

/// one column for each `HOP` frames: dBFS per bin (a sine at full scale: 0 dB), always finite
pub struct Spectrogram {
    /// the last `SIZE` frames, round
    ring: Vec<f32>,
    window: Vec<f64>,
    scale: f64,
    /// frames so far, and since the last column
    seen: usize,
    since: usize,
    pub column: Vec<f32>,
}

impl Default for Spectrogram {
    fn default() -> Self {
        let window: Vec<f64> = (0..SIZE).map(|i| (0.5 - 0.5 * (TAU * i as f64 / SIZE as f64).cos()) as f32 as f64).collect(); // Hann
        let scale = 2.0 / window.iter().sum::<f64>();
        Self { ring: vec![0.0; SIZE], window, scale, seen: 0, since: 0, column: vec![FLOOR; SIZE / 2 + 1] }
    }
}

impl Spectrogram {
    /// interleaved stereo, heard as mono
    pub fn push(&mut self, stereo: &[f32], mut done: impl FnMut(&[f32])) {
        for f in stereo.chunks_exact(2) {
            self.ring[self.seen % SIZE] = 0.5 * (f[0] + f[1]);
            self.seen += 1;
            self.since += 1;
            if self.since >= HOP && self.seen >= SIZE {
                self.since = 0;
                self.transform();
                done(&self.column);
            }
        }
    }

    fn transform(&mut self) {
        let mut a: Vec<[f64; 2]> = (0..SIZE).map(|i| [self.ring[(self.seen + i) % SIZE] as f64 * self.window[i], 0.0]).collect();
        fft(&mut a);
        for (c, [re, im]) in self.column.iter_mut().zip(a) {
            let m = (re * re + im * im).sqrt() * self.scale;
            let m = if m.is_finite() { m } else if m > 0.0 { 1e6 } else { 0.0 };
            *c = if m > 1e-6 { (20.0 * m.log10()) as f32 } else { FLOOR };
        }
    }
}

/// in place, radix 2
fn fft(a: &mut [[f64; 2]]) {
    let bits = a.len().trailing_zeros();
    for i in 0..a.len() {
        let j = i.reverse_bits() >> (usize::BITS - bits);
        if i < j {
            a.swap(i, j);
        }
    }
    let mut half = 1;
    while half < a.len() {
        let turns: Vec<[f64; 2]> = (0..half).map(|k| (-TAU * k as f64 / (2 * half) as f64).sin_cos()).map(|(s, c)| [c, s]).collect();
        for part in a.chunks_exact_mut(2 * half) {
            let (low, high) = part.split_at_mut(half);
            for ((x, y), [c, s]) in low.iter_mut().zip(high).zip(&turns) {
                let t = [y[0] * c - y[1] * s, y[0] * s + y[1] * c];
                *y = [x[0] - t[0], x[1] - t[1]];
                *x = [x[0] + t[0], x[1] + t[1]];
            }
        }
        half *= 2;
    }
}

/// what the picture spans: Hz, and dB below full scale (negative)
#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Span {
    pub lo: f32,
    pub hi: f32,
    pub floor: f32,
}

impl Span {
    /// the place of `hz` among `rows` from the top, by its logarithm
    pub fn row(self, hz: f32, rows: usize) -> f32 {
        let t = (hz.max(1e-3) / self.lo).ln() / (self.hi / self.lo).ln();
        (1.0 - t.max(0.0).min(1.0)) * rows as f32 // in this order: not a number gives 0
    }
    pub fn hz(self, row: f32, rows: usize) -> f32 {
        self.lo * (self.hi / self.lo).powf((1.0 - row / rows as f32).clamp(0.0, 1.0))
    }
    /// each row's loudest bin, 0 at the floor … 1 at full scale; nothing above half the rate
    pub fn rows(self, bins: &[f32], rate: f32, rows: usize) -> Vec<f32> {
        let floor = if self.floor < 0.0 { self.floor } else { -90.0 };
        let (top, last) = (rate / 2.0, bins.len().saturating_sub(1));
        let wide = top / last.max(1) as f32;
        let of = |r: usize| {
            let (hi, lo) = (self.hz(r as f32, rows), self.hz(r as f32 + 1.0, rows));
            if bins.is_empty() || lo.partial_cmp(&top) != Some(std::cmp::Ordering::Less) {
                return 0.0;
            }
            let first = ((lo / wide).floor() as usize).min(last);
            let end = ((hi.min(top) / wide).ceil() as usize).min(last).max(first);
            let loudest = bins[first..=end].iter().fold(-200.0, |a: f32, b| a.max(*b));
            ((loudest - floor) / -floor).clamp(0.0, 1.0)
        };
        (0..rows).map(of).collect()
    }
}

/// dark blue (0), cyan, white (1)
pub fn ramp(v: f32) -> Color32 {
    let part = |x: f32| (255.0 * x.clamp(0.0, 1.0)) as u8;
    Color32::from_rgb(part(v * 1.5 - 0.5), part(v * 1.6), part(0.2 + v * 0.9))
}

/// The picture's columns, round: a new one takes the oldest's place and nothing else moves. Kept as they were measured, so
/// another span draws the same sound again.
pub struct Waterfall {
    columns: Vec<Option<(Vec<f32>, f32)>>,
    rows: usize,
    head: usize,
}

impl Waterfall {
    pub fn new(columns: usize, rows: usize) -> Self {
        Self { columns: vec![None; columns], rows, head: 0 }
    }
    /// the oldest column's place
    pub fn head(&self) -> usize {
        self.head
    }
    #[cfg(test)]
    pub fn kept(&self) -> usize {
        self.columns.iter().flatten().count()
    }
    #[cfg(test)]
    pub fn clear(&mut self) {
        *self = Self::new(self.columns.len(), self.rows);
    }
    /// where the new column goes, and its pixels
    pub fn add(&mut self, bins: &[f32], rate: f32, span: Span) -> (usize, Vec<Color32>) {
        let at = self.head;
        self.head = (at + 1) % self.columns.len();
        self.columns[at] = Some((bins.to_vec(), rate));
        (at, self.pixels(at, span))
    }
    fn pixels(&self, at: usize, span: Span) -> Vec<Color32> {
        match &self.columns[at] {
            Some((bins, rate)) => span.rows(bins, *rate, self.rows).into_iter().map(ramp).collect(),
            None => vec![ramp(0.0); self.rows],
        }
    }
    /// the whole picture, row by row, the columns in their places
    pub fn all(&self, span: Span) -> Vec<Color32> {
        let wide = self.columns.len();
        let mut out = vec![ramp(0.0); wide * self.rows];
        for x in 0..wide {
            for (y, c) in self.pixels(x, span).into_iter().enumerate() {
                out[y * wide + x] = c;
            }
        }
        out
    }
}
