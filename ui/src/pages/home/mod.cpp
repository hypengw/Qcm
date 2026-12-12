module qcm.vui_ui;
import :pages.home;
import :components.page_context;
import :l10n.browse;
import :media.browse;
import :memory;
import :images.covers;
import :pages.home.recommendations;
import :icons;
import :media.cards;
import :components.page_scrollbar;
import :pages.home.radio;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::Rc;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace
{
using namespace vui;

constexpr Scalar heading_height = 48;
constexpr Scalar heading_gap    = 8;
constexpr Scalar caption_height = 100;
constexpr Scalar card_gap       = 12;

auto media_label(ref<str> value, const mat::Theme& theme, mat::TypographyRole role, Color color)
    -> cx::Element {
    auto format              = theme.typography.get(role).format();
    format.character_spacing = 0;
    format.max_lines         = 1;
    format.overflow          = TextOverflow::Ellipsis;
    return cx::text(value).format(format).color(color).style(
        NodeStyleBuilder {}.horizontal(Alignment::Stretch).hit_test_visible(false).build());
}

auto cover_placeholder(MediaKind kind, Scalar side, const mat::Theme& theme) -> cx::Element {
    auto icon = kind == MediaKind::Album      ? icons::album()
                : kind == MediaKind::Playlist ? icons::queue_music()
                                              : icons::music_note();
    auto mark =
        mat::symbol(icon, rstd::cmp::min(side / 4, Scalar(40)), theme.colors.on_surface_variant)
            .unwrap();
    return cx::Stack {
        rstd::move(mark).style(
            NodeStyleBuilder {}.horizontal(Alignment::Center).vertical(Alignment::Center).build())
    }
        .style(NodeStyleBuilder {}
                   .width(side)
                   .height(side)
                   .radius(8)
                   .background(theme.colors.surface_container_highest)
                   .hit_test_visible(false)
                   .build());
}

auto media_click(BrowseRows rows, Index index, unsigned section, ActivateMedia activate)
    -> mat::ClickAction {
    return mat::ClickAction { [rows, index, section, activate] {
        activate({ .key = (*rows.get())[usize(index)].key, .section = section });
    } };
}

[[vui::compose]]
auto home_card(BrowseRows rows, Index index, unsigned section, Scalar side, ActivateMedia open,
               ActivateMedia play, MediaFocusTarget focus) -> cx::Element {
    const auto& entry = (*rows.get())[usize(index)];
    const auto  theme = mat::current_theme();
    auto        title = cx::with_semantics(
        media_label(
            entry.title.as_str(), theme, mat::TypographyRole::BodyMedium, theme.colors.on_surface),
        { .role = SemanticsRole::Text, .label = String::make(entry.title.as_str()) });
    const auto subtitle               = browse_subtitle(entry);
    auto       caption                = cx::Column { rstd::move(title),
                                                     media_label(subtitle.as_str(),
                                                                 theme,
                                                                 mat::TypographyRole::BodySmall,
                                                                 theme.colors.on_surface_variant) }
                                            .style(NodeStyleBuilder {}
                                                       .horizontal(Alignment::Stretch)
                                                       .height(caption_height)
                                                       .padding(12)
                                                       .gap(4)
                                                       .hit_self(false)
                                                       .build());
    auto appearance             = mat::card_style(theme);
    appearance.shape            = mat::ShapeSpec::rounded(8);
    appearance.colors.container = Color { 0, 0, 0, 0 };
    auto card                   = mat::card({
        .on_click = media_click(rows, index, section, open),
        .style    = Some(appearance),
        .content =
            [key = entry.key, side, theme, caption = rstd::move(caption)] {
                return cx::Column { cover_art(key, side, cover_placeholder(key.kind, side, theme)),
                                    caption }
                    .style(
                        NodeStyleBuilder {}.horizontal(Alignment::Stretch).hit_self(false).build());
            },
    });
    if (focus)
        card =
            focus->attach(entry.key.kind, entry.key.id.as_str(), section, rstd::move(card), true);

    // Play is a sibling of the clickable card, not part of its hit or focus target.
    auto play_button = mat::icon_button({
        .label    = l10n::browse::play_title(entry.title.as_str()),
        .on_click = media_click(rows, index, section, play),
        .variant  = mat::IconButtonVariant::FilledTonal,
        .content  = mat::button_icon_slot(icons::play_arrow()),
    });
    auto play_overlay =
        cx::Stack {
            mat::tooltip_box({
                                 .anchor = rstd::move(play_button),
                                 .content =
                                     [] {
                                         return mat::plain_tooltip(
                                             { .label = l10n::browse::play() });
                                     },
                             })
                .style(
                    NodeStyleBuilder {}.horizontal(Alignment::End).vertical(Alignment::End).build())
        }
            .style(NodeStyleBuilder {}.width(side).height(side).padding(4).hit_self(false).build());

    return cx::Stack { rstd::move(card), rstd::move(play_overlay) }.style(
        NodeStyleBuilder {}.width(side).height(side + caption_height).hit_self(false).build());
}

auto row_count(const BrowseRows& rows) -> Index {
    cx::require(rows->len() <= usize(~Index {}), "Too many home shelf items"_str);
    return Index(rows->len().to_primitive());
}

auto initial_shelf_scroll(const HomeShelf& shelf, const MediaFocusTarget& focus) -> cx::LazyState {
    if (focus && focus->origin.section == shelf.id) {
        const auto count = row_count(shelf.rows);
        for (Index index {}; index < count; ++index) {
            if ((*shelf.rows.get())[usize(index)].key == focus->origin.key)
                return cx::LazyState::restore({ index, 0 }).unwrap();
        }
    }
    return {};
}

[[vui::compose]]
auto home_shelf_title(const HomeShelf& shelf) -> String {
    if (! shelf.title_kind) return String::make(shelf.title.as_str());
    switch (*shelf.title_kind) {
    case HomeShelfTitle::RecommendedPlaylists: return l10n::browse::recommended_playlists();
    case HomeShelfTitle::RecentlyAdded: return l10n::browse::recently_added();
    case HomeShelfTitle::LastPlayed: return l10n::browse::last_played();
    }
    rstd::unreachable();
}

[[vui::compose]]
auto shelf_arrow(bool forward, bool enabled, cx::LazyState scroll, Index count) -> cx::Element {
    return mat::icon_button({
        .label = forward ? l10n::browse::next_items() : l10n::browse::previous_items(),
        .on_click =
            [scroll, count, forward] {
                auto       target = scroll;
                const auto first  = target.layout_info().first_visible_index;
                const auto next   = forward     ? rstd::cmp::min(count - 1, first + 4)
                                    : first < 4 ? 0
                                                : first - 4;
                (void)target.animate_scroll_to_item(next);
            },
        .enabled = enabled,
        .content = mat::button_icon_slot(forward ? icons::chevron_right() : icons::chevron_left()),
    });
}

[[vui::compose]]
auto shelf_heading(const String& title, Scalar inner, cx::LazyState scroll, Index count,
                   bool arrows, Scalar offset = 0) -> cx::Element {
    const auto       theme = mat::current_theme();
    Vec<cx::Element> labels;
    labels.push(
        media_label(
            title.as_str(), theme, mat::TypographyRole::HeadlineMedium, theme.colors.on_surface)
            .weight(1));
    if (arrows) {
        const auto availability =
            cx::read(cx::require(scroll.scroll_availability_value(), cx::state_error));
        labels.push(shelf_arrow(false, availability.can_scroll_backward, scroll, count));
        labels.push(shelf_arrow(true, availability.can_scroll_forward, scroll, count));
    }
    return cx::Row { rstd::move(labels) }
        .style(NodeStyleBuilder {}
                   .width(inner)
                   .height(heading_height)
                   .transform({ .tx = offset })
                   .hit_self(false)
                   .build())
        .linear_layout({ .cross_axis_alignment = Some(Alignment::Center) });
}

[[vui::compose]]
auto home_shelf(HomeData home, usize shelf_index, Scalar width, Scalar side, cx::LazyState scroll,
                ActivateMedia open, ActivateMedia play, MediaFocusTarget focus) -> cx::Element {
    const auto& shelf   = (*home.get())[shelf_index];
    const auto  count   = row_count(shelf.rows);
    auto        title   = home_shelf_title(shelf);
    auto        heading = shelf_heading(title, width - 16, scroll, count, true, 4);
    auto        row =
        cx::lazy_row({ .state            = scroll,
                       .padding          = { 4, 0, 12, 0 },
                       .spacing          = card_gap,
                       .estimated_extent = side },
                     [&](cx::LazyListScope& list) {
                         list.items(
                             count,
                             {
                                 .key =
                                     [rows = shelf.rows](Index index) {
                                         const auto& media = (*rows.get())[usize(index)].key;
                                         auto        key   = rstd::format(
                                             "{}:{}", unsigned(media.kind), media.id.as_str());
                                         return cx::Key { key.as_str() };
                                     },
                                 .content_type =
                                     [](Index) {
                                         return cx::Key { "home-card"_str };
                                     },
                             },
                             [rows = shelf.rows, section = shelf.id, side, open, play, focus](
                                 Index index) -> cx::Element {
                                 return home_card(rows, index, section, side, open, play, focus);
                             });
                     })
            .style(NodeStyleBuilder {}.width(width).height(side + caption_height).build());
    return cx::with_semantics(
        cx::Column { rstd::move(heading), rstd::move(row) }.style(
            NodeStyleBuilder {}.width(width).gap(heading_gap).hit_self(false).build()),
        { .label = rstd::move(title) });
}

auto home_scroll_padding(const PageContext& page) -> Insets {
    const auto margins = page.margins(16);
    return { 0, margins.top, 0, margins.bottom };
}

struct ShelfState {
    usize         index;
    cx::LazyState scroll;
};

[[vui::compose]]
auto remember_home_shelves(const HomeData& home, const MediaFocusTarget& focus) -> Vec<ShelfState> {
    // Keep each row's scroll position while the outer list disposes its item.
    Vec<ShelfState> shelves;
    if (home) {
        for (usize index {}; index < home->len(); ++index) {
            const auto& shelf = (*home.get())[index];
            if (! shelf.rows || shelf.rows->is_empty()) continue;
            auto group = cx::group(cx::Key { Serial(shelf.id) });
            shelves.push({ index, cx::remember([&] {
                               return initial_shelf_scroll(shelf, focus);
                           }) });
        }
    }
    return shelves;
}
} // namespace

[[vui::compose]]
auto home_page(HomePageArgs args) -> cx::Element {
    auto& [home, open, play, viewport, scroll, focus, radio, activate_radio, show_radio] = args;
    if (viewport.width <= 0 || viewport.height <= 0) return {};

    const auto width     = viewport.width;
    const auto margin    = rstd::cmp::min(Scalar(16), width / 8);
    const auto available = rstd::cmp::max(Scalar(0), width - 16);
    const auto cards =
        rstd::cmp::max(vui::Index(1), vui::Index((available + card_gap) / (140 + card_gap)));
    const auto side    = (available + card_gap) / cards - card_gap;
    const auto shelves = remember_home_shelves(home, focus);
    const auto page = cx::read(page_context).value;
    return cx::lazy_column(
               { .state            = scroll,
                 .padding          = home_scroll_padding(page),
                 .spacing          = 0,
                 .estimated_extent = heading_height + heading_gap + side + caption_height },
               [&](cx::LazyListScope& list) {
                   for (const auto& shelf : shelves.as_slice()) {
                       list.item(
                           {
                               .key          = Some(cx::Key { Serial((*home)[shelf.index].id) }),
                               .content_type = Some(cx::Key { "home-shelf"_str }),
                           },
                           [home, shelf, width, side, open, play, focus] {
                               return home_shelf(
                                   home, shelf.index, width, side, shelf.scroll, open, play, focus);
                           });
                   }
                   if (! show_radio) return;
                   if (shelves.is_empty()) {
                       list.item([] {
                           const auto theme   = mat::current_theme();
                           const auto message = l10n::browse::no_home_media();
                           return cx::with_semantics(
                               cx::Stack { media_label(message.as_str(),
                                                       theme,
                                                       mat::TypographyRole::BodyMedium,
                                                       theme.colors.on_surface_variant) }
                                   .style(NodeStyleBuilder {}.padding(16).hit_self(false).build()),
                               { .role = SemanticsRole::Text, .label = message.clone() });
                       });
                   }
                   list.item({ .key = Some(cx::Key { "home-radio"_str }) },
                             [radio, activate_radio, width, margin] {
                                 return radio_section(radio, activate_radio, width, margin);
                             });
               })
        .style(NodeStyleBuilder {}.width(width).height(viewport.height).build());
}

namespace
{
constexpr Scalar   cover_radius              = 8;
constexpr unsigned recently_added_section    = 1;
constexpr unsigned last_played_section       = 2;
constexpr unsigned recommended_mixes_section = 3;
constexpr unsigned for_you_section           = 4;
constexpr unsigned home_radio_section        = 5;

struct LiveHomeCard {
    SmallStr                 title, detail, badge;
    Option<MediaKey>         cover;
    Option<mat::ClickAction> primary, play;
    Option<i64>              radio_menu_id;
    MediaKind                placeholder_kind { MediaKind::Song };
    bool                     small_play {}, radio_artwork {}, pending {};

    auto clone() const -> LiveHomeCard {
        return { title.clone(),   detail.clone(),
                 badge.clone(),   cover ? Some(MediaKey(*cover)) : None<MediaKey>(),
                 primary.clone(), play.clone(),
                 radio_menu_id,   placeholder_kind,
                 small_play,      radio_artwork,
                 pending };
    }
};
} // namespace
} // namespace qcm::vui_ui

namespace rstd
{
template<>
struct Impl<clone::Clone, qcm::vui_ui::LiveHomeCard>
    : DefaultInImpl<clone::Clone, qcm::vui_ui::LiveHomeCard> {
    auto clone() const -> qcm::vui_ui::LiveHomeCard { return self().clone(); }
};
} // namespace rstd

namespace qcm::vui_ui
{
namespace
{
struct LiveShelfRows {
    HomeCards            cards;
    HomeRadios           radios;
    BrowseRows           media;
    Rc<const StoreVector<usize>> listed_radios;

    auto count() const -> Index {
        if (media) return row_count(media);
        const auto length = listed_radios ? listed_radios->len() : cards ? cards->len() : usize();
        cx::require(length <= usize(~Index {}), "Too many home shelf items"_str);
        return Index(length.to_primitive());
    }

    auto radio_at(Index index) const -> const HomeRadioState& {
        return (*radios.get())[(*listed_radios.get())[usize(index)]];
    }
};

[[vui::compose]]
auto shelf_title(unsigned section) -> String {
    switch (section) {
    case for_you_section: return l10n::browse::for_you();
    case home_radio_section: return l10n::browse::radio();
    case recommended_mixes_section: return l10n::browse::recommended_mixes();
    case recently_added_section: return l10n::browse::recently_added();
    case last_played_section: return l10n::browse::last_played();
    }
    rstd::unreachable();
}

struct LiveShelf {
    unsigned      section;
    LiveShelfRows rows;
};

auto listed_home_radios(const HomeRadios& radios) -> Rc<const StoreVector<usize>> {
    if (! radios) return {};
    auto result = make_store_rc<StoreVector<usize>>(store_allocator());
    for (usize index {}; index < radios->len(); ++index) {
        const auto& radio = (*radios.get())[index];
        if (radio.listed && radio.definition) result.get()->push(usize(index));
    }
    return result.to_const();
}

auto local_shelf(const HomeData& home, unsigned section) -> const HomeShelf* {
    if (home)
        for (const auto& shelf : *home.get())
            if (shelf.id == section) return &shelf;
    return nullptr;
}

auto local_shelf_rows(const HomeData& home, unsigned section) -> BrowseRows {
    const auto* shelf = local_shelf(home, section);
    return shelf ? shelf->rows : BrowseRows();
}

auto copy_home_key(const Option<MediaKey>& key) -> Option<MediaKey> {
    return key ? Some(MediaKey(*key)) : None<MediaKey>();
}

auto recommendation_click(HomeCardAction action, const Option<MediaKey>& target, i64 radio_id,
                          ActivateHomeCard activate) -> Option<mat::ClickAction> {
    if (action == HomeCardAction::None ||
        (action == HomeCardAction::Radio ? radio_id == i64() : ! target))
        return {};
    return Some(mat::ClickAction { [action, target = copy_home_key(target), radio_id, activate] {
        activate({ action, copy_home_key(target), radio_id });
    } });
}

auto home_radio(const HomeRadios& radios, i64 id) -> const HomeRadioState* {
    if (radios && id != i64()) {
        for (const auto& radio : *radios.get())
            if (radio.definition && radio.definition->id == id) return &radio;
    }
    return nullptr;
}

[[vui::compose]]
auto radio_detail(const HomeRadioState* radio, SmallStr fallback) -> SmallStr {
    if (! radio) return fallback;
    if (radio->busy) return store_text(l10n::browse::updating_radio().as_str());
    if (radio->description && ! radio->description->is_empty()) return radio->description->clone();
    if (radio->exhausted) return store_text(l10n::browse::no_more_tracks().as_str());
    if (radio->loading) return store_text(l10n::browse::loading_radio().as_str());
    if (radio->active && fallback.is_empty())
        return store_text(l10n::browse::active_radio().as_str());
    return fallback;
}

[[vui::compose]]
auto live_radio_menu(i64 id, ref<str> name, OpenHomeRadioMenu open) -> cx::Element {
    const auto anchor = cx::node();
    const auto focus  = *cx::require(cx::remember_focus_requester().get());
    auto       button = mat::icon_button({
        .label = l10n::browse::configure_radio(name),
        .on_click =
            [open, id, anchor, focus] {
                open(id, anchor, focus);
            },
        .variant = mat::IconButtonVariant::FilledTonal,
        .size    = mat::ButtonSize::ExtraSmall,
        .content = mat::button_icon_slot(icons::more_vert()),
    });
    return mat::tooltip_box({
        .anchor = cx::focus_requester(rstd::move(button).reference(anchor), focus),
        .content =
            [] {
                return mat::plain_tooltip({ .label = l10n::browse::radio_options() });
            },
    });
}

[[vui::compose]]
auto live_home_card(const LiveHomeCard& entry, Scalar side, OpenHomeRadioMenu radio_menu,
                    const MediaFocusTarget& focus = {}, const MediaKey* open_target = nullptr,
                    unsigned section = 0, const cx::Key& item_key = cx::Key { Serial(0) })
    -> cx::Element {
    const auto theme = mat::current_theme();

    auto placeholder = entry.radio_artwork
                           ? cx::Stack { mat::symbol(icons::shuffle(),
                                                     rstd::cmp::min(48.0, side / 2),
                                                     theme.colors.on_surface_variant)
                                             .unwrap()
                                             .style(NodeStyleBuilder {}
                                                        .horizontal(Alignment::Center)
                                                        .vertical(Alignment::Center)
                                                        .width(rstd::cmp::min(48.0, side / 2))
                                                        .height(rstd::cmp::min(48.0, side / 2))
                                                        .build()) }
                                 .style(NodeStyleBuilder {}
                                            .width(side)
                                            .height(side)
                                            .radius(cover_radius)
                                            .background(theme.colors.surface_container_highest)
                                            .hit_test_visible(false)
                                            .build())
                           : cover_placeholder(entry.placeholder_kind, side, theme);
    auto labels = cx::elements({ cx::with_semantics(
        media_label(
            entry.title.as_str(), theme, mat::TypographyRole::BodyMedium, theme.colors.on_surface),
        { .role = SemanticsRole::Text, .label = String::make(entry.title.as_str()) }) });
    if (! entry.detail.is_empty())
        labels.push(cx::with_semantics(
            media_label(entry.detail.as_str(),
                        theme,
                        mat::TypographyRole::BodySmall,
                        theme.colors.on_surface.opacity(.6f)),
            { .role = SemanticsRole::Text, .label = String::make(entry.detail.as_str()) }));
    auto caption     = cx::column(rstd::move(labels))
                           .style(NodeStyleBuilder {}
                                      .horizontal(Alignment::Center)
                                      .width(rstd::cmp::max(Scalar(0), side - 8))
                                      .padding(8)
                                      .gap(4)
                                      .hit_self(false)
                                      .build());
    auto appearance  = mat::card_style(theme, mat::CardVariant::Elevated);
    appearance.shape = mat::ShapeSpec::rounded(cover_radius);
    auto card        = mat::card({
        .on_click = entry.primary.clone(),
        .variant  = mat::CardVariant::Elevated,
        .style    = Some(appearance),
        .content =
            [cover       = entry.cover ? Some(MediaKey(*entry.cover)) : None<MediaKey>(),
             placeholder = rstd::move(placeholder),
             caption     = rstd::move(caption),
             side] {
                auto artwork =
                    cover ? cover_art(*cover, side, placeholder, cover_radius) : placeholder;
                return cx::Column { rstd::move(artwork), caption }.style(
                    NodeStyleBuilder {}.width(side).hit_self(false).build());
            },
    });
    if (focus && open_target)
        card = focus->attach(open_target->kind,
                             open_target->id.as_str(),
                             section,
                             rstd::move(card),
                             true,
                             rstd::move(item_key));

    Vec<cx::Element> layers;
    cx::Element      loading;
    if (entry.pending) {
        loading = cx::Stack { mat::circular_progress_indicator(
                                  { .extent = Some(Scalar(24)),
                                    .label  = l10n::browse::loading_radio() }) }
                      .style(NodeStyleBuilder {}
                                 .horizontal(Alignment::Center)
                                 .vertical(Alignment::Center)
                                 .padding(8)
                                 .radius(20)
                                 .background(theme.colors.surface)
                                 .hit_test_visible(false)
                                 .build())
                      .key(cx::Key { "home-radio-loading"_str });
    }
    if (! entry.badge.is_empty()) {
        layers.push(cx::Stack { media_label(entry.badge.as_str(),
                                            theme,
                                            mat::TypographyRole::LabelSmall,
                                            theme.colors.on_surface) }
                        .style(NodeStyleBuilder {}
                                   .max_width(rstd::cmp::max(Scalar(0), side - 16))
                                   .horizontal(Alignment::Start)
                                   .vertical(Alignment::Start)
                                   .transform({ .tx = 8, .ty = 8 })
                                   .padding(4)
                                   .radius(4)
                                   .background(theme.colors.surface)
                                   .hit_test_visible(false)
                                   .build())
                        .key(cx::Key { "home-badge"_str }));
    }
    if (entry.radio_menu_id)
        layers.push(
            cx::Stack { live_radio_menu(*entry.radio_menu_id, entry.title.as_str(), radio_menu) }
                .style(NodeStyleBuilder {}
                           .horizontal(Alignment::End)
                           .vertical(Alignment::Start)
                           .padding(8)
                           .hit_self(false)
                           .build())
                .key(cx::Key { "home-radio-menu"_str }));

    return card_play_overlay(rstd::move(card),
                             side,
                             entry.title.as_str(),
                             entry.play.clone(),
                             entry.small_play,
                             ! entry.primary,
                             rstd::move(layers),
                             rstd::move(loading));
}

[[vui::compose]]
auto live_shelf_card(const LiveShelfRows& source, Index index, unsigned section, Scalar side,
                     ActivateMedia open, ActivateMedia play, ActivateHomeCard activate,
                     OpenHomeRadioMenu menu, const MediaFocusTarget& focus) -> cx::Element {
    if (source.media) {
        const auto& item = (*source.media.get())[usize(index)];
        return live_home_card({ .title   = item.title.clone(),
                                .detail  = store_text(browse_subtitle(item).as_str()),
                                .cover   = Some(MediaKey(item.key)),
                                .primary = Some(media_click(source.media, index, section, open)),
                                .play    = Some(media_click(source.media, index, section, play)),
                                .placeholder_kind = item.key.kind,
                                .small_play       = item.key.kind == MediaKind::Album },
                              side,
                              menu,
                              focus,
                              &item.key,
                              section);
    }
    if (source.listed_radios) {
        const auto& radio      = source.radio_at(index);
        const auto& definition = radio.definition;
        auto        action =
            radio.busy ? None<mat::ClickAction>()
                       : recommendation_click(HomeCardAction::Radio, {}, definition->id, activate);
        return live_home_card(
            { .title         = definition->name.clone(),
              .detail        = radio_detail(&radio, definition->description.clone()),
              .cover         = copy_home_key(radio.cover),
              .primary       = action ? Some(mat::ClickAction(*action)) : None<mat::ClickAction>(),
              .play          = rstd::move(action),
              .radio_menu_id = definition->fields.is_empty() && ! definition->can_restart
                                   ? None<i64>()
                                   : Some(i64(definition->id)),
              .radio_artwork = true,
              .pending       = radio.loading || radio.busy },
            side,
            menu);
    }
    const auto& item    = (*source.cards.get())[usize(index)];
    const auto* radio   = home_radio(source.radios, item.radio_id);
    const auto  blocked = [radio](HomeCardAction action) {
        return action == HomeCardAction::Radio && radio && radio->busy;
    };
    const auto* open_target =
        item.primary == HomeCardAction::Open && item.target ? &*item.target : nullptr;
    const auto item_key = open_target ? cx::Key { item.key.as_str() } : cx::Key { Serial(0) };
    Option<mat::ClickAction> primary;
    if (open_target) {
        primary = Some(mat::ClickAction { [key = MediaKey(*open_target), section, item_key, open] {
            open({ .key = key, .section = section, .item_key = item_key });
        } });
    } else if (! blocked(item.primary)) {
        primary = recommendation_click(item.primary, item.target, item.radio_id, activate);
    }
    return live_home_card(
        { .title  = item.title.clone(),
          .detail = radio_detail(
              radio, store_text(browse_subtitle(item.detail.as_str(), item.counts).as_str())),
          .badge   = item.badge.clone(),
          .cover   = item.dynamic_cover ? (radio ? copy_home_key(radio->cover) : None<MediaKey>())
                                        : copy_home_key(item.cover),
          .primary = rstd::move(primary),
          .play    = blocked(item.play)
                         ? None<mat::ClickAction>()
                         : recommendation_click(item.play, item.target, item.radio_id, activate),
          .radio_menu_id =
              radio && (! radio->definition->fields.is_empty() || radio->definition->can_restart)
                  ? Some(i64(item.radio_id))
                  : None<i64>(),
          .placeholder_kind = item.cover    ? item.cover->kind
                              : item.target ? item.target->kind
                                            : MediaKind::Song,
          .small_play       = ! item.radio_style,
          .radio_artwork    = item.dynamic_cover,
          .pending          = item.dynamic_cover && radio && (radio->loading || radio->busy) },
        side,
        menu,
        focus,
        open_target,
        section,
        item_key);
}

auto live_shelf_key(const LiveShelfRows& source, Index index) -> cx::Key {
    if (source.media) {
        const auto& media = (*source.media.get())[usize(index)].key;
        auto        key   = rstd::format("{}:{}", unsigned(media.kind), media.id.as_str());
        return cx::Key { key.as_str() };
    }
    if (source.listed_radios) {
        auto key = rstd::format("{}", source.radio_at(index).definition->id);
        return cx::Key { key.as_str() };
    }
    return cx::Key { (*source.cards.get())[usize(index)].key.as_str() };
}

auto home_inset(cx::Element content, Scalar width, Scalar left) -> cx::Element {
    auto start = cx::native(LayoutKind::Leaf)
                     .style(NodeStyleBuilder {}.width(left).hit_test_visible(false).build());
    return cx::Row { rstd::move(start), rstd::move(content) }.style(
        NodeStyleBuilder {}.width(width).hit_self(false).build());
}

[[vui::compose]]
auto live_home_shelf(String title, unsigned section, LiveShelfRows rows, Scalar width, Scalar left,
                     Scalar right, Scalar side, cx::LazyState scroll, ActivateMedia open,
                     ActivateMedia play, ActivateHomeCard activate, OpenHomeRadioMenu menu,
                     const MediaFocusTarget& focus) -> cx::Element {
    const auto      count = rows.count();
    auto            shelf =
        cx::lazy_row({ .state            = scroll,
                       .padding          = { left, 0, right, 0 },
                       .spacing          = card_gap,
                       .estimated_extent = side,
                       .cross_alignment  = Alignment::Start },
                     [&](cx::LazyListScope& list) {
                         list.items(
                             count,
                             {
                                 .key =
                                     [rows](Index index) {
                                         return live_shelf_key(rows, index);
                                     },
                             },
                             [rows, section, side, open, play, activate, menu, focus](Index index) {
                                 return live_shelf_card(
                                     rows, index, section, side, open, play, activate, menu, focus);
                             });
                     })
            .style(NodeStyleBuilder {}.width(width).height(side + caption_height).build());
    auto heading =
        shelf_heading(title, width - left - right, scroll, count, width - left - right >= 152);
    return cx::with_semantics(
        cx::Column { home_inset(rstd::move(heading), width, left), rstd::move(shelf) }.style(
            NodeStyleBuilder {}.width(width).gap(heading_gap).hit_self(false).build()),
        { .label = rstd::move(title) });
}

[[vui::compose]]
auto home_error_text(const Rc<const rstd::string::SmallStr>& raw, HomeRadioError radio_error)
    -> String {
    String text = raw ? String::make(raw->as_str()) : String();
    String local;
    switch (radio_error) {
    case HomeRadioError::None: return text;
    case HomeRadioError::InvalidResponse: local = l10n::browse::invalid_radio_response(); break;
    case HomeRadioError::StartFailed: local = l10n::browse::could_not_start_radio(); break;
    }
    if (! text.is_empty()) text.push_str("\n"_str);
    text.push_str(local.as_str());
    return text;
}

[[vui::compose]]
auto live_home_status(String message, bool error, bool loading, Scalar width, Scalar left,
                      Scalar right) -> cx::Element {
    const auto theme  = mat::current_theme();
    auto       format = theme.typography.get(mat::TypographyRole::BodyMedium).format();
    format.wrap       = TextWrap::WordOrCharacter;
    Vec<cx::Element> content;
    if (loading)
        content.push(
            cx::Stack { mat::circular_progress_indicator(
                            { .extent = Some(Scalar(20)),
                              .label  = l10n::browse::loading_recommendations() }) }
                .style(NodeStyleBuilder {}.vertical(Alignment::Center).hit_self(false).build()));
    if (! message.is_empty())
        content.push(cx::with_semantics(
            cx::text(message.as_str())
                .format(format)
                .color(error ? theme.colors.error : theme.colors.on_surface_variant)
                .hit_test_visible(false)
                .weight(1),
            { .role = SemanticsRole::Text, .label = message.clone() }));
    auto row =
        cx::Row { rstd::move(content) }
            .style(NodeStyleBuilder {}.width(width - left - right).gap(12).hit_self(false).build())
            .linear_layout({ .cross_axis_alignment = Some(Alignment::Center) });
    return home_inset(rstd::move(row), width, left);
}

struct LiveHomeLayout {
    Scalar left;
    Scalar right;
    Scalar side;
    Insets padding;
};

[[vui::compose]]
auto live_home_layout(Scalar width) -> LiveHomeLayout {
    const auto          page      = cx::read(page_context).value;
    const auto left      = rstd::cmp::min(page.base_margins.left, width / 8);
    const auto right     = rstd::cmp::min(page.base_margins.right, width / 8);
    const auto available = width - left - right;
    const auto columns = rstd::cmp::max(Index(1), Index((available + card_gap) / (140 + card_gap)));
    const auto side    = (available + card_gap) / columns - card_gap;
    return { left, right, side, home_scroll_padding(page) };
}

[[vui::compose]]
void position_last_played(HomeViewport* scrolling, BrowseRows last_played) {
    if (last_played && last_played.get() != scrolling->positioned_last_played.get()) {
        cx::on_commit([scrolling, last_played](cx::CommittedContext&) -> cx::ComposeResult<empty> {
            if (last_played.get() == scrolling->positioned_last_played.get()) return Ok(empty {});
            auto reset = scrolling->shelves[last_played_section - 1].request_scroll_to_item(0);
            if (reset.is_err())
                return Err(cx::ComposeError(cx::ComposeStage::Action, Some(reset.unwrap_err())));
            scrolling->positioned_last_played = last_played;
            return Ok(empty {});
        });
    }
}

struct LiveShelves {
    LiveShelf sections[5];
    bool      error;
    bool      show_status;
};

[[vui::compose]]
auto live_shelves(const HomeData& home, const HomeRecommendations& feed, HomeViewport* scrolling)
    -> LiveShelves {
    const LiveShelfRows for_you { .cards = feed.for_you, .radios = feed.radios };
    const LiveShelfRows radios { .radios = feed.radios,
                                 .listed_radios =
                                     cx::remember({ cx::by_identity(feed.radios) }, [&] {
                                         return listed_home_radios(feed.radios);
                                     }) };
    const LiveShelfRows recommended { .media = feed.recommended };
    const auto          last_played = local_shelf_rows(home, last_played_section);
    position_last_played(scrolling, last_played);
    const bool error =
        (feed.error && ! feed.error->is_empty()) || feed.radio_error != HomeRadioError::None;
    const bool show_status = error || feed.loading || ! feed.provider_available ||
                             (! for_you.count() && ! radios.count() && ! recommended.count());
    return { .sections = {
        { for_you_section, for_you },
        { home_radio_section, radios },
        { recommended_mixes_section, recommended },
        { recently_added_section, { .media = local_shelf_rows(home, recently_added_section) } },
        { last_played_section, { .media = last_played } },
    }, .error=error, .show_status=show_status };
}
} // namespace

[[vui::compose]]
auto live_home_page(LiveHomePageArgs args) -> cx::Element {
    auto& [home, feed, open, play, activate, radio_menu, viewport, scrolling, focus] = args;
    if (! viewport.valid() || viewport.width <= 0 || viewport.height <= 0) return {};

    const auto width                          = viewport.width;
    const auto [left, right, side, padding]   = live_home_layout(width);
    const auto [sections, error, show_status] = live_shelves(home, feed, scrolling);
    auto shelves = cx::lazy_content([&](cx::LazyListScope& list) {
        for (const auto& shelf : sections) {
            if (shelf.section == home_radio_section && show_status) {
                list.item({ .key = Some(cx::Key { "live-home-status"_str }) },
                          [error,
                           message      = feed.error,
                           radio_error  = feed.radio_error,
                           loading      = feed.loading,
                           has_provider = feed.provider_available,
                           width,
                           left,
                           right]() {
                              auto label = error     ? home_error_text(message, radio_error)
                                           : loading ? l10n::browse::loading_recommendations()
                                           : ! has_provider
                                               ? l10n::browse::no_recommendation_provider()
                                               : l10n::browse::no_recommendations();
                              return live_home_status(
                                  rstd::move(label), error, loading, width, left, right);
                          });
            }
            if (! shelf.rows.count()) continue;
            auto       key        = cx::Key { Serial(shelf.section) };
            const auto row_scroll = scrolling->shelves[shelf.section - 1];
            list.item({ .key          = Some(rstd::move(key)),
                        .content_type = Some(cx::Key { "live-home-shelf"_str }) },
                      [shelf,
                       home,
                       width,
                       left,
                       right,
                       side,
                       row_scroll,
                       open,
                       play,
                       activate,
                       radio_menu,
                       focus]() {
                          const auto* source =
                              shelf.rows.media && (shelf.section == recently_added_section ||
                                                   shelf.section == last_played_section)
                                  ? local_shelf(home, shelf.section)
                                  : nullptr;
                          auto title =
                              source ? home_shelf_title(*source) : shelf_title(shelf.section);
                          return live_home_shelf(rstd::move(title),
                                                 shelf.section,
                                                 shelf.rows,
                                                 width,
                                                 left,
                                                 right,
                                                 side,
                                                 row_scroll,
                                                 open,
                                                 play,
                                                 activate,
                                                 radio_menu,
                                                 focus);
                      });
        }
    });
    // The scrollbar measures the viewport, not the padded scroll content.
    const auto scroll = cx::node();
    auto       list   = cx::lazy_column(
                            { .state   = scrolling->page,
                              .padding = padding,
                              .estimated_extent = heading_height + heading_gap + side + caption_height },
                            rstd::move(shelves))
                            .style(NodeStyleBuilder {}.width(width).height(viewport.height).build())
                            .reference(scroll);
    return page_scrollbar(rstd::move(list), scroll, true);
}
} // namespace qcm::vui_ui
