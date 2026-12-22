//! Reading text off the emulated LCD: the firmware's own 5x7 font (the checkout's firmware/src/font5x7.c, parsed when
//! m1emu runs: repo.rs) drawn as `text_dots` draws it, and searched for in the frame.
//! `text_dots` paints a solid block (n characters x `3 * size2` px, `(7 * size2 + 1) / 2`
//! rows) in exactly two colours, so a match is exact: every set dot one colour, every other
//! pixel of the block another.

use std::sync::{LazyLock, OnceLock};

const W: usize = 240;
const H: usize = 240;

fn font() -> &'static Vec<[u8; 5]> {
    static F: OnceLock<Vec<[u8; 5]>> = OnceLock::new();
    F.get_or_init(|| {
        let src = crate::repo::text("firmware/src/font5x7.c");
        let body = &src[src.find("FONT5X7[").expect("FONT5X7 in font5x7.c")..];
        let body = &body[..body.find("};").unwrap()];
        let mut out = Vec::new();
        for line in body.lines().skip(1) {
            let line = line.split("/*").next().unwrap();
            let v: Vec<u8> = line
                .split(|c: char| !c.is_ascii_alphanumeric())
                .filter_map(|t| t.strip_prefix("0x").and_then(|h| u8::from_str_radix(h, 16).ok()))
                .collect();
            if v.len() == 5 {
                out.push([v[0], v[1], v[2], v[3], v[4]]);
            }
        }
        assert_eq!(out.len(), 59, "font5x7.c: 59 glyphs");
        out
    })
}

/// The block `text_dots(s, size2)` draws: true where the foreground goes.
pub fn render(s: &str, size2: usize) -> (usize, usize, Vec<bool>) {
    let cell = 3 * size2;
    let gw = (5 * size2 + 1) / 2;
    let gh = (7 * size2 + 1) / 2;
    let n = s.chars().count();
    let w = n * cell;
    let mut px = vec![false; w * gh];
    for (c, ch) in s.chars().enumerate() {
        let mut ch = ch as u32;
        if (b'a' as u32..=b'z' as u32).contains(&ch) {
            ch -= 32;
        }
        if !(0x20..=0x5a).contains(&ch) {
            ch = 0x20;
        }
        let g = font()[(ch - 0x20) as usize];
        for r in 0..gh {
            for k in 0..gw {
                if (g[k * 2 / size2] >> (r * 2 / size2)) & 1 != 0 {
                    px[r * w + c * cell + k] = true;
                }
            }
        }
    }
    (w, gh, px)
}

/// Where `s` is on the screen at size `size2` (2 = 1x, 3 = 1.5x, 4 = 2x): (x, y, fg, bg).
/// Trailing cells may run past the right edge (the firmware clips at 240 px).
pub fn find(fb: &[u16], s: &str, size2: usize) -> Option<(usize, usize, u16, u16)> {
    if s.chars().any(|c| (c as u32) < 0x20) {
        return None; // (the edited dot is the brand type's, render_bc: text_dots has no such glyph)
    }
    let (w, h, px) = render(s, size2);
    let first = px.iter().position(|&b| b)?;
    let (fy, fx) = (first / w, first % w);
    for y in 0..=H.saturating_sub(h) {
        'x: for x in 0..W {
            let ww = w.min(W - x);
            if ww < w && ww < w - 3 * size2 {
                continue; // more than the last cell clipped
            }
            if fx >= ww {
                continue;
            }
            let fg = fb[(y + fy) * W + x + fx];
            let mut bg: Option<u16> = None;
            for r in 0..h {
                for c in 0..ww {
                    let p = fb[(y + r) * W + x + c];
                    if px[r * w + c] {
                        if p != fg {
                            continue 'x;
                        }
                    } else {
                        match bg {
                            None if p != fg => bg = Some(p),
                            None => continue 'x,
                            Some(b) if b != p => continue 'x,
                            _ => {}
                        }
                    }
                }
            }
            if let Some(b) = bg {
                return Some((x, y, fg, b));
            }
        }
    }
    None
}

/// `s` at any of the firmware's sizes (1x, 1.5x, 2x, 3x, 4x), or in the brand type (font_bc.c) at any of its sizes.
pub fn on_screen(fb: &[u16], s: &str) -> bool {
    [2, 3, 4, 6, 8].iter().any(|&z| find(fb, s, z).is_some()) || (0..bc_fonts().len()).any(|f| find_bc(fb, s, f).is_some())
}

// ---- the brand type: firmware/src/font_bc.h (tools/gen_font.py), 4-bit coverage blended from paper to ink. A glyph's
// fully covered pixels are the ink, its empty ones the paper; the blended edge pixels are left out of the match.

static BC: LazyLock<String> = LazyLock::new(|| crate::repo::text("firmware/src/font_bc.h"));

pub struct BcFont {
    h: usize,
    base: usize,
    map: Vec<u8>,
    glyphs: Vec<(usize, usize, i32, usize, usize, usize)>, // ink width, advance, ink start, first ink row, its rows' bits
                                                         // (from, to): a glyph keeps only its ink rows
    bits: Vec<u8>,
}

fn numbers(body: &str) -> Vec<i64> {
    body.split(|c: char| !(c.is_ascii_digit() || c == '-'))
        .filter(|t| !t.is_empty() && t != &"-")
        .filter_map(|t| t.parse().ok())
        .collect()
}

fn array<'a>(name: &str) -> &'a str {
    let start = BC.find(&format!("{name}[")).unwrap_or_else(|| panic!("{name} in font_bc.h"));
    let body = &BC[start..];
    let open = body.find('{').unwrap();
    let close = body.find("};").unwrap();
    &body[open + 1..close]
}

pub fn bc_fonts() -> &'static Vec<BcFont> {
    static F: OnceLock<Vec<BcFont>> = OnceLock::new();
    F.get_or_init(|| {
        let mut out = Vec::new();
        // every size font_bc.h has (tools/gen_font.py), in its order
        let names: Vec<&str> = BC
            .match_indices("static const font_t ")
            .map(|(i, m)| {
                let rest = &BC[i + m.len()..];
                &rest[..rest.find(' ').unwrap()]
            })
            .collect();
        for name in names {
            let l = name.to_lowercase();
            let head = &BC[BC.find(&format!("static const font_t {name} = {{")).unwrap_or_else(|| panic!("{name}"))..];
            let hb = numbers(&head[..head.find('}').unwrap()]);
            let (h, base) = (hb[0] as usize, hb[1] as usize);
            let map: Vec<u8> = numbers(array(&format!("{l}_map"))).into_iter().map(|v| v as u8).collect();
            let g = numbers(array(&format!("{l}_g")));
            // (w, adv, x, y, off) each, then an entry whose off ends the last glyph's rows
            let ends: Vec<usize> = g.chunks(5).skip(1).map(|c| c[4] as usize).collect();
            let glyphs = g.chunks(5).zip(ends).map(|(c, end)| (c[0] as usize, c[1] as usize, c[2] as i32, c[3] as usize, c[4] as usize, end)).collect();
            let bits = numbers(array(&format!("{l}_bits"))).into_iter().map(|v| v as u8).collect();
            out.push(BcFont { h, base, map, glyphs, bits });
        }
        out
    })
}

/// The block `text_bc` draws for `s` in font `f`: coverage 0..15 per pixel (left aligned, as wide as the text). The byte
/// 5 is the edited dot (font_bc.c ED_DOT, D-1497): a round dot in the ink, `ED_D` px across, centred on the capitals,
/// `ED_ADV` px of advance.
pub fn render_bc(s: &str, f: usize) -> (usize, usize, Vec<u8>) {
    let font = &bc_fonts()[f];
    let dot = ((font.base + 2) / 2) | 1; // ED_D
    let gl = |c: char| -> Option<&(usize, usize, i32, usize, usize, usize)> {
        let c = c as u32;
        if !(0x20..0x7f).contains(&c) {
            return None;
        }
        let g = font.map[(c - 0x20) as usize];
        (g != 255).then(|| &font.glyphs[g as usize])
    };
    let w: usize = s.chars().map(|c| if c == '\u{5}' { dot + 3 } else { gl(c).map_or(0, |g| g.1) }).sum();
    let mut px = vec![0u8; w * font.h];
    let mut x = 0usize;
    for c in s.chars() {
        if c == '\u{5}' {
            // (ed_row: rows 1 + (base - d) / 2 on, a pixel in where (2j + 1 - d)^2 + (2i + 1 - d)^2 <= d^2)
            let d = dot as i32;
            for i in 0..d {
                for j in 0..d {
                    let (dx, dy) = (2 * j + 1 - d, 2 * i + 1 - d);
                    if dx * dx + dy * dy <= d * d {
                        px[(1 + (font.base - dot) / 2 + i as usize) * w + x + j as usize] = 15;
                    }
                }
            }
            x += dot + 3;
            continue;
        }
        let Some(&(gw, adv, gx, gy, off, end)) = gl(c) else { continue };
        // (a glyph's rows one after another with no padding, two pixels a byte, high nibble first: D-195)
        for r in gy..font.h {
            let row = 2 * off + (r - gy) * gw;
            if row + gw > 2 * end {
                break;
            }
            for j in 0..gw {
                let b = font.bits[(row + j) / 2];
                let a = if (row + j) % 2 == 1 { b & 15 } else { b >> 4 };
                let at = x as i32 + j as i32 + gx;
                if a > 0 && at >= 0 && (at as usize) < w {
                    px[r * w + at as usize] = a;
                }
            }
        }
        x += adv;
    }
    (w, font.h, px)
}

/// Where `s` is on the screen in brand font `f`: (x, y, fg, bg). Knob sliders and the footer clip up to three
/// blank descender rows at the bottom of their text boxes. Never discard a row with ink.
pub fn find_bc(fb: &[u16], s: &str, f: usize) -> Option<(usize, usize, u16, u16)> {
    let (w, h, px) = render_bc(s, f);
    if w == 0 || w > W || h > H {
        return None;
    }
    let first = px.iter().position(|&a| a == 15)?;
    let empty = px.iter().position(|&a| a == 0)?;
    let ink_rows = px.chunks(w).rposition(|row| row.iter().any(|&a| a != 0)).map_or(h, |r| r + 1);
    let visible = ink_rows.max(h.saturating_sub(3));
    if empty / w >= visible {
        return None;
    }
    for y in 0..=H - visible {
        'x: for x in 0..=W - w {
            let fg = fb[(y + first / w) * W + x + first % w];
            let bg = fb[(y + empty / w) * W + x + empty % w];
            if fg == bg {
                continue;
            }
            for r in 0..visible {
                for c in 0..w {
                    let p = fb[(y + r) * W + x + c];
                    match px[r * w + c] {
                        15 if p != fg => continue 'x,
                        0 if p != bg => continue 'x,
                        _ => {}
                    }
                }
            }
            return Some((x, y, fg, bg));
        }
    }
    None
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn brand_type_parses() {
        let f = bc_fonts();
        assert!(f.len() >= 4);
        assert_eq!(f[0].map.len(), 95);
        let (w, h, px) = render_bc("OCT 0", 0);
        assert!(w > 10 && h == f[0].h && px.iter().any(|&a| a == 15));
    }

    #[test]
    fn knob_text_can_end_at_a_slider_edge_but_not_lose_ink() {
        let (w, h, px) = render_bc("ERASE", 2);
        let mut fb = [100u16; W * H];
        for r in 0..h - 2 {
            for x in 0..w {
                fb[r * W + x] = px[r * w + x] as u16;
            }
        }
        assert_eq!(find_bc(&fb, "ERASE", 2), Some((0, 0, 15, 0)));
        let last = px.iter().rposition(|&a| a == 15).unwrap();
        fb[last / w * W + last % w] = 0;
        assert!(find_bc(&fb, "ERASE", 2).is_none());
    }

    /// against the LCD preview (tools/ui_preview.sh writes build/ui_preview.ppm): run it first
    #[test]
    #[ignore]
    fn finds_text_on_the_preview() {
        let d = std::fs::read("../../build/ui_preview.ppm").expect("build/ui_preview.ppm");
        let px = &d[d.len() - W * H * 3..];
        let fb: Vec<u16> = px.chunks(3).map(|c| {
            let r = (c[0] as u32 * 31 + 127) / 255;
            let g = (c[1] as u32 * 63 + 127) / 255;
            let b = (c[2] as u32 * 31 + 127) / 255;
            (r << 11 | g << 5 | b) as u16
        }).collect();
        assert!(on_screen(&fb, "HELP:"), "the footer's help hint");
        assert!(on_screen(&fb, "MONOLITH D"), "the patch's name");
        assert!(!on_screen(&fb, "NOT THERE"));
    }
}
