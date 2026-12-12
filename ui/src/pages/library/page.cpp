module qcm.vui_ui;
import :pages.library.page;
import :components.page_context;
import :l10n.browse;
import :media.browse;
import :images.covers;
import :icons;
import :pages.library;
import :pages.library.display;
import :pages.library.page_state;
import :media.actions;
import :media.cards;
import :components.page_scrollbar;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::cmp::max;
using rstd::cmp::min;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace
{
using namespace vui;

using SelectCategory = cx::Action<void(LibraryCategory)>;
using SetOrder       = cx::Action<void(LibraryOrder)>;
using PlayLibrary    = cx::Action<void(bool)>;
using Category       = LibraryCategory;
using OrderField     = LibraryOrderField;

struct LibrarySurface {
    using Node = LibrarySurface;
    Color       color;
    CornerRadii corners;

    auto create() const -> cx::ComposeResult<Node> { return Ok(Node(*this)); }
    auto update(Node& node, cx::BehaviorContext&) const -> cx::ComposeResult<empty> {
        node = *this;
        return Ok(empty {});
    }

    auto draw(ModifierDrawContext& context) -> Result<empty, UiError> {
        auto&      paint = context.paint();
        const auto size  = paint.size();
        paint.canvas().fill(Shape::rounded_rect({ 0, 0, size.width, size.height }, corners), color);
        return context.draw_content();
    }
};

enum class LibraryPopup
{
    None,
    Order,
    Display,
    Actions
};
using PopupState = cx::State<LibraryPopup>;

constexpr Scalar toolbar_height       = 48;
constexpr Scalar toolbar_button_width = 40;
constexpr Scalar toolbar_inset        = 8;
constexpr Scalar toolbar_gap          = 4;
constexpr Scalar order_slot_width     = 136;
constexpr Scalar minimum_tab_width    = 160;
constexpr Scalar tab_height           = 32;

using Messages     = l10n::browse::Messages;
using MessageLabel = String (Messages::*)() const;

struct CategoryItem {
    Category category;
    MessageLabel label;
};
constexpr CategoryItem categories[] {
    { Category::Albums, &Messages::album },
    { Category::Mixes, &Messages::mix },
    { Category::AlbumArtists, &Messages::album_artist },
    { Category::Artists, &Messages::artist },
};

struct OrderItem {
    OrderField field;
    MessageLabel label;
};
constexpr OrderItem album_order[] {
    { OrderField::Title, &Messages::field_title },
    { OrderField::SortTitle, &Messages::field_sort_title },
    { OrderField::Year, &Messages::field_year },
    { OrderField::TrackCount, &Messages::field_track_count },
    { OrderField::DiscCount, &Messages::field_disc_count },
    { OrderField::PublishTime, &Messages::field_publish_time },
    { OrderField::AddedTime, &Messages::field_added_time },
};
constexpr OrderItem mix_order[] {
    { OrderField::Name, &Messages::field_name },
    { OrderField::TrackNumber, &Messages::field_track_number },
};
constexpr OrderItem artist_order[] {
    { OrderField::Name, &Messages::field_name },
    { OrderField::SortName, &Messages::field_sort_name },
    { OrderField::AlbumCount, &Messages::field_album_count },
    { OrderField::MusicCount, &Messages::field_music_count },
};

auto order_items(Category category) -> slice<OrderItem> {
    if (category == Category::Albums) return slice<OrderItem>::from_array(album_order);
    if (category == Category::Mixes) return slice<OrderItem>::from_array(mix_order);
    return slice<OrderItem>::from_array(artist_order);
}

auto order_label(Category category, OrderField field) -> MessageLabel {
    for (const auto& item : order_items(category))
        if (item.field == field) return item.label;
    return &Messages::order;
}

struct LibraryTool {
    ref<str> key;
    MessageLabel     label;
    mat::VectorIcon  icon;
    mat::ClickAction click;
    bool             enabled { true }, busy {};
};

auto category_tools(Category category, PlayLibrary play, bool has_scope, Option<bool> bulk_shuffle,
                    const Option<mat::ClickAction>& create_mix,
                    const Option<mat::ClickAction>& link_mix) -> Vec<LibraryTool> {
    Vec<LibraryTool> tools;
    if (category == Category::Albums) {
        for (bool shuffle : { false, true }) {
            tools.push({ shuffle ? "shuffle all"_str : "play all"_str,
                         shuffle ? &Messages::shuffle_all : &Messages::play_all,
                         shuffle ? icons::shuffle() : icons::play_arrow(),
                         mat::ClickAction { [play, shuffle] {
                             play(shuffle);
                         } },
                         has_scope && ! bulk_shuffle,
                         bulk_shuffle && *bulk_shuffle == shuffle });
        }
    } else if (category == Category::Mixes) {
        if (create_mix)
            tools.push({ "Create mix"_str, &Messages::create_mix, icons::add(), *create_mix });
        if (link_mix)
            tools.push({ "Link mix"_str, &Messages::link_mix, icons::add_link(), *link_mix });
    }
    return tools;
}

struct LibraryToolbarLayout {
    Scalar width, inner_width, height;
    Scalar category_width, order_width, tools_width;
    bool   overflow;
};

auto toolbar_layout(Scalar width, usize command_count) -> LibraryToolbarLayout {
    const auto inner_width    = max(Scalar(0), width - 2 * toolbar_inset);
    const auto all_tools      = toolbar_button_width * Scalar(command_count.to_primitive() + 2);
    const auto overflow_width = 3 * toolbar_button_width;
    const auto tool_budget = inner_width - minimum_tab_width - order_slot_width - 2 * toolbar_gap;
    const bool overflow    = command_count > usize(1) && all_tools > tool_budget;
    const auto tools_width = overflow ? overflow_width : all_tools;
    const bool stacked     = overflow_width > tool_budget;
    const auto order_width =
        min(order_slot_width, max(Scalar(0), inner_width - tools_width - toolbar_gap));
    const auto category_width =
        stacked ? inner_width : inner_width - order_width - tools_width - 2 * toolbar_gap;
    return { .width          = width,
             .inner_width    = inner_width,
             .height         = stacked ? 2 * toolbar_height : toolbar_height,
             .category_width = category_width,
             .order_width    = order_width,
             .tools_width    = tools_width,
             .overflow       = overflow };
}

auto direction_icon(bool ascending) -> mat::VectorIcon {
    return ascending ? icons::arrow_upward() : icons::arrow_downward();
}

auto close_popup(PopupState popup, LibraryPopup kind) -> bool {
    const auto current = vui::state::read(popup.value());
    return current && current->value() == kind && popup.set(LibraryPopup::None).is_ok();
}

auto dismiss_popup(PopupState popup, LibraryPopup kind) -> cx::Action<void(PopupCloseReason)> {
    return cx::Action<void(PopupCloseReason)> { [popup, kind](PopupCloseReason) {
        (void)close_popup(popup, kind);
    } };
}

auto toggle_popup(PopupState popup, LibraryPopup kind) -> mat::ClickAction {
    return mat::ClickAction { [popup, kind] {
        if (! close_popup(popup, kind)) (void)popup.set(kind);
    } };
}

auto label(ref<str> text, const mat::Theme& theme, mat::TypographyRole role, Color color)
    -> cx::Element {
    auto format      = theme.typography.get(role).format();
    format.max_lines = 1;
    format.overflow  = TextOverflow::Ellipsis;
    return cx::text(text).format(format).color(color).style(
        NodeStyleBuilder {}.hit_test_visible(false).build());
}

[[vui::compose]]
auto category_tab(ref<str> text, Index index, bool selected, mat::ClickAction activate,
                  const mat::Theme& theme) -> cx::Element {
    auto style                     = mat::button_style(theme, mat::ButtonVariant::Text);
    style.container_height         = tab_height;
    style.minimum_interactive_size = tab_height;
    style.minimum_width            = 0;
    style.radius                   = 4;
    style.content                  = theme.colors.on_surface;
    style.content_padding          = { 4, 0, 4, 0 };

    const auto role = selected ? mat::TypographyRole::TitleMedium : mat::TypographyRole::LabelLarge;
    auto       format = theme.typography.get(role).format();
    format.max_lines  = 1;
    format.overflow   = TextOverflow::Ellipsis;
    auto tab          = mat::button({
        .label        = String::make(text),
        .on_click     = activate,
        .variant      = mat::ButtonVariant::Text,
        .style        = Some(style),
        .label_format = Some(TextFormatValue(format)),
        .indication   = { .press = false,
                          .hover = false,
                          .focus = mat::ButtonFocusIndication::InsetRing },
    });
    auto semantics                = Button::default_semantics();
    semantics.role                = SemanticsRole::Tab;
    semantics.label               = String::make(text);
    semantics.selected            = Some(bool(selected));
    semantics.collection_position = Some(SemanticsPosition { 0, index });
    return cx::with_semantics(rstd::move(tab), rstd::move(semantics));
}

[[vui::compose]]
auto category_strip(Category category, SelectCategory select, PopupState popup, Scalar width,
                    bool compact, const mat::Theme& theme) -> cx::Element {
    if (width <= 0) return {};
    Vec<cx::Element> tabs;
    Index            index {};
    const auto       messages = l10n::browse::messages();
    for (const auto& item : categories) {
        const auto next     = item.category;
        const bool selected = category == next;
        auto       action   = mat::ClickAction { [popup, select, next, selected] {
            if (! selected) {
                (void)popup.set(LibraryPopup::None);
                select(next);
            }
        } };
        if (compact) {
            tabs.push(
                category_tab((messages.*item.label)().as_str(), index, selected, action, theme)
                    .style(NodeStyleBuilder {}.vertical(Alignment::Center).build())
                    .key(cx::Key { Serial(next) }));
        } else {
            tabs.push(
                mat::filter_chip(
                    { .label = (messages.*item.label)(), .selected = selected, .on_click = action })
                    .key(cx::Key { Serial(next) }));
        }
        ++index;
    }
    auto strip = cx::row(rstd::move(tabs))
                     .style(NodeStyleBuilder {}
                                .height(toolbar_height)
                                .padding(compact ? 4 : 8)
                                .gap(8)
                                .hit_self(false)
                                .build());
    if (compact)
        strip = cx::with_semantics(
            rstd::move(strip),
            { .role = SemanticsRole::TabList, .label = l10n::browse::library_category() });
    return cx::scroll_view(rstd::move(strip),
                           { .axes       = { .horizontal = true, .vertical = false },
                             .wheel_mode = ScrollWheelMode::SingleAxis,
                             .motion     = { .enabled = true } })
        .style(NodeStyleBuilder {}
                   .width(width)
                   .height(toolbar_height)
                   .horizontal(Alignment::Start)
                   .vertical(Alignment::Start)
                   .clip({ true, Rect { 0, 0, width, toolbar_height } })
                   .build())
        .key(cx::Key { compact ? "library-text-tabs"_str : "library-filter-chips"_str });
}

[[vui::compose]]
auto toolbar_button(MessageLabel name, MessageLabel tooltip, mat::VectorIcon icon, bool active,
                    mat::ClickAction action, const mat::Theme& theme, bool enabled = true,
                    bool busy = false) -> cx::Element {
    const auto variant =
        active ? mat::IconButtonVariant::FilledTonal : mat::IconButtonVariant::Standard;
    auto style                     = mat::icon_button_style(theme, variant);
    style.minimum_width            = toolbar_button_width;
    style.minimum_interactive_size = toolbar_button_width;
    auto symbol                    = busy ? mat::ButtonSlot { [](const mat::ButtonContentScope&) {
        return mat::circular_progress_indicator(
            { .extent = Some(Scalar(18)), .thickness = Some(Scalar(2)) });
    } }
                                          : mat::button_icon_slot(icon, { .size = Some(Scalar(22)) });
    return mat::tooltip_box({
                                .anchor = mat::icon_button({
                                    .label    = (l10n::browse::messages().*name)(),
                                    .on_click = action,
                                    .enabled  = enabled,
                                    .variant  = variant,
                                    .style    = Some(style),
                                    .content  = rstd::move(symbol),
                                }),
                                .content =
                                    [tooltip] {
                                        return mat::plain_tooltip(
                                            { .label = (l10n::browse::messages().*tooltip)() });
                                    },
                            })
        .style(
            NodeStyleBuilder {}.width(toolbar_button_width).height(toolbar_button_width).build());
}

struct LibraryMenus {
    PopupState  popup;
    cx::NodeRef order;
    cx::NodeRef display;
    cx::NodeRef actions;
};

[[vui::compose]]
auto remember_library_menus() -> LibraryMenus {
    return { cx::state(LibraryPopup::None), cx::node(), cx::node(), cx::node() };
}

[[vui::compose]]
auto toolbar(const LiveLibraryPage& page, SelectCategory select, LibraryMenus menus,
             mat::ClickAction open_filter, const Vec<LibraryTool>& commands,
             const LibraryToolbarLayout& layout, bool compact) -> cx::Element {
    const auto& [popup, order_anchor, display_anchor, actions_anchor] = menus;
    const auto theme          = mat::current_theme();
    const auto field          = order_label(page.category, page.order.field);
    const auto arrow          = direction_icon(page.order.ascending);
    auto       chip_colors    = mat::chip_colors(theme, mat::ChipVariant::Assist);
    chip_colors.normal.label = chip_colors.normal.trailing = theme.colors.on_surface_variant;
    chip_colors.normal.outline                             = Color { 0, 0, 0, 0 };
    auto             chip                                  = mat::assist_chip({
        .label           = (l10n::browse::messages().*field)(),
        .on_click        = toggle_popup(popup, LibraryPopup::Order),
        .colors          = Some(chip_colors),
        .content_padding = Some(Insets { 8, 0, 8, 0 }),
        .spacing         = Some(Scalar(4)),
        .trailing =
            [arrow](const mat::ChipContentScope& scope) {
                return mat::symbol(arrow, scope.icon_size, scope.color).unwrap();
            },
        .content =
            [field, theme](const mat::ChipContentScope& scope) {
                return label((l10n::browse::messages().*field)().as_str(),
                             theme,
                             mat::TypographyRole::LabelLarge,
                             scope.color);
            },
    });
    auto             order          = cx::Stack { rstd::move(chip)
                                                      .reference(order_anchor)
                                                      .style(NodeStyleBuilder {}
                                                                 .max_width(layout.order_width)
                                                                 .horizontal(Alignment::End)
                                                                 .vertical(Alignment::Center)
                                                                 .build()) }
                                          .style(NodeStyleBuilder {}
                                                     .width(layout.order_width)
                                                     .height(toolbar_height)
                                                     .hit_self(false)
                                                     .build());
    auto             display_button = toolbar_button(&Messages::display_mode,
                                                     &Messages::change_display_mode,
                                                     library_display_icon(page.display.layout),
                                                     false,
                                                     toggle_popup(popup, LibraryPopup::Display),
                                                     theme)
                                          .reference(display_anchor);
    auto             filter_button  = toolbar_button(&Messages::filter_button,
                                                     &Messages::filter_button,
                                                     icons::filter_list(),
                                                     library_has_active_filters(page.filter),
                                                     open_filter,
                                                     theme);
    Vec<cx::Element> buttons;
    if (layout.overflow) {
        const auto label =
            page.category == Category::Albums ? &Messages::album_playback : &Messages::mix_actions;
        bool enabled = false, busy = false;
        for (const auto& command : commands.as_slice()) {
            enabled |= command.enabled;
            busy |= command.busy;
        }
        buttons.push(toolbar_button(label,
                                    label,
                                    icons::more_vert(),
                                    false,
                                    toggle_popup(popup, LibraryPopup::Actions),
                                    theme,
                                    enabled,
                                    busy)
                         .reference(actions_anchor));
    } else {
        for (const auto& command : commands.as_slice())
            buttons.push(toolbar_button(command.label,
                                        command.label,
                                        command.icon,
                                        false,
                                        command.click,
                                        theme,
                                        command.enabled,
                                        command.busy)
                             .key(cx::Key { command.key }));
    }
    buttons.push(rstd::move(display_button).key(cx::Key { "display-mode"_str }));
    buttons.push(rstd::move(filter_button).key(cx::Key { "filter"_str }));
    auto tools    = cx::row(rstd::move(buttons))
                        .style(NodeStyleBuilder {}
                                   .width(layout.tools_width)
                                   .vertical(Alignment::Center)
                                   .hit_self(false)
                                   .build());
    auto controls =
        cx::Row { rstd::move(order), rstd::move(tools) }.style(NodeStyleBuilder {}
                                                                   .height(toolbar_height)
                                                                   .gap(toolbar_gap)
                                                                   .horizontal(Alignment::End)
                                                                   .vertical(Alignment::End)
                                                                   .hit_self(false)
                                                                   .build());
    auto rows =
        cx::Stack { category_strip(
                        page.category, select, popup, layout.category_width, compact, theme),
                    rstd::move(controls) }
            .style(NodeStyleBuilder {}
                       .width(layout.inner_width)
                       .height(layout.height)
                       .horizontal(Alignment::Center)
                       .vertical(Alignment::End)
                       .hit_self(false)
                       .build());
    const auto corners = theme.shapes.medium.radii;
    return cx::Stack { rstd::move(rows) }
        .style(NodeStyleBuilder {}
                   .width(layout.width)
                   .height(layout.height)
                   .clip({ true, Shape::rectangle({ 0, 0, layout.width, layout.height }) })
                   .hit_self(false)
                   .build())
        .behavior(LibrarySurface { theme.colors.surface,
                                   { .top_left = corners.top_left, .top_right = corners.top_right } });
}

[[vui::compose]]
auto order_menu(Category category, LibraryOrder order, SetOrder change, PopupState popup)
    -> cx::Element {
    const auto       messages = l10n::browse::messages();
    const auto       fields   = order_items(category);
    const auto       count  = Index(fields.len().to_primitive());
    Vec<cx::Element> items;
    for (Index index {}; index < count; ++index) {
        const auto& item      = fields[usize(index)];
        const auto  field     = item.field;
        const bool  current   = field == order.field;
        const bool  ascending = order.ascending;
        auto        leading   = mat::ButtonSlot { [current, ascending = order.ascending](
                                                      const mat::ButtonContentScope& scope) {
            if (current)
                return mat::symbol(direction_icon(ascending), scope.icon_size, scope.color)
                    .unwrap();
            return cx::native(LayoutKind::Leaf)
                .style(NodeStyleBuilder {}.width(scope.icon_size).height(scope.icon_size).build());
        } };
        items.push(mat::dropdown_menu_item(
                       {
                           .label = (messages.*item.label)(),
                           .on_click =
                               [popup, change, field, current, ascending] {
                                   if (close_popup(popup, LibraryPopup::Order))
                                       change({ field, current ? ! ascending : ascending });
                               },
                           .position = { index, count },
                           .leading  = rstd::move(leading),
                       })
                       .key(cx::Key { Serial(field) }));
    }
    return mat::dropdown_menu_group({ .items = rstd::move(items) });
}

[[vui::compose]]
auto actions_menu(const Vec<LibraryTool>& commands, PopupState popup) -> cx::Element {
    Vec<cx::Element> items;
    const auto       messages = l10n::browse::messages();
    const auto       count    = Index(commands.len().to_primitive());
    Index            index {};
    for (const auto& command : commands.as_slice()) {
        items.push(
            mat::dropdown_menu_item({
                                        .label = (messages.*command.label)(),
                                        .on_click =
                                            [click = command.click, popup] {
                                                if (close_popup(popup, LibraryPopup::Actions))
                                                    click();
                                            },
                                        .enabled  = command.enabled,
                                        .position = { index++, count },
                                        .leading  = mat::button_icon_slot(command.icon),
                                    })
                .key(cx::Key { command.key }));
    }
    return mat::dropdown_menu_group({ .items = rstd::move(items) });
}

auto cover_placeholder(Scalar side, const mat::Theme& theme) -> cx::Element {
    return cx::native(LayoutKind::Leaf)
        .style(NodeStyleBuilder {}
                   .width(side)
                   .height(side)
                   .radius(8)
                   .background(theme.colors.surface_container_highest)
                   .hit_test_visible(false)
                   .build());
}

[[vui::compose]]
auto library_row(BrowseRows rows, Index index, Index count, ActivateMedia activate,
                 LibraryLayout layout, const MediaActionsHandle& actions,
                 const MediaFocusTarget& focus) -> cx::Element {
    const auto& item  = (*rows.get())[usize(index)];
    const auto  theme = mat::current_theme();
    const auto  open  = mat::ClickAction { [rows, index, activate] {
        activate({ .key = (*rows.get())[usize(index)].key, .section = 0 });
    } };
    if (layout == LibraryLayout::List) {
        mat::ListItemArgs args {
            .headline   = browse_title(item),
            .supporting = browse_subtitle(item),
            .on_click   = open,
            .leading =
                [rows, index, theme](const mat::ListItemScope&) {
                    return cover_art(
                        (*rows.get())[usize(index)].key, 48, cover_placeholder(48, theme));
                },
        };
        style_library_row(args, theme, index, count, true);
        if (actions) {
            args.trailing = [mount = *actions.get(), rows, index](const mat::ListItemScope& scope) {
                const auto& row = (*rows.get())[usize(index)];
                return media_actions_button(mount, row.key, scope.headline());
            };
        }
        auto row = mat::list_item(rstd::move(args));
        if (focus) return focus->attach(item.key.kind, item.key.id.as_str(), 0, rstd::move(row));
        return row;
    }
    auto appearance  = mat::card_style(theme);
    appearance.shape = mat::ShapeSpec::rounded(8);
    if (layout == LibraryLayout::Grid) {
        appearance.colors.container = appearance.colors.disabled_container = Color { 0, 0, 0, 0 };
        appearance.elevation                                               = {};
    }
    auto card =
        mat::card({
                      .on_click = open,
                      .style    = Some(appearance),
                      .content =
                          [rows, index, theme] {
                              return cx::with_constraints(
                                  cx::Key { "library-card-content"_str },
                                  [rows, index, theme](cx::CompositionContext&,
                                                       LayoutConstraints limits) -> cx::Element {
                                      const auto side =
                                          limits.max_width.unwrap_or(limits.min_width);
                                      const auto& entry = (*rows.get())[usize(index)];
                                      auto        image = cover_art(
                                          entry.key, side, cover_placeholder(side, theme));
                                      return cx::Column { rstd::move(image),
                                                          media_grid_caption(
                                                              browse_title(entry).as_str(),
                                                              browse_subtitle(entry).as_str(),
                                                              side,
                                                              theme) }
                                          .style(NodeStyleBuilder {}
                                                     .width(side)
                                                     .gap(8)
                                                     .hit_self(false)
                                                     .build());
                                  });
                          },
                  })
            .style(NodeStyleBuilder {}.horizontal(Alignment::Stretch).hit_self(false).build());
    if (focus) return focus->attach(item.key.kind, item.key.id.as_str(), 0, rstd::move(card), true);
    return card;
}

[[vui::compose]]
auto empty_label(Category category) -> String {
    switch (category) {
    case Category::Albums: return l10n::browse::no_albums();
    case Category::Mixes: return l10n::browse::no_mixes();
    case Category::AlbumArtists: return l10n::browse::no_album_artists();
    case Category::Artists: return l10n::browse::no_artists();
    }
    return {};
}

[[vui::compose]]
auto append_status(AlbumLibraryFooter status, RetryAlbumAppend retry) -> cx::Element {
    const auto       theme = mat::current_theme();
    Vec<cx::Element> children;
    if (status == AlbumLibraryFooter::Loading) {
        children.push(mat::circular_progress_indicator(
                          { .extent = Some(Scalar(24)), .label = l10n::browse::loading_library() })
                          .style(NodeStyleBuilder {}.horizontal(Alignment::Center).build()));
    } else {
        children.push(label(l10n::browse::could_not_load_library().as_str(),
                            theme,
                            mat::TypographyRole::BodyMedium,
                            theme.colors.on_surface_variant)
                          .style(NodeStyleBuilder {}
                                     .horizontal(Alignment::Center)
                                     .hit_test_visible(false)
                                     .build()));
        if (retry)
            children.push(mat::button({
                                          .label    = l10n::browse::retry(),
                                          .on_click = *retry.get(),
                                          .variant  = mat::ButtonVariant::FilledTonal,
                                      })
                              .style(NodeStyleBuilder {}.horizontal(Alignment::Center).build()));
    }
    return cx::column(rstd::move(children))
        .style(NodeStyleBuilder {}
                   .horizontal(Alignment::Stretch)
                   .padding(16)
                   .gap(4)
                   .hit_self(false)
                   .build());
}

[[vui::compose]]
auto library_rows(Category category, BrowseRows rows, cx::LazyState scroll, ActivateMedia activate,
                  LibraryDisplay display, AlbumLibraryFooter status, RetryAlbumAppend retry,
                  Size size, Insets padding, MediaActionsHandle actions, MediaFocusTarget focus)
    -> cx::Element {
    const auto len = rows ? rows->len() : usize {};
    cx::require(len <= usize(~Index {}), "Too many library items"_str);
    const auto      count = Index(len.to_primitive());
    const bool      grid  = display.layout != LibraryLayout::List;
    const auto viewport_node = cx::node();
    auto            viewport =
        cx::lazy_vertical_grid(
            grid ? cx::GridCells::adaptive(140) : cx::GridCells::fixed(1),
            { .state                   = scroll,
              .padding                 = padding,
              .spacing                 = grid ? display.spacing : mat::list_item_segment_gap(),
              .cross_spacing           = grid ? Scalar(display.spacing) : Scalar(0),
              .estimated_extent        = grid ? Scalar(200) : Scalar(72),
              .max_materialized        = 256,
              .retained_slots_per_type = 4 },
            [&](cx::LazyListScope& list) {
                list.items(
                    count,
                    {
                        .key =
                            [rows](Index index) {
                                const auto& key = (*rows.get())[usize(index)].key;
                                const auto  id =
                                    rstd::format("{}:{}", unsigned(key.kind), key.id.as_str());
                                return cx::Key { id.as_str() };
                            },
                        .content_type =
                            [grid](Index) {
                                return cx::Key { grid ? "media-card"_str : "media-row"_str };
                            },
                    },
                    [rows, count, activate, layout = display.layout, actions, focus](
                        Index index) -> cx::Element {
                        return library_row(rows, index, count, activate, layout, actions, focus);
                    });
                if (status != AlbumLibraryFooter::None)
                    list.item({ .key          = Some(cx::Key { Serial(0) }),
                                .content_type = Some(cx::Key { "library-append"_str }),
                                .span         = 0 },
                              [status, retry]() -> cx::Element {
                                  return append_status(status, retry);
                              });
            })
            .style(NodeStyleBuilder {}.width(size.width).height(size.height).build())
            .reference(viewport_node);
    auto layers = cx::elements({ page_scrollbar(rstd::move(viewport), viewport_node) });
    if (! count && status == AlbumLibraryFooter::None) {
        const auto theme = mat::current_theme();
        layers.push(label(empty_label(category).as_str(),
                          theme,
                          mat::TypographyRole::BodyMedium,
                          theme.colors.on_surface_variant)
                        .style(NodeStyleBuilder {}
                                   .horizontal(Alignment::Center)
                                   .vertical(Alignment::Center)
                                   .hit_test_visible(false)
                                   .build()));
    }
    return cx::stack(rstd::move(layers)).style(
        NodeStyleBuilder {}.width(size.width).height(size.height).hit_self(false).build());
}

struct LibraryPageLayout {
    Insets               margins;
    Size                 content;
    LibraryToolbarLayout toolbar;
    Size                 body;
};

[[vui::compose]]
auto library_page_layout(Size size, usize command_count) -> LibraryPageLayout {
    const auto page_margins = cx::read(page_context).value.margins();
    const Size content_size { max(Scalar(0), size.width - page_margins.left - page_margins.right),
                              max(Scalar(0), size.height - page_margins.top) };
    const auto layout = toolbar_layout(content_size.width, command_count);
    const Size body_size { content_size.width,
                           max(Scalar(0), content_size.height - layout.height) };
    return { page_margins, content_size, layout, body_size };
}

[[vui::compose]]
void dismiss_hidden_actions(PopupState popup) {
    cx::on_commit([popup](cx::CommittedContext&) -> cx::ComposeResult<empty> {
        (void)close_popup(popup, LibraryPopup::Actions);
        return Ok(empty {});
    });
}

[[vui::compose]]
auto library_menus(const LiveLibraryPage& page, LibraryMenus menus, SetOrder set_order,
                   ChangeLibraryDisplay change_display, Vec<LibraryTool> commands, bool overflow)
    -> Vec<cx::Element> {
    const auto& [popup, order_anchor, display_anchor, actions_anchor] = menus;
    const auto active                                                 = popup.get();
    const auto display                                                = page.display;
    auto       overlays                                               = cx::elements({
        mat::dropdown_menu({
            .expanded           = active == LibraryPopup::Order,
            .anchor             = order_anchor,
            .on_dismiss_request = dismiss_popup(popup, LibraryPopup::Order),
            .content =
                [category = page.category, order = page.order, set_order, popup] {
                    return order_menu(category, order, set_order, popup);
                },
        }),
        mat::dropdown_menu({
            .expanded           = active == LibraryPopup::Display,
            .anchor             = display_anchor,
            .on_dismiss_request = dismiss_popup(popup, LibraryPopup::Display),
            .content =
                [display, change_display, popup] {
                    return library_display_menu(
                        display, change_display, cx::Action<bool()> { [popup] {
                            return close_popup(popup, LibraryPopup::Display);
                        } });
                },
        }),
    });
    if (active == LibraryPopup::Actions) {
        if (overflow)
            overlays.push(mat::dropdown_menu({
                .expanded           = true,
                .anchor             = actions_anchor,
                .on_dismiss_request = dismiss_popup(popup, LibraryPopup::Actions),
                .content =
                    [commands = rstd::move(commands), popup] {
                        return actions_menu(commands, popup);
                    },
            }));
        else
            dismiss_hidden_actions(popup);
    }
    return overlays;
}
} // namespace

[[vui::compose]]
auto live_library_page(LiveLibraryPageArgs args) -> cx::Element {
    const auto size = args.size;
    if (size.width <= 0 || size.height <= 0) return {};
    const auto& page     = args.page;
    const auto  display  = page.display;
    const auto  menus    = remember_library_menus();
    auto        commands = category_tools(page.category,
                                          args.play,
                                          args.has_scope,
                                          rstd::move(args.bulk_shuffle),
                                          args.create_mix,
                                          args.link_mix);
    const auto [page_margins, content_size, layout, body_size] =
        library_page_layout(size, commands.len());
    auto children = cx::elements(
        { toolbar(page, args.select, menus, args.open_filter, commands, layout, args.compact) });
    auto       status =
        page.append == AlbumLibraryFooter::Loading || page.append == AlbumLibraryFooter::Error
            ? page.append
            : AlbumLibraryFooter::None;

    const bool albums   = page.category == Category::Albums;
    if (body_size.width > 0 && body_size.height > 0) {
        const bool   list = display.layout == LibraryLayout::List;
        const auto   side = list ? Scalar(0) : Scalar(8);
        const Insets padding { side, 0, side, page_margins.bottom + 16 };
        auto         view =
            albums && page.albums && ! page.albums->is_empty()
                ? album_library(
                      page.albums,
                      args.scroll,
                      OpenAlbum { [activate = args.activate](String id) {
                          activate({ .key = { MediaKind::Album, id.as_str() }, .section = 0 });
                      } },
                      body_size,
                      { .mode              = list ? AlbumLibraryMode::List : AlbumLibraryMode::Grid,
                        .footer            = status,
                        .bottom_padding    = padding.bottom,
                        .focus             = args.focus,
                        .retry             = args.retry,
                        .grid_spacing      = Scalar(display.spacing),
                        .card_background   = display.layout == LibraryLayout::CardGrid,
                        .actions           = args.actions,
                        .play_album        = rstd::move(args.play_album),
                        .horizontal_insets = Some(
                            AlbumLibraryOptions::HorizontalInsets { padding.left, padding.right }),
                        .list_joins_toolbar = true })
                : library_rows(page.category,
                               albums ? BrowseRows {} : page.rows,
                               args.scroll,
                               args.activate,
                               display,
                               status,
                               args.retry,
                               body_size,
                               padding,
                               args.actions,
                               args.focus);
        auto body = cx::Stack { rstd::move(view) }.style(
            NodeStyleBuilder {}
                .width(body_size.width)
                .height(body_size.height)
                .clip({ true, Shape::rectangle({ 0, 0, body_size.width, body_size.height }) })
                .hit_self(false)
                .build());
        if (! list) {
            const auto theme   = mat::current_theme();
            const auto corners = theme.shapes.large.radii;
            body               = rstd::move(body).behavior(
                LibrarySurface {
                    theme.colors.surface,
                    { .bottom_right = corners.bottom_right, .bottom_left = corners.bottom_left } });
        }
        children.push(rstd::move(body));
    }
    auto content = cx::column(rstd::move(children))
                       .style(NodeStyleBuilder {}
                                  .width(content_size.width)
                                  .height(content_size.height)
                                  .horizontal(Alignment::Start)
                                  .vertical(Alignment::Start)
                                  .transform({ .tx = page_margins.left, .ty = page_margins.top })
                                  .hit_self(false)
                                  .build());
    auto scaffold = cx::Stack { rstd::move(content) }.style(
        NodeStyleBuilder {}.width(size.width).height(size.height).hit_self(false).build());
    auto overlays = library_menus(
        page, menus, args.set_order, args.change_display, rstd::move(commands), layout.overflow);
    return cx::window_popup_host(rstd::move(scaffold), rstd::move(overlays));
}
} // namespace qcm::vui_ui
