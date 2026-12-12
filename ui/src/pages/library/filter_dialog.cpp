module qcm.vui_ui;
import :pages.library.filter_dialog;
import :l10n.browse;
import :components.chip_flow;
import :icons;
import :pages.library.page_state;
import :components.page_scrollbar;
import qcm.protocol.wire;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::cmp::max;
using rstd::cmp::min;
using rstd::rc::make_rc;
using rstd::rc::Rc;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace
{
using namespace vui;
using Category  = LibraryCategory;
using Field     = LibraryFilterField;
using Condition = LibraryFilterCondition;
using Value     = LibraryFilterValue;

struct DraftRule {
    Serial             id;
    LibraryRule        rule;
    Rc<const TextEdit> editor;
};

auto draft_rule(Serial id, LibraryRule rule) -> DraftRule {
    Rc<const TextEdit> editor;
    switch (library_filter_value(rule.field)) {
    case Value::Text:
        editor = make_rc<TextEdit>(TextEdit::create(rule.value()).unwrap()).to_const();
        break;
    case Value::Number: {
        const auto text = rstd::format("{}", rule.number);
        editor          = make_rc<TextEdit>(TextEdit::create(text.as_str()).unwrap()).to_const();
        break;
    }
    case Value::Type: break;
    }
    return { id, rstd::move(rule), rstd::move(editor) };
}

auto new_rule(i32 group, Field field) -> LibraryRule {
    return { .group = group, .field = field, .condition = library_default_condition(field) };
}

struct FilterDraft {
    Vec<DraftRule>       rows;
    Vec<LibraryRuleLink> links;
    Serial               next_id { 1 };

    FilterDraft(const LibraryRuleSet& applied, Serial first_id = 1): next_id(first_id) {
        rows.reserve(applied.rules.len());
        for (const auto& rule : applied.rules.as_slice()) rows.push(draft_rule(next_id++, rule));
        for (const auto& link : applied.links.as_slice()) links.push(LibraryRuleLink(link));
    }

    FilterDraft(const FilterDraft& other): next_id(other.next_id) {
        rows.reserve(other.rows.len());
        for (const auto& row : other.rows.as_slice()) rows.push(DraftRule(row));
        for (const auto& link : other.links.as_slice()) links.push(LibraryRuleLink(link));
    }

    auto index_of(Serial id) const -> Option<usize> {
        for (usize i {}; i < rows.len(); ++i)
            if (rows[i].id == id) return Some(i);
        return {};
    }

    auto has_group(i32 group) const -> bool {
        for (const auto& row : rows.as_slice())
            if (row.rule.group == group) return true;
        return false;
    }

    void prune_links(i32 group) {
        if (! has_group(group))
            links.retain([group](const LibraryRuleLink& link) {
                return link.group_a != group && link.group_b != group;
            });
    }

    auto link_index(i32 a, i32 b) const -> Option<usize> {
        for (usize i {}; i < links.len(); ++i) {
            const auto& link = links[i];
            if ((link.group_a == a && link.group_b == b) ||
                (link.group_a == b && link.group_b == a))
                return Some(i);
        }
        return {};
    }

    void add_group(Field first_field) {
        i32 group {};
        for (const auto& row : rows.as_slice()) group = max(group, row.rule.group);
        if (const auto previous = rows.last()) {
            if (group == i32::MAX) {
                group = i32();
                while (group < i32::MAX && has_group(group)) group += i32(1);
                if (group == i32::MAX) return;
            } else {
                group += i32(1);
            }
            links.push({ (*previous)->rule.group, group, false });
        }
        rows.push(draft_rule(next_id++, new_rule(group, first_field)));
    }

    auto rules_with_links() const -> LibraryRuleSet {
        LibraryRuleSet set;
        set.rules.reserve(rows.len());
        for (const auto& link : links.as_slice()) set.links.push(LibraryRuleLink(link));
        return set;
    }
};

struct Draft {
    Rc<const FilterDraft> data;

    auto get() const -> const FilterDraft* { return data.get(); }
    auto operator->() const -> const FilterDraft* { return data.get(); }
    auto operator==(const Draft& other) const -> bool { return get() == other.get(); }
};

using DraftState = cx::State<Draft>;

void change_draft(DraftState state, auto change) {
    (void)state.update([&](const Draft& current) {
        auto next = make_rc<FilterDraft>(*current.get());
        change(*next.get());
        return Draft { next.to_const() };
    });
}

auto edited_rule(const DraftRule& row, const TextEditState& edit) -> Option<LibraryRule> {
    if (edit.composing) return {};
    auto       rule = row.rule;
    const auto text = edit.text.text();
    if (library_filter_value(rule.field) == Value::Text) {
        if (text != rule.value()) rule.text = make_rc<String>(String::make(text)).to_const();
    } else {
        auto number = rstd::from_str<i32>(text.trim());
        if (! number || *number < i32()) return {};
        rule.number = number.unwrap();
    }
    return Some(rstd::move(rule));
}

auto current_rules(const FilterDraft& draft) -> Option<LibraryRuleSet> {
    auto set = draft.rules_with_links();
    for (const auto& row : draft.rows.as_slice()) {
        if (! row.editor || row.rule.condition == Condition::Any) {
            set.rules.push(LibraryRule(row.rule));
            continue;
        }
        auto edit = row.editor->state();
        if (! edit) return {};
        auto rule = edited_rule(row, *edit);
        if (! rule) return {};
        set.rules.push(rstd::move(rule).unwrap());
    }
    return Some(rstd::move(set));
}

enum class MenuKind
{
    Field,
    Condition,
    Type
};

struct FilterMenu {
    Serial      row;
    MenuKind    kind;
    cx::NodeRef anchor;
    bool        expanded { true };

    auto operator==(const FilterMenu& other) const -> bool {
        return row == other.row && kind == other.kind && expanded == other.expanded &&
               anchor.link().get() == other.anchor.link().get();
    }
};
using MenuState = cx::State<Option<FilterMenu>>;

auto close_menu(MenuState state, const FilterMenu& menu) -> bool {
    const auto current = vui::state::read(state.value());
    if (! current) return false;
    const auto& active = current->value();
    if (! active || ! active->expanded || active->row != menu.row || active->kind != menu.kind)
        return false;
    auto closed     = *active;
    closed.expanded = false;
    return state.set(Some(rstd::move(closed))).is_ok();
}

using Messages     = l10n::browse::Messages;
using MessageLabel = String (Messages::*)() const;

auto filter_field_label(Field field) -> MessageLabel {
    switch (field) {
    case Field::Title: return &Messages::field_title;
    case Field::Name: return &Messages::field_name;
    case Field::TrackCount: return &Messages::field_track_count;
    case Field::Year: return &Messages::field_year;
    case Field::Duration: return &Messages::field_duration_ms;
    case Field::Type: return &Messages::field_type;
    case Field::DiscCount: return &Messages::field_disc_count;
    case Field::ArtistName: return &Messages::field_artist_name;
    case Field::AlbumTitle: return &Messages::field_album_title;
    }
    rstd::unreachable();
}

struct MenuOption {
    int      value;
    MessageLabel label;
};

constexpr MenuOption string_conditions[] {
    { int(Condition::Contains), &Messages::condition_contains },
    { int(Condition::ContainsNot), &Messages::condition_not_contains },
    { int(Condition::Is), &Messages::condition_is },
    { int(Condition::IsNot), &Messages::condition_is_not },
    { int(Condition::Any), &Messages::condition_any },
};
constexpr MenuOption number_conditions[] {
    { int(Condition::Equal), &Messages::condition_equal },
    { int(Condition::NotEqual), &Messages::condition_not_equal },
    { int(Condition::Less), &Messages::condition_less },
    { int(Condition::LessEqual), &Messages::condition_less_equal },
    { int(Condition::Greater), &Messages::condition_greater },
    { int(Condition::GreaterEqual), &Messages::condition_greater_equal },
    { int(Condition::Any), &Messages::condition_any },
};
constexpr MenuOption type_conditions[] {
    { int(Condition::Is), &Messages::condition_is },
    { int(Condition::IsNot), &Messages::condition_is_not },
    { int(Condition::Any), &Messages::condition_any },
};

auto condition_options(Field field) -> slice<MenuOption> {
    switch (library_filter_value(field)) {
    case Value::Text: return slice<MenuOption>::from_array(string_conditions);
    case Value::Number: return slice<MenuOption>::from_array(number_conditions);
    case Value::Type: return slice<MenuOption>::from_array(type_conditions);
    }
    rstd::unreachable();
}

auto type_options(Category category) -> slice<MenuOption> {
    using Album = qcm::protocol::wire::p_model::E_AlbumType;
    using Mix   = qcm::protocol::wire::p_model::E_MixType;
    static constexpr MenuOption albums[] {
        { int(Album::v_ALBUM_TYPE_ALBUM), &Messages::album },
        { int(Album::v_ALBUM_TYPE_SINGLE), &Messages::single },
        { int(Album::v_ALBUM_TYPE_EP), &Messages::ep },
        { int(Album::v_ALBUM_TYPE_COMPILATION), &Messages::compilation },
        { int(Album::v_ALBUM_TYPE_SOUNDTRACK), &Messages::soundtrack },
        { int(Album::v_ALBUM_TYPE_LIVE), &Messages::live },
        { int(Album::v_ALBUM_TYPE_UNSPECIFIED), &Messages::unknown },
    };
    static constexpr MenuOption mixes[] {
        { int(Mix::v_MIX_TYPE_NORMAL), &Messages::normal_mix },
        { int(Mix::v_MIX_TYPE_LINK), &Messages::linked_mix },
    };
    return category == Category::Mixes ? slice<MenuOption>::from_array(mixes)
                                       : slice<MenuOption>::from_array(albums);
}

[[vui::compose]]
auto option_label(slice<MenuOption> options, int value, MessageLabel fallback) -> String {
    const auto messages = l10n::browse::messages();
    for (const auto& option : options)
        if (option.value == value) return (messages.*option.label)();
    return (messages.*fallback)();
}

[[vui::compose]]
auto menu_chip(ref<str> label, Serial row, MenuKind kind, MenuState state, Scalar width)
    -> cx::Element {
    const auto anchor = cx::node();
    return mat::input_chip({
                               .label    = String::make(label),
                               .selected = false,
                               .on_click =
                                   [state, menu = FilterMenu { row, kind, anchor }] {
                                       if (! close_menu(state, menu))
                                           (void)state.set(Some(FilterMenu(menu)));
                                   },
                               .content_padding = Some(Insets { 16, 0, 16, 0 }),
                           })
        .reference(anchor)
        .max_width(width)
        .align_y(Alignment::Center);
}

[[vui::compose]]
auto filter_menu(const FilterMenu& menu, const LibraryRule& rule, Category category,
                 DraftState draft, MenuState state) -> cx::Element {
    Vec<MenuOption>   fields;
    slice<MenuOption> options;
    int               selected {};
    switch (menu.kind) {
    case MenuKind::Field:
        for (auto field : library_filter_fields(category))
            fields.push({ int(field), filter_field_label(field) });
        options  = fields.as_slice();
        selected = int(rule.field);
        break;
    case MenuKind::Condition:
        options  = condition_options(rule.field);
        selected = int(rule.condition);
        break;
    case MenuKind::Type:
        options  = type_options(category);
        selected = rule.number.to_primitive();
        break;
    }

    const auto       messages = l10n::browse::messages();
    const auto       count    = Index(options.len().to_primitive());
    Vec<cx::Element> items;
    for (Index i {}; i < count; ++i) {
        const auto& option = options[usize(i)];
        items.push(mat::dropdown_menu_item({
            .label = (messages.*option.label)(),
            .on_click =
                [menu, state, draft, value = option.value, selected] {
                    if (! close_menu(state, menu) || value == selected) return;
                    change_draft(draft, [&](FilterDraft& next) {
                        const auto index = next.index_of(menu.row);
                        if (! index) return;
                        auto& row = next.rows[*index];
                        switch (menu.kind) {
                        case MenuKind::Field:
                            row = draft_rule(row.id, new_rule(row.rule.group, Field(value)));
                            break;
                        case MenuKind::Condition: {
                            auto rule = row.rule;
                            if (Condition(value) == Condition::Any && row.editor) {
                                const auto edit = row.editor->state();
                                if (auto current =
                                        edit ? edited_rule(row, *edit) : None<LibraryRule>())
                                    rule = rstd::move(current).unwrap();
                                rule.condition = Condition::Any;
                                row            = draft_rule(row.id, rstd::move(rule));
                            } else {
                                row.rule.condition = Condition(value);
                            }
                            break;
                        }
                        case MenuKind::Type: row.rule.number = i32(value); break;
                        }
                    });
                },
            .selected = Some(option.value == selected),
            .position = { i, count },
        }));
    }
    return mat::dropdown_menu({
        .expanded = menu.expanded,
        .anchor   = menu.anchor,
        .on_dismiss_request =
            [state, menu](PopupCloseReason) {
                (void)close_menu(state, menu);
            },
        .options = { .presentation = cx::PopupPresentation::Overlay },
        .content =
            [items = rstd::move(items)] {
                return mat::dropdown_menu_group({ .items = items.clone() });
            },
    });
}

auto caption(ref<str> text, const mat::Theme& theme, mat::TypographyRole role) -> cx::Element {
    return cx::text(text)
        .format(theme.typography.get(role).format())
        .color(theme.colors.on_surface)
        .align_y(Alignment::Center)
        .hit_test_visible(false);
}

[[vui::compose]]
auto tool_icon(MessageLabel label, mat::VectorIcon icon, mat::ClickAction clicked,
               bool enabled = true, Alignment alignment = Alignment::Start, Scalar width = 40)
    -> cx::Element {
    return mat::tooltip_box({
                                .anchor = mat::icon_button({
                                    .label    = (l10n::browse::messages().*label)(),
                                    .on_click = clicked,
                                    .enabled  = enabled,
                                    .size     = mat::ButtonSize::ExtraSmall,
                                    .content =
                                        [icon](const mat::ButtonContentScope& scope) {
                                            return mat::symbol(icon, 20, scope.color).unwrap();
                                        },
                                }),
                                .content =
                                    [label] {
                                        return mat::plain_tooltip(
                                            { .label = (l10n::browse::messages().*label)() });
                                    },
                            })
        .width(width)
        .height(40)
        .align_x(alignment)
        .align_y(Alignment::Center);
}

[[vui::compose]]
auto logic_control(i32 previous, i32 group, bool any, DraftState state) -> cx::Element {
    Vec<mat::SegmentedButtonItem> items;
    items.push(
        { .key = cx::Key { "and"_str }, .label = l10n::browse::logic_and(), .selected = ! any });
    items.push({ .key = cx::Key { "or"_str }, .label = l10n::browse::logic_or(), .selected = any });
    return mat::single_choice_segmented_button_row({
        .items = rstd::move(items),
        .on_selected =
            [previous, group, any, state](cx::Key key) {
                const bool next_any = key == cx::Key { "or"_str };
                if (next_any == any) return;
                change_draft(state, [&](FilterDraft& next) {
                    if (! next.has_group(previous) || ! next.has_group(group)) return;
                    if (auto index = next.link_index(previous, group))
                        next.links[*index].any = next_any;
                    else
                        next.links.push({ previous, group, next_any });
                });
            },
        .options = { .show_default_icon = false },
    });
}

[[vui::compose]]
auto group_heading(i32 group, Option<i32> previous, usize ordinal, Field first_field, bool any,
                   DraftState state, const mat::Theme& theme, Scalar width) -> cx::Element {
    auto controls = cx::elements({});
    if (previous) controls.push(logic_control(*previous, group, any, state));
    controls.push(
        tool_icon(&Messages::add_rule, icons::add(), [state, group, first_field] {
            change_draft(state, [&](FilterDraft& next) {
                auto pos = next.rows.len();
                while (pos != usize() && next.rows[pos - usize(1)].rule.group != group) --pos;
                if (pos != usize())
                    next.rows.insert(pos, draft_rule(next.next_id++, new_rule(group, first_field)));
            });
        }));
    controls.push(tool_icon(&Messages::delete_group, icons::icon_delete(), [state, group] {
        change_draft(state, [&](FilterDraft& next) {
            next.rows.retain([group](const DraftRule& row) {
                return row.rule.group != group;
            });
            next.prune_links(group);
        });
    }));
    const auto name  = l10n::browse::group_number(i64(ordinal.to_primitive()));
    auto       title = caption(name.as_str(), theme, mat::TypographyRole::LabelMedium);
    auto       tools = cx::row(rstd::move(controls)).align_x(Alignment::End).hit_self(false);
    if (width < 290 && previous)
        return cx::Column { rstd::move(title), rstd::move(tools) }
            .align_x(Alignment::Stretch)
            .hit_self(false);
    return cx::Stack { rstd::move(title), rstd::move(tools) }.width(width).hit_self(false);
}

struct RuleValueEditor {
    cx::State<bool>    editing;
    cx::FocusRequester input_focus, chip_focus;

    void begin() const {
        if (editing.set(true).is_ok()) (void)input_focus.request_focus_when_ready();
    }

    void submit(const DraftRule& row, DraftState draft, const TextEditState& edit) const {
        const auto rule = edited_rule(row, edit);
        if (! rule) return;
        change_draft(draft, [&](FilterDraft& next) {
            const auto index = next.index_of(row.id);
            if (! index || next.rows[*index].editor.get() != row.editor.get()) return;
            next.rows[*index].rule.text   = rule->text;
            next.rows[*index].rule.number = rule->number;
        });
        if (editing.set(false).is_ok()) (void)chip_focus.request_focus_when_ready();
    }
};

[[vui::compose]]
auto value_chip(const RuleValueEditor& editor, const DraftRule& row, String name, Scalar width)
    -> cx::Element {
    const auto value     = cx::snapshot(row.editor->value());
    const auto text      = value.value().text.text();
    auto       chip      = mat::input_chip({
        .label    = text->is_empty() ? l10n::browse::value() : String::make(text),
        .selected = false,
        .on_click =
            [editor] {
                editor.begin();
            },
        .content_padding = Some(Insets { 16, 0, 16, 0 }),
    });
    auto       semantics = Button::default_semantics();
    semantics.label      = rstd::move(name);
    semantics.value      = String::make(text);
    return cx::focus_requester(cx::with_semantics(rstd::move(chip), rstd::move(semantics)),
                               editor.chip_focus)
        .max_width(width);
}

[[vui::compose]]
auto value_input(const RuleValueEditor& editor, const DraftRule& row, DraftState draft, String name,
                 Scalar width, bool invalid) -> cx::Element {
    const auto theme  = mat::current_theme();
    const auto extent = min(Scalar(156), width);
    const auto ink    = invalid ? theme.colors.error : theme.colors.primary;
    auto       format = theme.typography.get(mat::TypographyRole::LabelLarge).format();
    format.wrap       = TextWrap::None;
    auto field        = cx::basic_text_field(
        *row.editor,
        { .appearance          = { .format      = format,
                                   .text        = theme.colors.on_surface,
                                   .placeholder = theme.colors.on_surface_variant,
                                   .selection   = ink.opacity(.30f),
                                   .caret       = ink,
                                   .composition = ink },
          .placeholder         = l10n::browse::value(),
          .semantic_label      = invalid ? l10n::browse::invalid_number() : rstd::move(name),
          .max_lines           = 1,
          .select_all_on_focus = library_filter_value(row.rule.field) == Value::Number,
          .propagate_escape    = true,
          .submitted =
              Some(cx::TextFieldSubmitAction { [editor, row, draft](const TextEditState& edit) {
                  editor.submit(row, draft, edit);
              } }) });
    field        = cx::focus_requester(rstd::move(field), editor.input_focus)
                       .width(max(Scalar(0), extent - 16))
                       .align_x(Alignment::Center)
                       .align_y(Alignment::Stretch);
    auto surface = cx::Stack { rstd::move(field) }.style(NodeStyleBuilder {}
                                                             .horizontal(Alignment::Stretch)
                                                             .vertical(Alignment::Stretch)
                                                             .radius(7)
                                                             .background(theme.colors.surface)
                                                             .hit_self(false)
                                                             .build());
    auto face    = cx::Stack { rstd::move(surface) }.style(NodeStyleBuilder {}
                                                               .width(extent)
                                                               .height(32)
                                                               .vertical(Alignment::Center)
                                                               .padding(1)
                                                               .radius(8)
                                                               .background(ink)
                                                               .hit_self(false)
                                                               .build());
    return cx::Stack { rstd::move(face) }.width(extent).height(48).hit_self(false);
}

[[vui::compose]]
auto value_editor(const DraftRule& row, DraftState draft, Scalar width, bool invalid)
    -> cx::Element {
    const RuleValueEditor editor { cx::state(false),
                                   *cx::require(cx::remember_focus_requester().get()),
                                   *cx::require(cx::remember_focus_requester().get()) };
    auto                  name = l10n::browse::field_value(
        (l10n::browse::messages().*filter_field_label(row.rule.field))().as_str());
    if (editor.editing.get())
        return value_input(editor, row, draft, rstd::move(name), width, invalid);
    return value_chip(editor, row, rstd::move(name), width);
}

[[vui::compose]]
auto rule_editor(const DraftRule& row, Category category, DraftState draft, MenuState menu,
                 const mat::Theme& theme, Scalar width, bool invalid_input) -> cx::Element {
    const auto       padding = min(Scalar(8), width / 16);
    constexpr Scalar gap     = 12;
    const auto       inner   = max(Scalar(0), width - 2 * padding);
    const auto       tools   = min(Scalar(40), inner / 3);
    const auto       body    = max(Scalar(0), inner - tools - min(gap, inner / 8));
    auto             field =
        menu_chip((l10n::browse::messages().*filter_field_label(row.rule.field))().as_str(),
                  row.id,
                  MenuKind::Field,
                  menu,
                  body);
    auto condition = menu_chip(option_label(condition_options(row.rule.field),
                                            int(row.rule.condition),
                                            &Messages::condition)
                                   .as_str(),
                               row.id,
                               MenuKind::Condition,
                               menu,
                               body);
    auto remove    = tool_icon(
        &Messages::remove_rule,
        icons::close(),
        [draft, id = row.id] {
            change_draft(draft, [&](FilterDraft& next) {
                const auto index = next.index_of(id);
                if (! index) return;
                const auto group = next.rows[*index].rule.group;
                (void)next.rows.remove(*index);
                next.prune_links(group);
            });
        },
        true,
        Alignment::End,
        tools);

    auto selectors = cx::elements({ rstd::move(field), rstd::move(condition) });
    if (row.rule.condition != Condition::Any) {
        auto group = cx::group(cx::Key { Serial(row.rule.field) });
        selectors.push(row.editor ? value_editor(row, draft, body, invalid_input)
                                  : menu_chip(option_label(type_options(category),
                                                           row.rule.number.to_primitive(),
                                                           &Messages::field_type)
                                                  .as_str(),
                                              row.id,
                                              MenuKind::Type,
                                              menu,
                                              body));
    }
    return cx::Stack { chip_flow(rstd::move(selectors), body, gap), rstd::move(remove) }.style(
        NodeStyleBuilder {}
            .width(width)
            .padding(padding)
            .radius(8)
            .background(theme.colors.surface)
            .hit_self(false)
            .build());
}

constexpr Scalar filter_gap = 8;

struct FilterEditor {
    Category     category;
    Field        first_field;
    LibraryRules applied;
    DraftState   draft;
    MenuState    menu;
};

struct FilterRows {
    Vec<cx::Element> content;
    bool             dirty;
    bool             can_apply;
};

[[vui::compose]]
auto filter_toolbar(const FilterEditor& editor, Scalar inner, bool has_rows) -> cx::Element {
    const auto draft       = editor.draft;
    const auto menu        = editor.menu;
    const auto first_field = editor.first_field;
    const auto theme       = mat::current_theme();
    auto       clear       = tool_icon(
        &Messages::clear_all_rules,
        icons::clear_all(),
        [draft, menu] {
            (void)menu.set({});
            change_draft(draft, [](FilterDraft& next) {
                next.rows.clear();
                next.links.clear();
            });
        },
        has_rows);
    auto add_group = tool_icon(&Messages::add_group, icons::add(), [draft, first_field] {
        change_draft(draft, [&](FilterDraft& next) {
            next.add_group(first_field);
        });
    });
    return cx::Stack {
        caption(l10n::browse::rule().as_str(), theme, mat::TypographyRole::TitleMedium),
        cx::Row { rstd::move(clear), rstd::move(add_group) }.align_x(Alignment::End).hit_self(false)
    }
        .width(inner)
        .hit_self(false);
}

[[vui::compose]]
auto filter_rows(const FilterEditor& editor, Scalar inner) -> FilterRows {
    const auto       category    = editor.category;
    const auto       draft       = editor.draft;
    const auto       menu        = editor.menu;
    const auto       snapshot    = draft.get();
    const auto&      current     = *snapshot.get();
    const auto       open_menu   = menu.get();
    const auto       theme       = mat::current_theme();
    const auto       first_field = editor.first_field;
    Vec<cx::Element> rows;
    Option<i32>      previous;
    usize            ordinal {};
    auto             edited   = current.rules_with_links();
    bool             readable = true;
    for (const auto& row : current.rows.as_slice()) {
        const auto key       = cx::Key { row.id };
        auto       row_scope = cx::group(key);
        if (! previous || *previous != row.rule.group) {
            const auto group_key = rstd::format("group:{}", row.rule.group);
            const auto link = previous ? current.link_index(*previous, row.rule.group) : None();
            rows.push(group_heading(row.rule.group,
                                    previous,
                                    ++ordinal,
                                    first_field,
                                    link && current.links[*link].any,
                                    draft,
                                    theme,
                                    inner)
                          .key(cx::Key { group_key.as_str() }));
            previous = Some(i32(row.rule.group));
        }
        bool invalid_input = false;
        if (row.editor && row.rule.condition != Condition::Any) {
            const auto edit = cx::snapshot(row.editor->value());
            auto       rule = edited_rule(row, edit.value());
            readable &= bool(rule);
            invalid_input = ! rule && ! edit.value().composing;
            if (rule) edited.rules.push(rstd::move(rule).unwrap());
        } else {
            edited.rules.push(LibraryRule(row.rule));
        }
        auto input = rule_editor(row, category, draft, menu, theme, inner, invalid_input);
        Vec<cx::Element> row_content;
        row_content.push(rstd::move(input));
        const auto& active = open_menu;
        if (active && active->row == row.id &&
            (active->kind != MenuKind::Type || row.rule.field == Field::Type)) {
            const auto menu_key = cx::Key { Serial(active->kind) };
            auto menu_scope = cx::group(menu_key);
            row_content.push(filter_menu(*active, row.rule, category, draft, menu).key(menu_key));
        }
        rows.push(cx::fragment(rstd::move(row_content)).key(key));
    }

    const bool dirty = ! readable || edited != *editor.applied.get();
    return { rstd::move(rows), dirty, dirty && readable && library_valid_rules(category, edited) };
}

[[vui::compose]]
auto filter_actions(const FilterEditor& editor, bool dirty, bool can_apply,
                    cx::Action<void(LibraryRules)> apply) -> cx::Element {
    const auto category = editor.category;
    const auto applied  = editor.applied;
    const auto draft    = editor.draft;
    const auto menu     = editor.menu;
    auto       reset   = mat::button({
        .label = l10n::browse::reset(),
        .on_click =
            [draft, menu, applied] {
                (void)menu.set({});
                (void)draft.update([&](const Draft& current) {
                    return Draft {
                        make_rc<FilterDraft>(*applied.get(), current->next_id).to_const()
                    };
                });
            },
        .enabled = dirty,
        .variant = mat::ButtonVariant::Text,
    });
    auto       confirm  = mat::button({
        .label = l10n::browse::apply(),
        .on_click =
            [draft, applied, category, apply] {
                const auto live = vui::state::read(draft.value());
                if (! live) return;
                auto rules = current_rules(*live->value().get());
                if (rules && *rules != *applied.get() && library_valid_rules(category, *rules))
                    apply(make_rc<LibraryRuleSet>(rstd::move(rules).unwrap()).to_const());
            },
        .enabled = can_apply,
        .variant = mat::ButtonVariant::Text,
    });
    return cx::Row { rstd::move(reset), rstd::move(confirm) }
        .align_x(Alignment::End)
        .gap(filter_gap)
        .hit_self(false);
}

} // namespace

[[vui::compose]]
auto library_filter_dialog(LibraryCategory category, LibraryRules applied,
                           cx::Action<void(LibraryRules)>          apply,
                           cx::Action<void(vui::PopupCloseReason)> dismiss, vui::Size size)
    -> cx::Element {
    if (size.width <= 0 || size.height <= 0) return {};
    auto category_scope = cx::group(cx::Key { Serial(category) });
    if (! applied) applied = make_rc<LibraryRuleSet>().to_const();
    const auto         initial = cx::remember([&] {
        return Draft { make_rc<FilterDraft>(*applied.get()).to_const() };
    });
    const auto         draft   = cx::state(initial);
    const auto         menu    = cx::state(Option<FilterMenu> {});
    const FilterEditor editor {
        category, library_filter_fields(category)[usize()], applied, draft, menu
    };
    const auto theme              = mat::current_theme();
    const auto width              = min(Scalar(420), max(Scalar(1), size.width - 48));
    const auto padding            = min(Scalar(16), width / 12);
    const auto inner              = width - 2 * padding;
    auto [rows, dirty, can_apply] = filter_rows(editor, inner);
    auto toolbar                  = filter_toolbar(editor, inner, ! rows.is_empty());
    auto actions                  = filter_actions(editor, dirty, can_apply, apply);

    auto body = cx::elements(
        { caption(l10n::browse::filter().as_str(), theme, mat::TypographyRole::HeadlineSmall),
          rstd::move(toolbar) });
    if (! rows.is_empty()) {
        const auto list_node = cx::node();
        const auto list_height =
            min(Scalar(480), max(Scalar(0), size.height - 32 - 2 * padding - 152));
        auto list =
            cx::scroll_view(cx::column(rstd::move(rows)).width(inner).gap(2).hit_self(false),
                            { .motion          = { .enabled = true },
                              .viewport_layout = { .fit_width = true, .fit_height = true } })
                .width(inner)
                .max_height(list_height)
                .reference(list_node);
        body.push(page_scrollbar(rstd::move(list), list_node));
    }
    body.push(rstd::move(actions));
    auto surface = cx::column(rstd::move(body))
                       .style(NodeStyleBuilder {}
                                  .width(width)
                                  .padding(padding)
                                  .gap(filter_gap)
                                  .radius(28)
                                  .background(theme.colors.surface_container_high)
                                  .hit_self(false)
                                  .build());

    return mat::basic_alert_dialog({
        .on_dismiss_request = dismiss,
        .options            = { .width = Some(Scalar(width)) },
        .content =
            [surface = rstd::move(surface)] {
                return surface;
            },
    });
}
} // namespace qcm::vui_ui
