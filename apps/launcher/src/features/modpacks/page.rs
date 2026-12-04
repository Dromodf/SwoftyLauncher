use std::collections::BTreeSet;

use gpui_kit::assets::IconName;
use gpui_kit::component::button::{Button, ButtonVariants};
use gpui_kit::component::{Disableable, Icon, h_flex, v_flex};
use gpui_kit::prelude::FluentBuilder;
use gpui_kit::*;
use swofty_core::catalog::modpacks::{Modpack, Standing};
use swofty_core::profile::folders::Key;
use swofty_core::updates::release::current_version;
use swofty_i18n::{tr, trf, trn};

use crate::shell::{Page, Shell};
use crate::ui::ProgressBar;
use crate::ui::badge;
use crate::ui::format;
use crate::ui::scale::{Hit, px};
use crate::ui::theme::{Palette, ScrollArea};
use crate::ui::tokens::space::GUTTER;

impl Shell {
    pub(crate) fn modpacks_page(&mut self, p: Palette, cx: &mut Context<Self>) -> AnyElement {
        self.debug_install_modpack(cx);
        let fetching = self.modpacks.fetching;
        let actions = Button::new("modpacks-refresh")
            .ghost()
            .tap_sm()
            .icon(IconName::RefreshCw)
            .label(tr("Refresh"))
            .loading(fetching)
            .disabled(fetching)
            .on_click(cx.listener(|this, _, _, cx| this.fetch_modpacks(cx)));
        let subtitle =
            tr("Addons that go together, installed in one go into their own Library folder").to_owned();
        let installed = self.installed_ids();
        let cards: Vec<AnyElement> = self
            .modpacks
            .list
            .clone()
            .iter()
            .map(|m| self.modpack_card(m, &installed, p, cx))
            .collect();
        let empty = cards.is_empty().then(|| {
            let text = match (&self.modpacks.error, fetching) {
                (_, true) => tr("Loading mod packs…").to_owned(),
                (Some(e), false) => trf!("Couldn't load the mod packs: {error}", error = e),
                (None, false) => tr("No mod packs yet").to_owned(),
            };
            div()
                .py(px(40.))
                .text_size(px(14.))
                .text_color(p.text_muted)
                .child(text)
        });
        v_flex()
            .size_full()
            .child(self.header(Page::Modpacks.label(), subtitle, actions, p))
            .child(
                v_flex()
                    .flex_1()
                    .min_h_0()
                    .scroll_y("modpacks-list")
                    .px(px(GUTTER))
                    .pt(px(4.))
                    .pb(px(24.))
                    .gap(px(16.))
                    .children(empty)
                    .children(cards),
            )
            .into_any_element()
    }

    fn modpack_card(
        &self,
        m: &Modpack,
        installed: &BTreeSet<String>,
        p: Palette,
        cx: &mut Context<Self>,
    ) -> AnyElement {
        let standing = m.standing(&self.library.folders, installed);
        let pending = m.addons.iter().filter(|a| self.browser.pending(a)).count();
        let have = m.addons.iter().filter(|a| installed.contains(*a)).count();
        let total = m.addons.len();
        let launcher = current_version();
        let download: u64 = m
            .missing(installed)
            .iter()
            .filter_map(|id| self.browser.find(id))
            .filter_map(|a| a.offered(&launcher))
            .map(|v| v.size)
            .sum();
        let icon = match self.pack_icon(m.icon.as_deref()) {
            Some(image) => div()
                .size(px(76.))
                .flex_shrink_0()
                .rounded(px(16.))
                .overflow_hidden()
                .child(img(image).size_full()),
            None => badge(IconName::Layers, 76., p),
        };
        let mut facts = vec![trn(total, "{count} addon", "{count} addons")];
        match have {
            0 => {}
            n if n == total => facts.push(tr("all installed").to_owned()),
            n => facts.push(trf!("{count} installed", count = n)),
        }
        if download > 0 {
            facts.push(trf!("{size} to download", size = format::size(download)));
        }
        let button = self.modpack_button(m, &standing, pending, cx);
        let progress = (pending > 0).then(|| ProgressBar::new(have as f32 / total.max(1) as f32).height(3.));
        let chips = m.addons.iter().map(|id| self.modpack_chip(id, installed, p));
        v_flex()
            .id(SharedString::from(format!("modpack-{}", m.id)))
            .p(px(18.))
            .gap(px(14.))
            .rounded(px(12.))
            .border_1()
            .border_color(match standing {
                Standing::Installed => p.success.opacity(0.45),
                _ => p.border,
            })
            .bg(p.surface)
            .child(
                h_flex()
                    .gap(px(16.))
                    .items_start()
                    .child(icon)
                    .child(
                        v_flex()
                            .flex_1()
                            .min_w_0()
                            .gap(px(4.))
                            .child(
                                div()
                                    .text_size(px(19.))
                                    .font_weight(FontWeight::SEMIBOLD)
                                    .truncate()
                                    .child(m.name.clone()),
                            )
                            .when(!m.summary.is_empty(), |d| {
                                d.child(
                                    div()
                                        .text_size(px(13.5))
                                        .line_height(px(20.))
                                        .text_color(p.text_muted)
                                        .child(m.summary.clone()),
                                )
                            })
                            .child(
                                div()
                                    .text_size(px(12.))
                                    .text_color(p.text_placeholder)
                                    .child(facts.join(" · ")),
                            ),
                    )
                    .child(button),
            )
            .when(!m.description.is_empty(), |d| {
                d.child(
                    div()
                        .text_size(px(13.))
                        .line_height(px(19.))
                        .text_color(p.text_muted)
                        .child(m.description.clone()),
                )
            })
            .children(progress)
            .child(h_flex().flex_wrap().gap(px(6.)).children(chips))
            .into_any_element()
    }

    fn modpack_button(
        &self,
        m: &Modpack,
        standing: &Standing,
        pending: usize,
        cx: &mut Context<Self>,
    ) -> Button {
        let target = m.id.clone();
        let ready = !self.browser.addons.is_empty() && !self.data_move_locked();
        let install = |label: String| {
            let target = target.clone();
            Button::new(SharedString::from(format!("modpack-install-{}", m.id)))
                .primary()
                .icon(IconName::Download)
                .label(label)
                .disabled(!ready)
                .on_click(cx.listener(move |this, _, _, cx| this.install_modpack(&target, cx)))
        };
        if pending > 0 {
            return Button::new(SharedString::from(format!("modpack-busy-{}", m.id)))
                .outline()
                .loading(true)
                .disabled(true)
                .label(trn(
                    pending,
                    "Downloading {count} addon",
                    "Downloading {count} addons",
                ));
        }
        match standing {
            Standing::NotInstalled => install(tr("Install").to_owned()),
            Standing::Changed => install(tr("Update").to_owned()),
            Standing::Missing(left) => install(trn(
                left.len(),
                "Install {count} missing",
                "Install {count} missing",
            )),
            Standing::Installed => {
                let key = Key::Pack(m.id.clone());
                Button::new(SharedString::from(format!("modpack-open-{}", m.id)))
                    .outline()
                    .icon(IconName::FolderOpen)
                    .label(tr("Open in Library"))
                    .on_click(cx.listener(move |this, _, window, cx| {
                        if this.library.folders.is_collapsed(&key) {
                            this.toggle_folder(&key, window, cx);
                        }
                        this.open_page(Page::Addons, cx);
                    }))
            }
        }
    }

    fn modpack_chip(&self, id: &str, installed: &BTreeSet<String>, p: Palette) -> Div {
        let name = self
            .browser
            .find(id)
            .map(|a| a.name.clone())
            .or_else(|| {
                self.library
                    .addons
                    .iter()
                    .find(|a| a.manifest.id == id)
                    .map(|a| a.manifest.name.clone())
            })
            .unwrap_or_else(|| id.to_owned());
        let have = installed.contains(id);
        let busy = !have && self.browser.pending(id);
        let failed = !have && !busy && self.browser.failure(id).is_some();
        let mark = match (have, busy, failed) {
            (true, _, _) => Some(
                Icon::new(IconName::CircleCheck)
                    .size(px(13.))
                    .text_color(p.success),
            ),
            (_, true, _) => Some(
                Icon::new(IconName::LoaderCircle)
                    .size(px(13.))
                    .text_color(p.accent),
            ),
            (_, _, true) => Some(Icon::new(IconName::CircleAlert).size(px(13.)).text_color(p.error)),
            _ => None,
        };
        h_flex()
            .h(px(28.))
            .pl(px(4.))
            .pr(px(9.))
            .gap(px(6.))
            .rounded(px(6.))
            .border_1()
            .border_color(p.border_variant)
            .bg(p.background)
            .text_size(px(12.))
            .text_color(if have { p.text } else { p.text_muted })
            .children(self.catalog_icon_of(id, 20., p))
            .child(name)
            .children(mark)
    }
}
