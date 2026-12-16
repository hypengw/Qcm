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

constexpr Scalar cover_radius   = 8;
constexpr Scalar heading_height = 48;
constexpr Scalar heading_gap    = 8;
constexpr Scalar caption_height = 100;
constexpr Scalar card_gap       = 12;

[[vui::compose]]
auto media_label(ref<str> value, mat::TypographyRole role, Color color, cx::Modifier modifier = {})
    -> cx::Element {
    const auto theme         = mat::current_theme();
    auto       format        = theme.typography.get(role).format();
    format.character_spacing = 0;
    return mat::text({ .value     = String::make(value),
                       .color     = Some(color),
                       .modifier  = rstd::move(modifier),
                       .max_lines = Some(Index(1)),
                       .overflow  = Some(TextOverflow::Ellipsis),
                       .style     = Some(TextFormatValue(format)) })
        .align_x(Alignment::Stretch);
}

auto cover_placeholder(MediaKind kind, Scalar side, const mat::Theme& theme) -> cx::Element {
    auto icon = kind == MediaKind::Album      ? icons::album()
                : kind == MediaKind::Playlist ? icons::queue_music()
                                              : icons::music_note();
    auto mark =
        mat::symbol(icon, rstd::cmp::min(side / 4, Scalar(40)), theme.colors.on_surface_variant)
            .unwrap();
    return cx::stack(
        { .modifier         = cx::Modifier {}
                                  .size(side, side)
                                  .background(theme.colors.surface_container_highest, cover_radius),
          .hit_test_visible = false },
        { rstd::move(mark).align_x(Alignment::Center).align_y(Alignment::Center) });
}

auto media_click(const MediaActivation& target, ActivateMedia activate) -> mat::ClickAction {
    return [target, activate] {
        activate(target);
    };
}

[[vui::compose]]
auto home_card(BrowseRows rows, Index index, unsigned section, Scalar side, ActivateMedia open,
               MediaFocusTarget focus) -> cx::Element {
    const auto&           entry = (*rows.get())[usize(index)];
    const MediaActivation origin { .key = entry.key, .section = section };
    const auto            theme = mat::current_theme();
    auto                  title =
        media_label(entry.title.as_str(), mat::TypographyRole::BodyMedium, theme.colors.on_surface);
    const auto subtitle = browse_subtitle(entry);
    auto caption = cx::column({ .modifier = cx::Modifier {}.height(caption_height).padding(12),
                                .gap      = 4,
                                .hit_self = false },
                              { rstd::move(title),
                                media_label(subtitle.as_str(),
                                            mat::TypographyRole::BodySmall,
                                            theme.colors.on_surface_variant,
                                            cx::Modifier {}.then(cx::clear_and_set_semantics())) })
                       .align_x(Alignment::Stretch);
    const auto target           = cx::node();
    auto       appearance       = mat::card_style(theme);
    appearance.shape            = mat::ShapeSpec::rounded(cover_radius);
    appearance.colors.container = Color { 0, 0, 0, 0 };
    auto card =
        mat::card(
            {
                .on_click = media_click(origin, open),
                .style    = Some(appearance),
                .content =
                    [key = entry.key, side, theme, target, caption = rstd::move(caption)] {
                        auto artwork =
                            cover_art(key, side, cover_placeholder(key.kind, side, theme), 0);
                        return cx::column(
                            { .modifier = cx::Modifier {}.width(side), .hit_self = false },
                            { card_hover_artwork(rstd::move(artwork), target, side, cover_radius),
                              caption });
                    },
            })
            .reference(target);
    if (focus)
        card =
            focus->attach(entry.key.kind, entry.key.id.as_str(), section, rstd::move(card), true);

    return card;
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
    const auto theme    = mat::current_theme();
    auto       modifier = cx::Modifier {}.size(inner, heading_height);
    if (offset > 0) modifier = cx::Modifier {}.padding(Insets { .left = offset }).then(modifier);
    return cx::row({ .modifier = modifier, .vertical = Some(Alignment::Center), .hit_self = false },
                   [&](cx::RowScope& row) {
                       row.add(media_label(title.as_str(),
                                           mat::TypographyRole::HeadlineMedium,
                                           theme.colors.on_surface,
                                           row.weight(1).then(cx::clear_and_set_semantics())));
                       if (! arrows) return;
                       const auto availability = cx::read(
                           cx::require(scroll.scroll_availability_value(), cx::state_error));
                       row.add(shelf_arrow(false, availability.can_scroll_backward, scroll, count));
                       row.add(shelf_arrow(true, availability.can_scroll_forward, scroll, count));
                   });
}

[[vui::compose]]
auto home_shelf(HomeData home, usize shelf_index, Scalar width, Scalar side, cx::LazyState scroll,
                ActivateMedia open, MediaFocusTarget focus) -> cx::Element {
    const auto& shelf   = (*home.get())[shelf_index];
    const auto  count   = row_count(shelf.rows);
    auto        title   = home_shelf_title(shelf);
    auto        heading = shelf_heading(title, width - 16, scroll, count, true, 4);
    auto        content = cx::remember_lazy_content(
        { cx::by_identity(shelf.rows), shelf.id, side, open, cx::by_identity(focus) },
        [&](cx::LazyListScope& list) {
            if (! count) return;
            list.items(shelf.rows,
                       { .key = browse_row_key,
                         .content_type =
                             [](const BrowseEntry&) {
                                 return cx::Key { "home-card"_str };
                             } },
                       [rows = shelf.rows, section = shelf.id, side, open, focus](
                           Index index, const BrowseEntry&) {
                           return home_card(rows, index, section, side, open, focus);
                       });
        });
    auto row = cx::lazy_row(
        {
            .state            = scroll,
            .padding          = { 4, 0, 12, 0 },
            .spacing          = card_gap,
            .estimated_extent = side,
            .modifier         = cx::Modifier {}.size(width, side + caption_height),
        },
        rstd::move(content));
    return cx::with_semantics(
        cx::column(
            { .modifier = cx::Modifier {}.width(width), .gap = heading_gap, .hit_self = false },
            { rstd::move(heading), rstd::move(row) }),
        { .label = rstd::move(title) });
}

auto home_scroll_padding(Insets margins) -> Insets {
    return { .top = margins.top, .bottom = rstd::cmp::max(Scalar(16), margins.bottom) };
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
    auto& [home, open, viewport, scroll, focus, radio, activate_radio, show_radio] = args;
    if (viewport.width <= 0 || viewport.height <= 0) return {};

    const auto width     = viewport.width;
    const auto margin    = rstd::cmp::min(Scalar(16), width / 8);
    const auto available = rstd::cmp::max(Scalar(0), width - 16);
    const auto cards =
        rstd::cmp::max(vui::Index(1), vui::Index((available + card_gap) / (140 + card_gap)));
    const auto side    = (available + card_gap) / cards - card_gap;
    const auto shelves = remember_home_shelves(home, focus);
    const auto page    = cx::read(page_context).value;
    auto       content = cx::remember_lazy_content(
        { cx::by_identity(home),
          width,
          open,
          cx::by_identity(focus),
          show_radio,
          radio.active,
          radio.similar_available,
          activate_radio },
        [&](cx::LazyListScope& list) {
            for (const auto& shelf : shelves.as_slice()) {
                list.item(
                    {
                        .key          = Some(cx::Key { Serial((*home)[shelf.index].id) }),
                        .content_type = Some(cx::Key { "home-shelf"_str }),
                    },
                    [home, shelf, width, side, open, focus] {
                        return home_shelf(
                            home, shelf.index, width, side, shelf.scroll, open, focus);
                    });
            }
            if (! show_radio) return;
            if (shelves.is_empty()) {
                list.item([] {
                    const auto theme   = mat::current_theme();
                    const auto message = l10n::browse::no_home_media();
                    return cx::stack({ .modifier = cx::Modifier {}.padding(16), .hit_self = false },
                                     { media_label(message.as_str(),
                                                   mat::TypographyRole::BodyMedium,
                                                   theme.colors.on_surface_variant) });
                });
            }
            list.item({ .key = Some(cx::Key { "home-radio"_str }) },
                      [radio, activate_radio, width, margin] {
                          return radio_section(radio, activate_radio, width, margin);
                      });
        });
    return cx::lazy_column(
        {
            .state            = scroll,
            .padding          = home_scroll_padding(page.margins),
            .content_padding  = page.content_padding,
            .spacing          = 0,
            .estimated_extent = heading_height + heading_gap + side + caption_height,
            .modifier         = cx::Modifier {}.size(width, viewport.height),
        },
        rstd::move(content));
}

namespace
{
constexpr unsigned recently_added_section    = 1;
constexpr unsigned last_played_section       = 2;
constexpr unsigned recommended_mixes_section = 3;
constexpr unsigned for_you_section           = 4;
constexpr unsigned home_radio_section        = 5;

struct LiveHomeCard {
    SmallStr                   title, detail, badge;
    Option<MediaKey>           cover;
    cx::OptionalAction<void()> primary;
    Option<MediaActivation>    origin;
    MediaKind                  placeholder_kind { MediaKind::Song };
    bool                       radio_artwork {}, pending {};

    auto clone() const -> LiveHomeCard {
        return { .title            = title.clone(),
                 .detail           = detail.clone(),
                 .badge            = badge.clone(),
                 .cover            = cover.clone(),
                 .primary          = primary,
                 .origin           = origin.clone(),
                 .placeholder_kind = placeholder_kind,
                 .radio_artwork    = radio_artwork,
                 .pending          = pending };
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
    HomeCards                    cards;
    HomeRadios                   radios;
    BrowseRows                   media;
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

auto recommendation_click(HomeCardAction action, const Option<MediaKey>& target, i64 radio_id,
                          ActivateHomeCard activate) -> cx::OptionalAction<void()> {
    if (action == HomeCardAction::None ||
        (action == HomeCardAction::Radio ? radio_id == i64() : ! target))
        return {};
    return [action, target = target.clone(), radio_id, activate] {
        activate({ action, target.clone(), radio_id });
    };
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

auto card_placeholder(const LiveHomeCard& entry, Scalar side, const mat::Theme& theme)
    -> cx::Element {
    if (! entry.radio_artwork) return cover_placeholder(entry.placeholder_kind, side, theme);
    const auto extent = rstd::cmp::min(48.0, side / 2);
    auto icon = mat::symbol(icons::shuffle(), extent, theme.colors.on_surface_variant).unwrap();
    return cx::stack(
        { .modifier         = cx::Modifier {}
                                  .size(side, side)
                                  .background(theme.colors.surface_container_highest, cover_radius),
          .hit_test_visible = false },
        { rstd::move(icon)
              .width(extent)
              .height(extent)
              .align_x(Alignment::Center)
              .align_y(Alignment::Center) });
}

[[vui::compose]]
auto card_caption(ref<str> title, ref<str> detail, Scalar side, Color color) -> cx::Element {
    auto labels = cx::elements({ media_label(title, mat::TypographyRole::BodyMedium, color) });
    if (! detail.is_empty())
        labels.push(media_label(detail, mat::TypographyRole::BodySmall, color.opacity(.6f)));
    return cx::column(
               { .modifier = cx::Modifier {}.width(rstd::cmp::max(Scalar(0), side - 8)).padding(8),
                 .gap      = 4,
                 .hit_self = false },
               rstd::move(labels))
        .align_x(Alignment::Center);
}

[[vui::compose]]
auto home_card_overlays(const LiveHomeCard& entry, Scalar side) -> cx::Element {
    if (! entry.pending && entry.badge.is_empty()) return cx::fragment();
    const auto       theme = mat::current_theme();
    Vec<cx::Element> layers;
    if (entry.pending) {
        layers.push(
            cx::stack({ .modifier = cx::Modifier {}.background(theme.colors.surface, 20).padding(8),
                        .hit_test_visible = false },
                      { mat::circular_progress_indicator(
                          { .extent = Some(Scalar(24)), .label = l10n::browse::loading_radio() }) })
                .align_x(Alignment::Center)
                .align_y(Alignment::Center)
                .key(cx::Key { "home-radio-loading"_str }));
    }
    if (! entry.badge.is_empty()) {
        layers.push(
            cx::native(
                LayoutKind::Stack,
                {
                    .style    = { .layout    = { .max_width =
                                                     Some(rstd::cmp::max(Scalar(0), side - 16)) },
                                  .transform = { .tx = 8, .ty = 8 },
                                  .hit_test_visible = false },
                    .modifier = cx::Modifier {}.background(theme.colors.surface, 4).padding(4),
                },
                cx::elements({ media_label(entry.badge.as_str(),
                                           mat::TypographyRole::LabelSmall,
                                           theme.colors.on_surface) }))
                .key(cx::Key { "home-badge"_str }));
    }
    return cx::stack({ .modifier = cx::Modifier {}.size(side, side), .hit_test_visible = false },
                     rstd::move(layers));
}

[[vui::compose]]
auto live_home_card(const LiveHomeCard& entry, Scalar side, const MediaFocusTarget& focus)
    -> cx::Element {
    const auto theme       = mat::current_theme();
    auto       placeholder = card_placeholder(entry, side, theme);
    auto       caption =
        card_caption(entry.title.as_str(), entry.detail.as_str(), side, theme.colors.on_surface);
    const auto target     = cx::node();
    auto       appearance = mat::card_style(theme, mat::CardVariant::Elevated);
    appearance.shape      = mat::ShapeSpec::rounded(cover_radius);
    auto card =
        mat::card(
            {
                .on_click = entry.primary,
                .variant  = mat::CardVariant::Elevated,
                .style    = Some(appearance),
                .content =
                    [cover       = entry.cover.clone(),
                     placeholder = rstd::move(placeholder),
                     caption     = rstd::move(caption),
                     target,
                     side] {
                        auto artwork =
                            cover ? cover_art(*cover, side, placeholder, 0) : placeholder;
                        return cx::column(
                            { .modifier = cx::Modifier {}.width(side), .hit_self = false },
                            { card_hover_artwork(rstd::move(artwork), target, side, cover_radius),
                              caption });
                    },
            })
            .reference(target);
    if (focus && entry.origin) {
        const auto& origin = *entry.origin;
        card               = focus->attach(origin.key.kind,
                                           origin.key.id.as_str(),
                                           origin.section,
                                           rstd::move(card),
                                           true,
                                           origin.item_key);
    }
    return cx::stack({ .modifier = cx::Modifier {}.width(side), .hit_self = false },
                     { rstd::move(card), home_card_overlays(entry, side) });
}

struct LiveHomeActions {
    ActivateMedia    open;
    ActivateHomeCard activate;

    auto operator==(const LiveHomeActions&) const -> bool = default;
};

[[vui::compose]]
auto recommendation_card(const LiveShelfRows& source, Index index, unsigned section,
                         const LiveHomeActions& actions) -> LiveHomeCard {
    const auto&                open     = actions.open;
    const auto&                activate = actions.activate;
    const auto&                item     = (*source.cards.get())[usize(index)];
    const auto*                radio    = home_radio(source.radios, item.radio_id);
    Option<MediaActivation>    origin;
    cx::OptionalAction<void()> primary;
    if (item.primary == HomeCardAction::Open && item.target) {
        origin  = Some(MediaActivation {
            .key = *item.target, .section = section, .item_key = cx::Key { item.key.as_str() } });
        primary = media_click(*origin, open);
    } else if (item.primary != HomeCardAction::Radio || ! radio || ! radio->busy) {
        primary = recommendation_click(item.primary, item.target, item.radio_id, activate);
    }
    return { .title  = item.title.clone(),
             .detail = radio_detail(
                 radio, store_text(browse_subtitle(item.detail.as_str(), item.counts).as_str())),
             .badge   = item.badge.clone(),
             .cover   = item.dynamic_cover ? (radio ? radio->cover.clone() : None<MediaKey>())
                                           : item.cover.clone(),
             .primary = rstd::move(primary),
             .origin  = rstd::move(origin),
             .placeholder_kind = item.cover    ? item.cover->kind
                                 : item.target ? item.target->kind
                                               : MediaKind::Song,
             .radio_artwork    = item.dynamic_cover,
             .pending          = item.dynamic_cover && radio && (radio->loading || radio->busy) };
}

[[vui::compose]]
auto shelf_card_model(const LiveShelfRows& source, Index index, unsigned section,
                      const LiveHomeActions& actions) -> LiveHomeCard {
    if (source.media) {
        const auto&     item = (*source.media.get())[usize(index)];
        MediaActivation origin { .key = item.key, .section = section };
        return { .title            = item.title.clone(),
                 .detail           = store_text(browse_subtitle(item).as_str()),
                 .cover            = Some(MediaKey(item.key)),
                 .primary          = media_click(origin, actions.open),
                 .origin           = Some(rstd::move(origin)),
                 .placeholder_kind = item.key.kind };
    }
    if (source.listed_radios) {
        const auto& radio      = source.radio_at(index);
        const auto& definition = radio.definition;
        auto        action =
            radio.busy
                ? cx::OptionalAction<void()> {}
                : recommendation_click(HomeCardAction::Radio, {}, definition->id, actions.activate);
        return { .title         = definition->name.clone(),
                 .detail        = radio_detail(&radio, definition->description.clone()),
                 .cover         = radio.cover.clone(),
                 .primary       = rstd::move(action),
                 .radio_artwork = true,
                 .pending       = radio.loading || radio.busy };
    }
    return recommendation_card(source, index, section, actions);
}

[[vui::compose]]
auto live_shelf_card(const LiveShelfRows& source, Index index, unsigned section, Scalar side,
                     const LiveHomeActions& actions, const MediaFocusTarget& focus) -> cx::Element {
    return live_home_card(shelf_card_model(source, index, section, actions), side, focus);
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
    return cx::row({ .modifier = cx::Modifier {}.width(width).padding(Insets { .left = left }),
                     .hit_self = false },
                   { rstd::move(content) });
}

struct [[pmacro::derive("rstd::PartialEq")]] ShelfLayout {
    Scalar width, left, right, side;
};

[[vui::compose]]
auto live_home_shelf(String title, const LiveShelf& item, ShelfLayout layout, cx::LazyState scroll,
                     LiveHomeActions actions, const MediaFocusTarget& focus) -> cx::Element {
    const auto& [section, rows]           = item;
    const auto [width, left, right, side] = layout;
    const auto count                      = rows.count();
    auto       content                    = cx::remember_lazy_content(
        { cx::by_identity(rows.cards),
          cx::by_identity(rows.radios),
          cx::by_identity(rows.media),
          cx::by_identity(rows.listed_radios),
          section,
          side,
          cx::StableValue { actions },
          cx::by_identity(focus) },
        [&](cx::LazyListScope& list) {
            list.items(count,
                       {
                           .key =
                               [rows](Index index) {
                                   return live_shelf_key(rows, index);
                               },
                       },
                       [rows, section, side, actions, focus](Index index) {
                           return live_shelf_card(rows, index, section, side, actions, focus);
                       });
        });
    auto shelf = cx::lazy_row(
        {
            .state            = scroll,
            .padding          = { left, 0, right, 0 },
            .spacing          = card_gap,
            .estimated_extent = side,
            .cross_alignment  = Alignment::Start,
            .modifier         = cx::Modifier {}.size(width, side + caption_height),
        },
        rstd::move(content));
    auto heading =
        shelf_heading(title, width - left - right, scroll, count, width - left - right >= 152);
    return cx::with_semantics(
        cx::column(
            { .modifier = cx::Modifier {}.width(width), .gap = heading_gap, .hit_self = false },
            { home_inset(rstd::move(heading), width, left), rstd::move(shelf) }),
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

struct HomeFeedStatus {
    Rc<const rstd::string::SmallStr> message;
    HomeRadioError                   radio_error;
    bool                             loading, has_provider, empty;

    auto failed() const -> bool {
        return (message && ! message->is_empty()) || radio_error != HomeRadioError::None;
    }

    auto visible() const -> bool { return failed() || loading || ! has_provider || empty; }
};

[[vui::compose]]
auto home_feed_label(const HomeFeedStatus& status) -> String {
    if (status.failed()) return home_error_text(status.message, status.radio_error);
    if (status.loading) return l10n::browse::loading_recommendations();
    if (! status.has_provider) return l10n::browse::no_recommendation_provider();
    return l10n::browse::no_recommendations();
}

[[vui::compose]]
auto live_home_status(const HomeFeedStatus& status, ShelfLayout layout) -> cx::Element {
    auto       message = home_feed_label(status);
    const auto theme   = mat::current_theme();
    auto       row     = cx::row(
        { .modifier = cx::Modifier {}.width(layout.width - layout.left - layout.right),
          .gap      = 12,
          .vertical = Some(Alignment::Center),
          .hit_self = false },
        [&](cx::RowScope& items) {
            if (status.loading)
                items.add(cx::stack({ .hit_self = false },
                                    { mat::circular_progress_indicator(
                                        { .extent = Some(Scalar(20)),
                                          .label  = l10n::browse::loading_recommendations() }) }));
            if (! message.is_empty())
                items.add(mat::text({
                    .value    = rstd::move(message),
                    .role     = mat::TypographyRole::BodyMedium,
                    .color    = Some(Color(status.failed() ? theme.colors.error
                                                           : theme.colors.on_surface_variant)),
                    .modifier = items.weight(1),
                    .wrap     = Some(TextWrap::WordOrCharacter),
                }));
        });
    return home_inset(rstd::move(row), layout.width, layout.left);
}

auto live_shelf_layout(Scalar width, Insets margins) -> ShelfLayout {
    const auto left      = rstd::cmp::min(margins.left, width / 8);
    const auto right     = rstd::cmp::min(margins.right, width / 8);
    const auto available = width - left - right;
    const auto columns = rstd::cmp::max(Index(1), Index((available + card_gap) / (140 + card_gap)));
    const auto side    = (available + card_gap) / columns - card_gap;
    return { width, left, right, side };
}

[[vui::compose]]
void position_last_played(HomeViewport* scrolling, BrowseRows last_played) {
    if (last_played && ! BrowseRows::ptr_eq(last_played, scrolling->positioned_last_played)) {
        cx::on_commit([scrolling, last_played](cx::CommittedContext&) -> cx::ComposeResult<empty> {
            if (BrowseRows::ptr_eq(last_played, scrolling->positioned_last_played))
                return Ok(empty {});
            auto reset = scrolling->shelves[last_played_section - 1].request_scroll_to_item(0);
            if (reset.is_err())
                return Err(cx::ComposeError(cx::ComposeStage::Action, Some(reset.unwrap_err())));
            scrolling->positioned_last_played = last_played;
            return Ok(empty {});
        });
    }
}

struct LiveShelves {
    LiveShelf      sections[5];
    HomeFeedStatus status;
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
    return { .sections = {
        { for_you_section, for_you },
        { home_radio_section, radios },
        { recommended_mixes_section, recommended },
        { recently_added_section, { .media = local_shelf_rows(home, recently_added_section) } },
        { last_played_section, { .media = last_played } },
    }, .status = { .message = feed.error,
                    .radio_error = feed.radio_error,
                    .loading = feed.loading,
                    .has_provider = feed.provider_available,
                    .empty = !for_you.count() && !radios.count() && !recommended.count() } };
}

[[vui::compose]]
auto live_shelf_title(const HomeData& home, const LiveShelf& shelf) -> String {
    if (shelf.rows.media &&
        (shelf.section == recently_added_section || shelf.section == last_played_section)) {
        if (const auto* source = local_shelf(home, shelf.section)) return home_shelf_title(*source);
    }
    return shelf_title(shelf.section);
}

[[vui::compose]]
auto remember_home_shelves(const LiveHomePageArgs& args, const ShelfLayout& layout)
    -> cx::LazyContent {
    const auto&           home      = args.home;
    const auto&           feed      = args.feed;
    const auto&           focus     = args.focus;
    auto*                 scrolling = args.scrolling;
    const LiveHomeActions actions { args.open, args.activate };
    const auto [sections, status] = live_shelves(home, *feed, scrolling);
    return cx::remember_lazy_content(
        { cx::by_identity(home),
          cx::by_identity(feed),
          cx::StableValue { layout },
          cx::StableValue { actions },
          cx::by_identity(focus),
          scrolling->shelves[for_you_section - 1],
          scrolling->shelves[home_radio_section - 1],
          scrolling->shelves[recommended_mixes_section - 1],
          scrolling->shelves[recently_added_section - 1],
          scrolling->shelves[last_played_section - 1] },
        [&](cx::LazyListScope& list) {
            for (const auto& shelf : sections) {
                if (shelf.section == home_radio_section && status.visible()) {
                    list.item({ .key = Some(cx::Key { "live-home-status"_str }) },
                              [status, layout] {
                                  return live_home_status(status, layout);
                              });
                }
                if (! shelf.rows.count()) continue;
                auto       key        = cx::Key { Serial(shelf.section) };
                const auto row_scroll = scrolling->shelves[shelf.section - 1];
                list.item({ .key          = Some(rstd::move(key)),
                            .content_type = Some(cx::Key { "live-home-shelf"_str }) },
                          [shelf, home, layout, row_scroll, actions, focus] {
                              auto title = live_shelf_title(home, shelf);
                              return live_home_shelf(
                                  rstd::move(title), shelf, layout, row_scroll, actions, focus);
                          });
            }
        });
}

} // namespace

[[vui::compose]]
auto live_home_page(LiveHomePageArgs args) -> cx::Element {
    const auto viewport = args.viewport;
    if (! viewport.valid() || viewport.width <= 0 || viewport.height <= 0) return {};
    cx::require(bool(args.feed), "Missing home recommendations"_str);
    const auto page    = cx::read(page_context).value;
    const auto layout  = live_shelf_layout(viewport.width, page.margins);
    auto       shelves = remember_home_shelves(args, layout);
    // The scrollbar measures the viewport, not the padded scroll content.
    const auto scroll = cx::node();
    auto       list   = cx::lazy_column(
        {
            .state            = args.scrolling->page,
            .padding          = home_scroll_padding(page.margins),
            .content_padding  = page.content_padding,
            .estimated_extent = heading_height + heading_gap + layout.side + caption_height,
            .modifier         = cx::Modifier {}.size(layout.width, viewport.height),
            .reference        = scroll,
        },
        rstd::move(shelves));
    return page_scrollbar(rstd::move(list), scroll);
}
} // namespace qcm::vui_ui
