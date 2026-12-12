export module qcm.vui_ui:preview.collection;
import :l10n.browse;
import :media.browse;
import :media.actions;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace
{
using namespace vui;

constexpr unsigned collection_section = 0;
constexpr Scalar   max_content_width  = 840;
constexpr Scalar   wide_header_width  = 520;
constexpr Scalar   max_cover_extent   = 176;

auto collection_label(ref<str> value, const mat::Theme& theme, mat::TypographyRole role,
                      Color color, Index max_lines, Alignment alignment) -> cx::Element {
    auto format      = theme.typography.get(role).format();
    format.max_lines = max_lines;
    format.overflow  = TextOverflow::Ellipsis;
    if (alignment == Alignment::Center) format.alignment = TextAlignment::Center;
    return cx::with_semantics(
        cx::text(value).format(format).color(color).align_x(alignment).hit_test_visible(false),
        { .role = SemanticsRole::Text, .label = String::make(value) });
}

[[vui::compose]]
auto collection_header(CollectionData data, Scalar width) -> cx::Element {
    const auto  theme     = mat::current_theme();
    const auto& heading   = data->heading;
    const auto  kind      = heading.key.kind;
    const bool  artist    = kind == MediaKind::Artist || kind == MediaKind::AlbumArtist;
    const bool  wide      = width >= wide_header_width;
    const auto  alignment = wide ? Alignment::Start : Alignment::Center;
    const auto  extent    = rstd::cmp::min(max_cover_extent, width / 2);
    const auto  gap       = wide ? Scalar(24) : Scalar(12);
    const auto  color     = artist                        ? theme.colors.secondary_container
                            : kind == MediaKind::Playlist ? theme.colors.primary_container
                                                          : theme.colors.surface_container_highest;

    auto cover = cx::native(LayoutKind::Leaf)
                     .style(NodeStyleBuilder {}
                                .width(extent)
                                .height(extent)
                                .horizontal(Alignment::Center)
                                .vertical(Alignment::Center)
                                .background(color)
                                .radius(artist ? extent / 2 : Scalar(8))
                                .hit_test_visible(false)
                                .build());
    const auto subtitle = browse_subtitle(heading);
    auto       text     = cx::elements({ collection_label(browse_title(heading).as_str(),
                                                          theme,
                                                          mat::TypographyRole::HeadlineMedium,
                                                          theme.colors.on_surface,
                                                          2,
                                                          alignment) });
    if (! subtitle.is_empty()) {
        text.push(collection_label(subtitle.as_str(),
                                   theme,
                                   mat::TypographyRole::BodyMedium,
                                   theme.colors.on_surface_variant,
                                   3,
                                   alignment));
    }
    auto words = cx::column(rstd::move(text))
                     .width(wide ? width - extent - gap : width)
                     .align_y(Alignment::Center)
                     .gap(8)
                     .hit_self(false);
    return cx::native(wide ? LayoutKind::Row : LayoutKind::Column,
                      cx::elements({ rstd::move(cover), rstd::move(words) }))
        .align_x(Alignment::Stretch)
        .gap(gap)
        .hit_self(false);
}

[[vui::compose]]
auto collection_empty_message(const CollectionData& data) -> String {
    if (! data) return l10n::browse::no_items();
    switch (data->heading.key.kind) {
    case MediaKind::Playlist: return l10n::browse::no_songs();
    case MediaKind::Artist:
    case MediaKind::AlbumArtist: return l10n::browse::no_albums();
    default: return l10n::browse::no_items();
    }
}

[[vui::compose]]
auto collection_row(BrowseRows rows, CollectionData detail, Index index, Index count,
                    ActivateMedia activate, MediaFocusTarget focus, MediaActionsHandle actions)
    -> cx::Element {
    const auto&       entry = (*rows.get())[usize(index)];
    mat::ListItemArgs args {
        .headline   = browse_title(entry),
        .supporting = browse_subtitle(entry),
        .on_click =
            [key = entry.key, activate] {
                activate({ .key = key, .section = collection_section });
            },
        .segment = mat::list_item_segment(index, count),
    };
    if (actions && entry.key.kind == MediaKind::Song) {
        args.trailing = [mount = *actions.get(), rows, detail, index] {
            const auto& row = (*rows.get())[usize(index)];
            return media_actions_button(mount,
                                        row.key,
                                        row.title.as_str(),
                                        detail ? Some(MediaKey(detail->heading.key))
                                               : None<MediaKey>());
        };
    }
    auto item = mat::list_item(rstd::move(args));
    return focus ? focus->attach(
                       entry.key.kind, entry.key.id.as_str(), collection_section, rstd::move(item))
                 : rstd::move(item);
}

[[vui::compose]]
auto collection_view(BrowseRows rows, CollectionData detail, ActivateMedia activate, Size viewport,
                     cx::LazyState scroll, MediaFocusTarget focus, MediaActionsHandle actions)
    -> cx::Element {
    if (! finite(viewport.width) || ! finite(viewport.height) || viewport.width <= 0 ||
        viewport.height <= 0)
        return {};

    const auto width = rstd::cmp::min(viewport.width, max_content_width);
    const auto inset = rstd::cmp::min(Scalar(16), width / 8);
    const auto top   = rstd::cmp::min(Scalar(8), viewport.height / 8);

    if (detail) rows = detail->rows;
    const auto length = rows ? rows->len() : usize {};
    cx::require(length <= usize(~Index {}), "Too many collection items"_str);
    const auto count = Index(length.to_primitive());
    const auto header_width = detail ? width - 2 * inset : Scalar(0);
    auto       content      = cx::remember_lazy_content(
        { cx::by_identity(rows),
          cx::by_identity(detail),
          header_width,
          activate,
          cx::by_identity(focus),
          cx::by_identity(actions) },
        [&](cx::LazyListScope& list) {
            if (detail) {
                list.item({ .key          = Some(cx::Key { Serial(0) }),
                            .content_type = Some(cx::Key { "collection-header"_str }) },
                          [detail, header_width] {
                              return collection_header(detail, header_width);
                          });
            }
            if (! count) {
                list.item({ .key          = Some(cx::Key { Serial(1) }),
                            .content_type = Some(cx::Key { "collection-empty"_str }) },
                          [detail] {
                              const auto theme = mat::current_theme();
                              return cx::Stack { collection_label(
                                                     collection_empty_message(detail).as_str(),
                                                     theme,
                                                     mat::TypographyRole::BodyMedium,
                                                     theme.colors.on_surface_variant,
                                                     2,
                                                     Alignment::Center) }
                                  .padding(8)
                                  .hit_self(false);
                          });
                return;
            }
            list.items(count,
                       {
                           .key =
                               [rows](Index index) {
                                   const auto& key = (*rows.get())[usize(index)].key;
                                   const auto  name =
                                       rstd::format("{}:{}", unsigned(key.kind), key.id.as_str());
                                   return cx::Key { name.as_str() };
                               },
                           .content_type =
                               [](Index) {
                                   return cx::Key { "collection-row"_str };
                               },
                       },
                       [rows, detail, count, activate, focus, actions](Index index) {
                           return collection_row(
                               rows, detail, index, count, activate, focus, actions);
                       });
        });

    auto list = cx::lazy_column({ .state                   = scroll,
                                  .padding                 = { inset, top, inset, 2 * top },
                                  .spacing                 = mat::list_item_segment_gap(),
                                  .estimated_extent        = 64,
                                  .max_materialized        = 160,
                                  .retained_slots_per_type = 4 },
                                rstd::move(content))
                    .width(width)
                    .height(viewport.height)
                    .align_x(Alignment::Center);
    return cx::Stack { rstd::move(list) }
        .width(viewport.width)
        .height(viewport.height)
        .hit_self(false);
}
} // namespace

export [[vui::compose]]
auto collection_list(BrowseRows rows, ActivateMedia activate, vui::Size viewport,
                     cx::LazyState scroll, MediaFocusTarget focus) -> cx::Element {
    return collection_view(rows, {}, activate, viewport, scroll, focus, {});
}

export [[vui::compose]]
auto collection_detail(CollectionData data, ActivateMedia activate, vui::Size viewport,
                       cx::LazyState scroll, MediaFocusTarget focus,
                       MediaActionsHandle actions = {}) -> cx::Element {
    return collection_view({}, data, activate, viewport, scroll, focus, actions);
}
} // namespace qcm::vui_ui
