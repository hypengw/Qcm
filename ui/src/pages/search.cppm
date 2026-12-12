export module qcm.vui_ui:pages.search;
import :components.page_context;
import :l10n.browse;
import :media.browse;
import :images.covers;
import :icons;
import :pages.library;
import :media.actions;
import :components.page_scrollbar;
import :media.song_row;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
enum class SearchCategory
{
    Song,
    Album,
    Artist
};

struct SearchData {
    AlbumLibraryData albums;
    BrowseRows       songs, artists;
};

struct LiveSearchPage {
    BrowseRows                       rows;
    bool                             loading {}, has_more {}, submitted {};
    rstd::rc::Rc<const rstd::string::SmallStr> error;

    auto clone() const -> LiveSearchPage {
        return *this;
    }
};

using SubmitSearch = cx::Action<void(SearchCategory)>;
} // namespace qcm::vui_ui

export template<>
struct rstd::Impl<rstd::clone::Clone, qcm::vui_ui::LiveSearchPage>
    : rstd::DefaultInImpl<rstd::clone::Clone, qcm::vui_ui::LiveSearchPage> {
    auto clone() const -> qcm::vui_ui::LiveSearchPage { return this->self().clone(); }
};

namespace qcm::vui_ui
{
struct [[pmacro::derive("rstd::Clone")]] SearchResultsArgs {
    LiveSearchPage      page;
    ActivateMedia       open;
    cx::LazyState       scroll;
    vui::Size           size;
    vui::Insets         insets;
    vui::PaddingValues  content_padding;
    bool                wide;
    cx::Action<void()>  retry;
    Option<CurrentSong> current_song;
    MediaActionsHandle  actions;
    MediaFocusTarget    focus;
};

namespace
{
using namespace vui;

using Messages     = l10n::browse::Messages;
using MessageLabel = String (Messages::*)() const;

struct CategoryLabel {
    SearchCategory category;
    MessageLabel   label, field_label, filter_label;
};

constexpr CategoryLabel categories[] {
    { SearchCategory::Song, &Messages::songs, &Messages::search_songs, &Messages::song },
    { SearchCategory::Album, &Messages::albums, &Messages::search_albums, &Messages::search_album },
    { SearchCategory::Artist,
      &Messages::artists,
      &Messages::search_artists,
      &Messages::search_artist },
};

struct SearchRow {
    MediaKind kind;
    ref<str>  id, title, subtitle;
    const BrowseEntry* entry {};
};

struct SearchSource {
    AlbumLibraryData albums;
    BrowseRows       rows;

    auto size() const -> usize {
        if (albums) return albums->len();
        return rows ? rows->len() : usize {};
    }

    auto operator[](usize index) const -> SearchRow {
        if (albums) {
            const auto& album = (*albums.get())[index];
            return {
                MediaKind::Album, album.id.as_str(), album.title.as_str(), album.artist.as_str()
            };
        }
        const auto& row = (*rows.get())[index];
        return {
            row.key.kind, row.key.id.as_str(), row.title.as_str(), row.subtitle.as_str(), &row
        };
    }
};

auto search_source(const SearchData& data, SearchCategory category) -> SearchSource {
    switch (category) {
    case SearchCategory::Song: return { .rows = data.songs };
    case SearchCategory::Album: return { .albums = data.albums };
    case SearchCategory::Artist: return { .rows = data.artists };
    }
    return {};
}

auto ascii_lowercase(ref<str> value) -> String {
    auto lower = String::make(value);
    lower.as_mut_str().make_ascii_lowercase();
    return lower;
}

auto matching_rows(const SearchSource& source, ref<str> query, SearchCategory category)
    -> Vec<usize> {
    Vec<usize> matches;
    const auto needle   = ascii_lowercase(query);
    const auto contains = [&](ref<str> text) {
        return ascii_lowercase(text).as_str().contains(needle.as_str());
    };
    const auto count = source.size();
    for (usize index {}; index < count; ++index) {
        const auto row = source[index];
        if (contains(row.title) || (category != SearchCategory::Artist && contains(row.subtitle)))
            matches.push(usize(index));
    }
    return matches;
}

[[vui::compose]]
auto category_switch(SearchCategory category, SubmitSearch submit, Scalar width) -> cx::Element {
    Vec<mat::SegmentedButtonItem> items;
    const auto                    messages = l10n::browse::messages();
    for (const auto& entry : categories)
        items.push({ .key      = cx::Key { Serial(entry.category) },
                     .label    = (messages.*entry.label)(),
                     .selected = category == entry.category });
    return mat::single_choice_segmented_button_row(
               {
                   .items = rstd::move(items),
                   .on_selected =
                       [category, submit](cx::Key key) {
                           for (const auto& entry : categories) {
                               if (entry.category == category ||
                                   key != cx::Key { Serial(entry.category) })
                                   continue;
                               submit(entry.category);
                               break;
                           }
                       },
                   .options = { .show_default_icon = false },
               })
        .style(NodeStyleBuilder {}.max_width(width).height(48).build());
}

[[vui::compose]]
auto no_results(Size size) -> cx::Element {
    const auto     theme   = mat::current_theme();
    const auto     message = l10n::browse::no_results();
    auto           format  = theme.typography.get(mat::TypographyRole::BodyMedium).format();
    format.alignment       = TextAlignment::Center;
    format.max_lines       = 1;
    format.overflow        = TextOverflow::Ellipsis;
    auto label = cx::with_semantics(cx::text(message.as_str())
                                        .format(format)
                                        .color(theme.colors.on_surface_variant)
                                        .align_x(Alignment::Center)
                                        .align_y(Alignment::Center)
                                        .hit_test_visible(false),
                                    { .role = SemanticsRole::Text, .label = message.clone() });
    return cx::Stack { rstd::move(label) }.width(size.width).height(size.height).hit_self(false);
}

[[vui::compose]]
auto remember_search_matches(const SearchSource& source, ref<str> query, SearchCategory category)
    -> rstd::rc::Rc<const Vec<usize>> {
    return cx::remember({ cx::by_identity(source.albums),
                          cx::by_identity(source.rows),
                          category,
                          cx::Key { query } },
                        [&] {
                            auto indices = matching_rows(source, query, category);
                            cx::require(indices.len() <= usize(~Index {}),
                                        "Too many search results"_str);
                            return rstd::rc::make_rc<Vec<usize>>(rstd::move(indices)).to_const();
                        });
}

[[vui::compose]]
auto search_results(SearchSource source, ref<str> query, SearchCategory category,
                    ActivateMedia activate, Size size, cx::LazyState scroll, MediaFocusTarget focus)
    -> cx::Element {
    const auto matches = remember_search_matches(source, query, category);
    if (matches->is_empty()) return no_results(size);
    const auto count = Index(matches->len().to_primitive());
    auto       content = cx::remember_lazy_content(
        { cx::by_identity(source.albums),
          cx::by_identity(source.rows),
          cx::by_identity(matches),
          activate,
          cx::by_identity(focus) },
        [&](cx::LazyListScope& list) {
            list.items(count,
                       {
                           .key =
                               [source, matches](Index index) {
                                   const auto row = source[(*matches.get())[usize(index)]];
                                   const auto key =
                                       rstd::format("{}:{}", unsigned(row.kind), row.id);
                                   return cx::Key { key.as_str() };
                               },
                           .content_type =
                               [](Index) {
                                   return cx::Key { "search-result"_str };
                               },
                       },
                       [source, matches, count, activate, focus](Index index) -> cx::Element {
                           const auto row  = source[(*matches.get())[usize(index)]];
                           auto       item = mat::list_item({
                               .headline =
                                   row.entry ? browse_title(*row.entry) : String::make(row.title),
                               .supporting = row.entry ? browse_subtitle(*row.entry)
                                                       : String::make(row.subtitle),
                               .on_click =
                                   [key = MediaKey { row.kind, row.id }, activate] {
                                       activate({ .key = key, .section = 0 });
                                   },
                               .segment = mat::list_item_segment(index, count),
                           });
                           return focus ? focus->attach(row.kind, row.id, 0, rstd::move(item))
                                        : rstd::move(item);
                       });
        });
    return cx::lazy_column({ .state            = scroll,
                             .padding          = { 0, 0, 0, 16 },
                             .spacing          = mat::list_item_segment_gap(),
                             .estimated_extent = 64 },
                           rstd::move(content))
        .width(size.width)
        .height(size.height);
}

constexpr Scalar search_bar_height = 56;
constexpr Scalar filter_height     = 32;
constexpr Scalar header_gap        = 16;
constexpr Scalar results_gap       = 8;

constexpr PathCommand selected_mark[] {
    { PathVerb::Move, { 9, 16.17 } },
    { PathVerb::Line, { 4.83, 12 } },
    { PathVerb::Line, { 3.41, 13.41 } },
    { PathVerb::Line, { 9, 19 } },
    { PathVerb::Line, { 21, 7 } },
    { PathVerb::Line, { 19.59, 5.59 } },
    { PathVerb::Close },
};

template<const auto& Commands>
auto search_mark(Scalar size, Color color) -> cx::Element {
    static constexpr mat::IconPathSegment segment[] {
        { 0, slice<PathCommand>::from_array(Commands), {} }
    };
    return mat::symbol({ slice<mat::IconPathSegment>::from_array(segment) }, size, color).unwrap();
}

[[vui::compose]]
auto editable_search_bar(const TextEdit& edit, SearchCategory category, SubmitSearch submit,
                         Scalar width) -> cx::Element {
    return mat::editable_search_bar({
                                        .query = edit.clone(),
                                        .on_submit =
                                            [category, submit](ref<str>) {
                                                submit(category);
                                            },
                                    })
        .style(NodeStyleBuilder {}.width(width).build());
}

[[vui::compose]]
auto search_filters(SearchCategory category, SubmitSearch submit, Scalar width) -> cx::Element {
    const auto         theme       = mat::current_theme();
    auto               local_color = mat::chip_colors(theme, mat::ChipVariant::Filter);
    local_color.disabled           = local_color.normal;
    Vec<cx::Element> chips;
    chips.push(mat::filter_chip({
        .label    = l10n::browse::local(),
        .selected = false,
        .on_click =
            [] {
            },
        .enabled         = false,
        .colors          = Some(rstd::move(local_color)),
        .content_padding = Some(Insets { 16, 0, 8, 0 }),
        .trailing =
            [](const mat::ChipContentScope& scope) {
                return mat::symbol(icons::expand_more(), scope.icon_size, scope.color).unwrap();
            },
    }));

    const auto messages = l10n::browse::messages();
    for (const auto& entry : categories) {
        const auto     next     = entry.category;
        const bool     selected = category == next;
        mat::FilterChipArgs args {
            .label    = (messages.*entry.filter_label)(),
            .selected = selected,
            .on_click =
                [category, submit, next] {
                    if (category != next) submit(next);
                },
            .content_padding = Some(Insets { selected ? Scalar(8) : Scalar(16), 0, 16, 0 }),
        };
        if (selected)
            args.leading = [](const mat::ChipContentScope& scope) {
                return search_mark<selected_mark>(scope.icon_size, scope.color);
            };
        chips.push(mat::filter_chip(rstd::move(args)).key(cx::Key { Serial(next) }));
    }
    return cx::scroll_view(
               cx::row(rstd::move(chips)).gap(4),
               { .axes = { .horizontal = true, .vertical = false }, .motion = { .enabled = true } })
        .width(width)
        .height(filter_height);
}

[[vui::compose]]
auto live_search_song_row(BrowseRows rows, Index index, Index count, ActivateMedia open,
                          const Option<CurrentSong>& current_song,
                          const MediaActionsHandle& actions, bool wide) -> cx::Element {
    const auto& key = (*rows.get())[usize(index)].key;
    const auto song_id = key.numeric_id().unwrap_or(i64());
    const bool  current = current_song && is_current_song(cx::read(*current_song), song_id);
    const auto  model         = song_row_model(song_id, actions);
    const auto& row           = (*rows.get())[usize(index)];
    const auto  theme         = mat::current_theme();
    auto        colors        = mat::list_item_colors(theme, true);
    colors.normal.container   = theme.colors.surface;
    colors.disabled.container = theme.colors.surface;
    set_song_row_title_color(colors, current, theme);
    mat::ListItemArgs args {
        .headline          = String::make(row.title.as_str()),
        .supporting        = String::make(row.subtitle.as_str()),
        .state_description = current ? l10n::browse::current_track() : String(),
        .on_click =
            [key = row.key, open] {
                open({ .key = key, .section = 0 });
            },
        .enabled            = model.can_play,
        .segment            = mat::list_item_segment(index, count),
        .colors             = Some(rstd::move(colors)),
        .leading            = song_row_marker(index + 1, current, theme),
        .supporting_content = song_row_support_slot(row.subtitle.as_str(), model),
    };
    if (actions) {
        args.trailing = [actions, key = row.key, wide, model](const mat::ListItemScope& scope) {
            return song_row_trailing(model, actions, key, scope.headline(), ""_str, wide, scope);
        };
    }
    return mat::list_item(rstd::move(args));
}

[[vui::compose]]
auto live_search_row(BrowseRows rows, Index index, Index count, ActivateMedia open,
                     const MediaActionsHandle& actions, const MediaFocusTarget& focus)
    -> cx::Element {
    const auto& row = (*rows.get())[usize(index)];
    const auto        theme = mat::current_theme();
    mat::ListItemArgs args {
        .headline   = browse_title(row),
        .supporting = browse_subtitle(row),
        .on_click =
            [key = row.key, open] {
                open({ .key = key, .section = 0 });
            },
        .segment = mat::list_item_segment(index, count),
        .leading =
            [key = row.key, theme](const mat::ListItemScope&) {
                constexpr Scalar side = 48;
                auto             placeholder =
                    cx::Stack {}.style(NodeStyleBuilder {}
                                           .width(side)
                                           .height(side)
                                           .radius(8)
                                           .background(theme.colors.surface_container_highest)
                                           .hit_test_visible(false)
                                           .build());
                return cover_art(key, side, rstd::move(placeholder));
            },
        .content =
            [](const mat::ListItemScope& scope) {
                auto format      = scope.text_style.view();
                format.wrap      = TextWrap::WordOrCharacter;
                format.max_lines = 2;
                format.overflow  = TextOverflow::Ellipsis;
                return cx::text(scope.headline())
                    .format(format)
                    .color(scope.color)
                    .hit_test_visible(false);
            },
    };
    if (row.key.kind == MediaKind::Album && actions) {
        args.padding  = Some(Insets { 16, 8, 0, 8 });
        args.trailing = [key = row.key, mount = *actions.get()](const mat::ListItemScope& scope) {
            return media_actions_button(mount, key, scope.headline());
        };
    }
    auto item = mat::list_item(rstd::move(args));
    return focus ? focus->attach(row.key.kind, row.key.id.as_str(), 0, rstd::move(item))
                 : rstd::move(item);
}

[[vui::compose]]
auto search_status(bool loading, ref<str> error, cx::Action<void()> retry) -> cx::Element {
    if (loading)
        return cx::Stack { mat::circular_progress_indicator(
                               { .extent = Some(Scalar(32)),
                                 .label  = l10n::browse::loading_search_results() })
                               .style(NodeStyleBuilder {}.horizontal(Alignment::Center).build()) }
            .align_x(Alignment::Stretch)
            .padding(4)
            .hit_self(false);

    const auto theme  = mat::current_theme();
    auto       format = theme.typography.get(mat::TypographyRole::BodyMedium).format();
    format.alignment  = TextAlignment::Center;
    format.wrap       = TextWrap::WordOrCharacter;
    format.max_lines  = 3;
    format.overflow   = TextOverflow::Ellipsis;
    auto label        = cx::text(error)
                            .format(format)
                            .color(theme.colors.on_surface_variant)
                            .align_x(Alignment::Stretch)
                            .hit_test_visible(false);
    auto button = mat::button({
                                  .label    = l10n::browse::retry(),
                                  .on_click = retry,
                                  .variant  = mat::ButtonVariant::FilledTonal,
                              })
                      .style(NodeStyleBuilder {}.horizontal(Alignment::Center).build());
    return cx::Column { rstd::move(label), rstd::move(button) }
        .align_x(Alignment::Stretch)
        .padding(8)
        .gap(4)
        .hit_self(false);
}

struct SearchLayout {
    Scalar top;
    Size   header;
    Size   results;
    Insets padding;
};

auto search_layout(Size size, Insets page_margins) -> SearchLayout {
    const auto left          = rstd::cmp::min(page_margins.left + 12, size.width / 4);
    const auto right         = rstd::cmp::min(page_margins.right + 12, size.width / 4);
    const auto width         = size.width - left - right;
    const auto top           = page_margins.top;
    const auto header_height = search_bar_height + header_gap + filter_height;
    const auto body_height =
        rstd::cmp::max(Scalar(0), size.height - top - header_height - results_gap);
    return { .top     = top,
             .header  = { width, header_height },
             .results = { size.width, body_height },
             .padding = { left, 8, right, page_margins.bottom + 16 } };
}

[[vui::compose]]
auto live_results(SearchResultsArgs args) -> cx::Element {
    auto& [page,
           open,
           scroll,
           size,
           insets,
           content_padding,
           wide,
           retry,
           current_song,
           actions,
           focus]         = args;
    const auto len        = page.rows ? page.rows->len() : usize {};
    const bool has_status = page.loading || (page.error && ! page.error->is_empty());
    cx::require(len <= usize(~Index {}) - (has_status ? usize(1) : usize()),
                "Too many search results"_str);
    const auto      count = Index(len.to_primitive());
    const auto      viewport = cx::node();
    auto            content =
        cx::remember_lazy_content(
            { cx::by_identity(page.rows),
              page.loading,
              cx::by_identity(page.error),
              open,
              retry,
              current_song_identity(current_song),
              cx::by_identity(actions),
              cx::by_identity(focus),
              wide },
            [&](cx::LazyListScope& list) {
                if (count)
                    list.items(page.rows,
                               { .key = browse_row_key,
                                 .content_type =
                                     [](const BrowseEntry& row) {
                                         return cx::Key { Serial(row.key.kind) };
                                     } },
                               [rows = page.rows,
                                count,
                                open,
                                current_song = rstd::move(current_song),
                                actions,
                                focus,
                                wide](Index index, const BrowseEntry& row) {
                                   if (row.key.kind == MediaKind::Song)
                                       return live_search_song_row(
                                           rows, index, count, open, current_song, actions, wide);
                                   return live_search_row(rows, index, count, open, actions, focus);
                               });
                if (has_status)
                    list.item({ .key = Some(cx::Key { "search-result-status"_str }) },
                              [loading = page.loading, error = page.error, retry]() {
                                  return search_status(
                                      loading, error ? error->as_str() : ""_str, retry);
                              });
            });
    auto list   = cx::lazy_column({ .state            = rstd::move(scroll),
                                    .padding          = insets,
                                    .content_padding  = content_padding,
                                    .spacing          = mat::list_item_segment_gap(),
                                    .estimated_extent = 72 },
                                  rstd::move(content))
                      .reference(viewport)
                      .width(size.width)
                      .height(size.height);
    auto layers = cx::elements({ page_scrollbar(rstd::move(list), viewport) });
    if (! has_status && page.submitted && ! count && ! page.has_more)
        layers.push(no_results(size).modifier(
            cx::Modifier {}.padding(content_padding).padding(Insets { .bottom = insets.bottom })));
    return cx::stack(rstd::move(layers))
        .style(NodeStyleBuilder {}
                   .width(size.width)
                   .height(size.height)
                   .clip({ true, Rect { 0, 0, size.width, size.height } })
                   .hit_self(false)
                   .build());
}
} // namespace

export struct [[pmacro::derive("rstd::Clone")]] SearchPageArgs {
    SearchData       data;
    vui::TextEdit    edit;
    String           submitted;
    SearchCategory   category;
    SubmitSearch     submit;
    ActivateMedia    activate;
    vui::Size        viewport;
    cx::LazyState    scroll;
    MediaFocusTarget focus;
};

export [[vui::compose]]
auto search_page(SearchPageArgs args) -> cx::Element {
    auto& [data, edit, submitted, category, submit, activate, viewport, scroll, focus] = args;
    if (viewport.width <= 0 || viewport.height <= 0) return {};

    constexpr Scalar gap             = 12;
    constexpr Scalar category_height = 48;
    const auto       padding =
        rstd::cmp::min(Scalar(16), rstd::cmp::min(viewport.width, viewport.height) / 8);
    const auto width        = viewport.width - 2 * padding;
    const auto field_height = rstd::cmp::min(Scalar(56), viewport.height - 2 * padding);
    const auto body_height =
        viewport.height - 2 * padding - field_height - 2 * gap - category_height;

    auto field =
        mat::text_field(
            {
                .model = edit.clone(),
                .label = (l10n::browse::messages().*categories[unsigned(category)].field_label)(),
                .placeholder = category == SearchCategory::Artist
                                   ? l10n::browse::search_artist_name()
                                   : l10n::browse::title_or_artist(),
                .on_submit =
                    [category, submit](const TextEditState&) {
                        submit(category);
                    },
                .input_action = TextInputAction::Search,
            })
            .style(NodeStyleBuilder {}.width(width).height(field_height).hit_self(false).build());
    auto children = cx::elements({ rstd::move(field) });
    if (body_height >= -gap) children.push(category_switch(category, submit, width));
    const auto needle = submitted.as_str()->trim_ascii();
    if (body_height > 0 && ! needle.is_empty())
        children.push(search_results(search_source(data, category),
                                     needle,
                                     category,
                                     activate,
                                     { width, body_height },
                                     scroll,
                                     focus));

    return cx::column(rstd::move(children))
        .width(viewport.width)
        .height(viewport.height)
        .padding(padding)
        .gap(gap)
        .hit_self(false);
}

export struct [[pmacro::derive("rstd::Clone")]] LiveSearchPageArgs {
    LiveSearchPage      page;
    vui::TextEdit       edit;
    SearchCategory      category;
    SubmitSearch        submit;
    ActivateMedia       open;
    cx::LazyState       scroll;
    vui::Size           size;
    bool                compact;
    cx::Action<void()>  retry;
    Option<CurrentSong> current_song {};
    MediaActionsHandle  actions {};
    MediaFocusTarget    focus {};
};

export [[vui::compose]]
auto live_search_page(LiveSearchPageArgs args) -> cx::Element {
    const auto size = args.size;
    if (size.width <= 0 || size.height <= 0) return {};
    const auto context                         = cx::read(page_context).value;
    const auto [top, header, results, padding] = search_layout(size, context.margins);
    Vec<cx::Element> children;
    if (top > 0) children.push(cx::native(LayoutKind::Leaf).height(top).hit_test_visible(false));
    children.push(
        cx::Column { editable_search_bar(args.edit, args.category, args.submit, header.width),
                     search_filters(args.category, args.submit, header.width) }
            .style(NodeStyleBuilder {}
                       .width(header.width)
                       .height(header.height)
                       .gap(header_gap)
                       .transform({ .tx = padding.left })
                       .hit_self(false)
                       .build()));
    if (results.height > 0) {
        children.push(cx::native(LayoutKind::Leaf).height(results_gap).hit_test_visible(false));
        children.push(live_results({ .page            = args.page,
                                     .open            = args.open,
                                     .scroll          = args.scroll,
                                     .size            = results,
                                     .insets          = padding,
                                     .content_padding = context.content_padding,
                                     .wide            = ! args.compact,
                                     .retry           = args.retry,
                                     .current_song    = rstd::move(args.current_song),
                                     .actions         = rstd::move(args.actions),
                                     .focus           = rstd::move(args.focus) }));
    }
    return cx::column(rstd::move(children)).width(size.width).height(size.height).hit_self(false);
}
} // namespace qcm::vui_ui
