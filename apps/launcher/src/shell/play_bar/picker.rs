//! The bottom left of the play bar: the game shown as a stack of cards, its art on top and the next game's card
//! tilted behind it, which opens the game picker.

use std::cell::Cell;
use std::collections::HashMap;
use std::sync::{Arc, LazyLock};
use std::time::Duration;

use crate::ui::scale::px;
use gpui_kit::assets::IconName;
use gpui_kit::component::button::{Button, ButtonVariants};
use gpui_kit::component::menu::{DropdownMenu, PopupMenuItem};
use gpui_kit::component::{Icon, Side, h_flex, v_flex};
use gpui_kit::*;
use swofty_core::game::GameId;
use swofty_i18n::{tr, trn};

use crate::features::tour::GAME_PICKER;
use crate::shell::Shell;
use crate::ui::theme::Palette;

/// The side of a card in the stack.
const CARD: f32 = 42.;
/// The back card's offset from the front one and its tilt in degrees, at rest and fanned out on hover. Fanned out,
/// it still fits in the button, which clips what is outside it.
const REST: (f32, f32, f32) = (7., -7., 9.);
const FAN: (f32, f32, f32) = (12., -12., 18.);
/// How many tilts between rest and fanned out the back card is drawn at.
const FRAMES: usize = 9;
/// The back card's picture is this much larger than the card, so a tilted card fits in it.
const ROOM: f32 = 1.34;
/// The card's side in the back card's picture, in pixels.
const CARD_PIXELS: u32 = 120;
const FAN_TIME: Duration = Duration::from_millis(240);
/// How bright the card behind is, and how wide its light rim is in pixels.
const BEHIND: f32 = 0.88;
const RIM: f32 = 2.5;

const F1_25_ART: &[u8] = include_bytes!("../../../assets/f1-25.png");

/// A game's art, `image` from [`Shell::art_of`], else a tile.
pub(crate) fn art(image: Option<ImageSource>, size: f32, p: Palette) -> Div {
    match image {
        Some(image) => div()
            .w(px(size))
            .h(px(size))
            .flex_shrink_0()
            .overflow_hidden()
            .child(
                img(image)
                    .size_full()
                    .rounded(px(size * 0.21))
                    .object_fit(ObjectFit::Cover),
            ),
        None => div()
            .w(px(size))
            .h(px(size))
            .flex_shrink_0()
            .rounded(px(size * 0.21))
            .bg(p.elevated)
            .border_1()
            .border_color(p.border)
            .flex()
            .items_center()
            .justify_center()
            .child(
                Icon::new(IconName::Gamepad2)
                    .size(px(size * 0.45))
                    .text_color(p.text_muted),
            ),
    }
}

/// The picker's stack: each game's card, square with rounded corners, and drawn behind at each tilt, and whether the
/// pointer is over it.
#[derive(Default)]
pub(crate) struct Stack {
    cards: HashMap<GameId, Arc<RenderImage>>,
    tilted: HashMap<GameId, Arc<[Arc<RenderImage>]>>,
    started: Cell<bool>,
    hovered: bool,
}

/// The art's bytes to draw the cards from for each game: F1 25's own, the Steam art of the others.
fn sources(games: &[(GameId, Option<Arc<Image>>)]) -> Vec<(GameId, Vec<u8>, image::ImageFormat)> {
    games
        .iter()
        .filter_map(|(game, art)| match (game, art) {
            (GameId::F1_25, _) => Some((*game, F1_25_ART.to_vec(), image::ImageFormat::Png)),
            (_, Some(art)) => {
                let format = match art.format() {
                    ImageFormat::Png => image::ImageFormat::Png,
                    ImageFormat::Jpeg => image::ImageFormat::Jpeg,
                    _ => return None,
                };
                Some((*game, art.bytes().to_vec(), format))
            }
            (_, None) => None,
        })
        .collect()
}

/// The tilt in degrees of frame `i` of [`FRAMES`].
fn tilt(i: usize) -> f32 {
    REST.2 + (FAN.2 - REST.2) * i as f32 / (FRAMES - 1) as f32
}

/// The card `source` (any size; a square from its middle, nearer the top of a tall one, where the title usually is)
/// with rounded corners, `pixels` wide, in straight RGBA.
fn card(source: &image::RgbaImage, pixels: u32) -> (u32, Vec<u8>) {
    drawn(source, pixels, 0., false)
}

/// The card `source` drawn tilted by `degrees`, a little darker as the card behind, with a light rim, rounded corners
/// and clear around it, in straight RGBA.
fn tilted(source: &image::RgbaImage, degrees: f32) -> (u32, Vec<u8>) {
    drawn(source, CARD_PIXELS, degrees, true)
}

fn drawn(source: &image::RgbaImage, pixels: u32, degrees: f32, behind: bool) -> (u32, Vec<u8>) {
    let side = source.width().min(source.height());
    let square = image::imageops::crop_imm(
        source,
        (source.width() - side) / 2,
        (source.height() - side) / 4,
        side,
        side,
    )
    .to_image();
    let card = image::imageops::resize(&square, pixels, pixels, image::imageops::FilterType::Triangle);
    let out = if behind {
        (pixels as f32 * ROOM).ceil() as u32
    } else {
        pixels
    };
    let (half_out, half_card) = (out as f32 / 2., pixels as f32 / 2.);
    let radius = pixels as f32 * 0.21;
    let shade = if behind { BEHIND } else { 1. };
    let (sin, cos) = degrees.to_radians().sin_cos();
    let mut bytes = vec![0u8; (out * out * 4) as usize];
    for y in 0..out {
        for x in 0..out {
            let (dx, dy) = (x as f32 + 0.5 - half_out, y as f32 + 0.5 - half_out);
            let (u, v) = (cos * dx + sin * dy, -sin * dx + cos * dy);
            let (qx, qy) = (u.abs() - (half_card - radius), v.abs() - (half_card - radius));
            let edge = (qx.max(0.).hypot(qy.max(0.)) + qx.max(qy).min(0.)) - radius;
            let cover = (0.5 - edge).clamp(0., 1.);
            if cover <= 0. {
                continue;
            }
            let rim = if behind {
                (edge + RIM).clamp(0., 1.) * 0.45
            } else {
                0.
            };
            let pixel = sample(&card, u + half_card - 0.5, v + half_card - 0.5);
            let at = ((y * out + x) * 4) as usize;
            for c in 0..3 {
                let shaded = pixel[c] * shade;
                bytes[at + c] = (shaded + (255. - shaded) * rim).round() as u8;
            }
            bytes[at + 3] = (pixel[3] * cover).round() as u8;
        }
    }
    (out, bytes)
}

/// Bilinear sample of `card` at (`x`, `y`) in pixels, held to its edge.
fn sample(card: &image::RgbaImage, x: f32, y: f32) -> [f32; 4] {
    let max = (card.width() - 1) as f32;
    let (x, y) = (x.clamp(0., max), y.clamp(0., max));
    let (x0, y0) = (x.floor() as u32, y.floor() as u32);
    let (x1, y1) = ((x0 + 1).min(card.width() - 1), (y0 + 1).min(card.height() - 1));
    let (fx, fy) = (x - x0 as f32, y - y0 as f32);
    let get = |x, y| card.get_pixel(x, y).0.map(f32::from);
    let (a, b, c, d) = (get(x0, y0), get(x1, y0), get(x0, y1), get(x1, y1));
    std::array::from_fn(|i| {
        let top = a[i] + (b[i] - a[i]) * fx;
        let bottom = c[i] + (d[i] - c[i]) * fx;
        top + (bottom - top) * fy
    })
}

/// A game's card and its back card at each tilt.
type Drawn = (Arc<RenderImage>, Option<Arc<[Arc<RenderImage>]>>);

fn draw(bytes: &[u8], format: image::ImageFormat) -> Option<Drawn> {
    let source = image::load_from_memory_with_format(bytes, format)
        .ok()?
        .into_rgba8();
    let (side, pixels) = card(&source, CARD_PIXELS * 2);
    let front = crate::ui::memory_image::rgba(side, side, &pixels, false)?;
    let frames = (0..FRAMES)
        .map(|i| {
            let (side, pixels) = tilted(&source, tilt(i));
            crate::ui::memory_image::rgba(side, side, &pixels, false)
        })
        .collect();
    Some((front, frames))
}

/// A game in the picker: its id, its art, whether it was found (`None` while looking) and the line saying so.
type Entry = (GameId, Option<ImageSource>, Option<bool>, String);

impl Shell {
    /// The art for `game`: its card once drawn, else F1 25's own art or Steam's library art for another game.
    pub(crate) fn art_of(&self, game: GameId) -> Option<ImageSource> {
        static F1_25: LazyLock<Arc<Image>> =
            LazyLock::new(|| Arc::new(Image::from_bytes(ImageFormat::Png, F1_25_ART.to_vec())));
        if let Some(card) = self.picker.cards.get(&game) {
            return Some(ImageSource::Render(card.clone()));
        }
        match game {
            GameId::F1_25 => Some(ImageSource::Image(F1_25.clone())),
            _ => self.steam_art(game).map(ImageSource::Image),
        }
    }

    fn steam_art(&self, game: GameId) -> Option<Arc<Image>> {
        self.games.art.get(&game).cloned().flatten()
    }

    /// Whether `game` was found on this computer, as the picker says it: `None` while still looking.
    fn found_line(&self, game: GameId) -> (Option<bool>, String) {
        let (detected, copies) = match self.games.side_of(game) {
            Some(side) => (side.detected, side.copies.len()),
            None => (self.game.detected, self.game.copies.len()),
        };
        match (detected, copies) {
            (false, _) => (None, tr("Looking for the game…").to_owned()),
            (true, 0) => (Some(false), tr("Not found").to_owned()),
            (true, n) => (Some(true), trn(n, "Found", "Found · {count} copies")),
        }
    }

    /// Draws the cards off the UI thread, once.
    pub(crate) fn draw_cards(&self, cx: &mut Context<Self>) {
        if self.picker.started.replace(true) {
            return;
        }
        let games: Vec<_> = self
            .games
            .offered()
            .into_iter()
            .map(|g| (g, self.steam_art(g)))
            .collect();
        let sources = sources(&games);
        cx.spawn(async move |this, cx| {
            let drawn = cx
                .background_executor()
                .spawn(async move {
                    sources
                        .into_iter()
                        .filter_map(|(game, bytes, format)| draw(&bytes, format).map(|d| (game, d)))
                        .collect::<Vec<_>>()
                })
                .await;
            this.update(cx, |s, cx| {
                for (game, (card, frames)) in drawn {
                    s.picker.cards.insert(game, card);
                    if let Some(frames) = frames {
                        s.picker.tilted.insert(game, frames);
                    }
                }
                cx.notify();
            })
            .ok();
        })
        .detach();
    }

    /// The card behind: the next game's, tilted, fanning out further while the pointer is over the stack.
    fn back_card(&self, game: GameId, p: Palette) -> AnyElement {
        let hovered = self.picker.hovered;
        let front = (CARD / 2., 56. - CARD / 2.);
        let Some(frames) = self.picker.tilted.get(&game).cloned() else {
            return art(self.art_of(game), CARD, p)
                .absolute()
                .left(px(front.0 - CARD / 2. + REST.0))
                .top(px(front.1 - CARD / 2. + REST.1))
                .opacity(0.7)
                .into_any_element();
        };
        let side = CARD * ROOM;
        div()
            .absolute()
            .size(px(side))
            .with_animation(
                ("game-picker-fan", usize::from(hovered)),
                Animation::new(FAN_TIME).with_easing(ease_out_quint()),
                move |el, t| {
                    let f = if hovered { t } else { 1. - t };
                    let (ox, oy) = (REST.0 + (FAN.0 - REST.0) * f, REST.1 + (FAN.1 - REST.1) * f);
                    let frame = &frames[((FRAMES - 1) as f32 * f).round() as usize];
                    el.left(px(front.0 + ox - side / 2.))
                        .top(px(front.1 + oy - side / 2.))
                        .child(img(frame.clone()).size_full())
                },
            )
            .into_any_element()
    }

    fn stack(&self, p: Palette, cx: &mut Context<Self>) -> impl IntoElement {
        let active = self.games.active;
        let offered = self.games.offered();
        let next = offered
            .iter()
            .position(|g| *g == active)
            .map(|i| offered[(i + 1) % offered.len()])
            .filter(|g| *g != active);
        self.draw_cards(cx);
        let front = div()
            .absolute()
            .left(px(-2.))
            .bottom(px(-2.))
            .p(px(2.))
            .rounded(px(CARD * 0.21 + 2.))
            .bg(p.chrome)
            .shadow_md()
            .child(art(self.art_of(active), CARD, p));
        div()
            .id("game-picker-stack")
            .relative()
            .size(px(56.))
            .on_hover(cx.listener(|this, hovered: &bool, _, cx| {
                if this.picker.hovered != *hovered {
                    this.picker.hovered = *hovered;
                    cx.notify();
                }
            }))
            .children(next.map(|g| self.back_card(g, p)))
            .child(match next {
                Some(_) => front.into_any_element(),
                None => art(self.art_of(active), 56., p).into_any_element(),
            })
    }

    pub(super) fn game_picker(&self, p: Palette, cx: &mut Context<Self>) -> AnyElement {
        let active = self.games.active;
        let shell = cx.entity().downgrade();
        let entries: Vec<Entry> = self
            .games
            .offered()
            .into_iter()
            .map(|g| {
                let (found, line) = self.found_line(g);
                (g, self.art_of(g), found, line)
            })
            .collect();
        let button = Button::new("game-picker")
            .ghost()
            .w(px(64.))
            .h(px(64.))
            .m(px(4.))
            .p(px(4.))
            .rounded(px(14.))
            .child(self.stack(p, cx))
            .tooltip(tr("Pick the game"))
            .dropdown_menu_with_anchor(Anchor::BottomLeft, move |mut menu, _, _| {
                menu = menu.min_w(px(300.)).check_side(Side::Right).label(tr("Game"));
                for (game, image, found, line) in &entries {
                    let (game, image, found, line) = (*game, image.clone(), *found, line.clone());
                    let shell = shell.clone();
                    menu = menu.item(
                        PopupMenuItem::element(move |_, _| {
                            let colour = match found {
                                Some(true) => p.success,
                                Some(false) => p.text_placeholder,
                                None => p.text_muted,
                            };
                            h_flex()
                                .w_full()
                                .gap(px(12.))
                                .py(px(4.))
                                .child(art(image.clone(), 40., p))
                                .child(
                                    v_flex()
                                        .min_w_0()
                                        .gap(px(2.))
                                        .child(
                                            div()
                                                .text_size(px(14.))
                                                .font_weight(FontWeight::SEMIBOLD)
                                                .child(game.info().name),
                                        )
                                        .child(
                                            h_flex()
                                                .gap(px(6.))
                                                .text_size(px(12.))
                                                .text_color(colour)
                                                .child(div().size(px(6.)).rounded_full().bg(colour))
                                                .child(line.clone()),
                                        ),
                                )
                        })
                        .checked(game == active)
                        .on_click(move |_, window, cx| {
                            shell.update(cx, |s, cx| s.pick_game(game, window, cx)).ok();
                        }),
                    );
                }
                menu
            });
        div()
            .relative()
            .flex_shrink_0()
            .capture_any_mouse_down(cx.listener(|this, ev: &MouseDownEvent, window, cx| {
                if ev.button == MouseButton::Left {
                    this.tour_target_pressed(GAME_PICKER.target, window, cx);
                }
            }))
            .child(button)
            .child(self.tours.target(GAME_PICKER.target))
            .into_any_element()
    }
}

#[cfg(test)]
mod tests {
    use super::{BEHIND, CARD_PIXELS, FAN, FRAMES, REST, ROOM, card, tilt, tilted};

    #[test]
    fn the_back_card_tilts_from_rest_to_fanned_out() {
        assert_eq!(tilt(0), REST.2);
        assert_eq!(tilt(FRAMES - 1), FAN.2);
        assert!((1..FRAMES).all(|i| tilt(i) > tilt(i - 1)));
    }

    #[test]
    fn a_tilted_card_is_clear_in_its_corners_and_solid_in_the_middle() {
        let source = image::RgbaImage::from_pixel(300, 200, image::Rgba([200, 100, 50, 255]));
        let (side, pixels) = tilted(&source, 12.);
        assert_eq!(side, (CARD_PIXELS as f32 * ROOM).ceil() as u32);
        assert_eq!(pixels.len(), (side * side * 4) as usize);
        let at = |x: u32, y: u32| &pixels[((y * side + x) * 4) as usize..][..4];
        assert_eq!(at(0, 0)[3], 0);
        assert_eq!(at(side - 1, side - 1)[3], 0);
        let middle = at(side / 2, side / 2);
        assert_eq!(middle[3], 255);
        assert_eq!(middle[0], (200. * BEHIND).round() as u8);
    }

    #[test]
    fn a_card_is_a_square_nearer_the_top_of_tall_art_with_its_corners_clear() {
        let source = image::RgbaImage::from_fn(200, 300, |_, y| match y {
            0..25 => image::Rgba([255, 0, 0, 255]),
            225.. => image::Rgba([0, 255, 0, 255]),
            _ => image::Rgba([10, 20, 30, 255]),
        });
        let (side, pixels) = card(&source, 64);
        assert_eq!(side, 64);
        let at = |x: u32, y: u32| &pixels[((y * side + x) * 4) as usize..][..4];
        assert_eq!(at(0, 0)[3], 0);
        for y in [0, 32, 63] {
            assert_eq!(at(32, y), [10, 20, 30, 255]);
        }
    }
}
