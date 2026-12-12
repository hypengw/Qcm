export module qcm.vui_ui:pages.home.radio_menu;
import :l10n.browse;
import :components.chip_flow;
import :pages.home.recommendations;
import :icons;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;
using vui::Index;
using vui::PopupCloseReason;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace
{
using namespace vui;

auto current_value(const HomeRadioState& radio, const HomeRadioField& field) -> ref<str> {
    if (radio.values) {
        for (const auto& value : *radio.values.get()) {
            if (value.key.as_str() == field.key.as_str()) return value.value.as_str();
        }
    }
    return field.value.as_str();
}

auto header_text(ref<str> label, const mat::Theme& theme, mat::TypographyRole role) -> cx::Element {
    auto format      = theme.typography.get(role).format();
    format.wrap      = TextWrap::WordOrCharacter;
    format.max_lines = 2;
    format.overflow  = TextOverflow::Ellipsis;
    return cx::with_semantics(cx::text(label).format(format).color(theme.colors.on_surface_variant),
                              { .role = SemanticsRole::Text, .label = String::make(label) })
        .style(NodeStyleBuilder {}.hit_test_visible(false).build());
}

[[vui::compose]]
auto group_header(ref<str> name, ref<str> description) -> cx::Element {
    if (description.is_empty())
        return mat::dropdown_menu_group_label({ .label = String::make(name) });
    const auto theme = mat::current_theme();
    return cx::Column { header_text(name, theme, mat::TypographyRole::LabelLarge),
                        header_text(description, theme, mat::TypographyRole::BodySmall) }
        .style(NodeStyleBuilder {}
                   .horizontal(Alignment::Stretch)
                   .padding(12)
                   .gap(2)
                   .hit_test_visible(false)
                   .build());
}

[[vui::compose]]
auto field_group(const HomeRadioState& radio, usize field_index, mat::MenuPosition position,
                 cx::Action<void()> dismiss, ConfigureHomeRadio configure, bool show_header)
    -> cx::Element {
    const auto&      field    = radio.definition->fields[field_index];
    const auto       name     = field.name.is_empty() ? field.key.as_str() : field.name.as_str();
    const auto       selected = current_value(radio, field);
    const auto       count    = Index(field.options.len().to_primitive());
    Vec<cx::Element> items;
    if (show_header) items.push(group_header(name, field.description.as_str()));
    for (Index index {}; index < count; ++index) {
        const auto& option     = field.options[usize(index)];
        const bool  is_current = option.value.as_str() == selected;
        items.push(mat::dropdown_menu_item(
                       {
                           .label = String::make(option.name.is_empty() ? option.value.as_str()
                                                                        : option.name.as_str()),
                           .on_click =
                               [dismiss,
                                configure,
                                id    = radio.definition->id,
                                key   = field.key.clone(),
                                value = option.value.clone(),
                                is_current] {
                                   dismiss();
                                   if (! is_current)
                                       configure(id,
                                                 String::make(key.as_str()),
                                                 String::make(value.as_str()));
                               },
                           .enabled         = ! radio.busy,
                           .selected        = Some(bool(is_current)),
                           .position        = { index, count },
                           .supporting_text = option.description.is_empty()
                                                  ? None<String>()
                                                  : Some(String::make(option.description.as_str())),
                       })
                       .key(cx::Key { option.value.as_str() }));
    }
    return mat::dropdown_menu_group(
        { .items = rstd::move(items), .options = { .position = position } });
}

[[vui::compose]]
auto radio_field_chip(HomeRadioState radio, usize field_index, ConfigureHomeRadio configure)
    -> cx::Element {
    const auto& field    = radio.definition->fields[field_index];
    const auto  name     = field.name.is_empty() ? field.key.as_str() : field.name.as_str();
    const auto  selected = current_value(radio, field);
    auto        label    = selected.is_empty() ? name : selected;
    for (const auto& option : field.options)
        if (option.value.as_str() == selected && ! option.name.is_empty()) {
            label = option.name.as_str();
            break;
        }

    const auto anchor   = cx::node();
    const auto open     = cx::state(false);
    const auto expanded = open.get();
    const bool busy     = radio.busy;
    cx::effect(cx::EffectKeys { cx::Key { Serial(busy) } }, [open, busy](cx::CommittedContext&) {
        if (busy) (void)open.set(false);
        return cx::EffectLease {};
    });
    const cx::Action<void()> dismiss { [open] {
        (void)open.set(false);
    } };
    auto                     chip       = mat::assist_chip({
                                                               .label = String::make(label),
                                                               .on_click =
                                                                   [open, expanded] {
                                             (void)open.set(! expanded);
                                                                   },
                                                               .enabled = ! busy,
                                                               .trailing =
                                                                   [](const mat::ChipContentScope& scope) {
                                             return mat::symbol(icons::expand_more(),
                                                                scope.icon_size,
                                                                scope.color)
                                                 .unwrap();
                                                                   },
                                                           })
                                              .reference(anchor);
    auto semantics  = Button::default_semantics();
    semantics.label = String::make(name);
    semantics.value = String::make(label);
    auto menu                           = mat::dropdown_menu({
        .expanded = expanded && ! busy,
        .anchor   = anchor,
        .on_dismiss_request =
            [dismiss](PopupCloseReason) {
                dismiss();
            },
        .content =
            [radio = rstd::move(radio), field_index, dismiss, configure]() {
                return field_group(radio, field_index, {}, dismiss, configure, false);
            },
    });
    return cx::Column { cx::with_semantics(rstd::move(chip), rstd::move(semantics)),
                        rstd::move(menu) }
        .style(NodeStyleBuilder {}.hit_self(false).build());
}

[[vui::compose]]
auto restart_group(const HomeRadioState& radio, mat::MenuPosition position,
                   cx::Action<void()> dismiss, RestartHomeRadio restart) -> cx::Element {
    const auto&      definition = *radio.definition.get();
    Vec<cx::Element> items;
    if (position.count == 1 && ! definition.name.is_empty()) {
        const auto description = radio.description && ! radio.description->is_empty()
                                     ? radio.description->as_str()
                                     : definition.description.as_str();
        items.push(group_header(definition.name.as_str(), description));
    }
    items.push(mat::dropdown_menu_item({
        .label = definition.restart_label.is_empty()
                     ? l10n::browse::restart_radio()
                     : String::make(definition.restart_label.as_str()),
        .on_click =
            [dismiss, restart, id = definition.id] {
                dismiss();
                restart(id);
            },
        .enabled = ! radio.busy,
        .leading =
            [](const mat::ButtonContentScope& scope) {
                return mat::symbol(icons::refresh(), scope.icon_size, scope.color).unwrap();
            },
    }));
    return mat::dropdown_menu_group(
        { .items = rstd::move(items), .options = { .position = position } });
}
} // namespace

export auto home_radio_has_options(const HomeRadioState& radio) -> bool {
    if (! radio.definition) return false;
    for (const auto& field : radio.definition->fields)
        if (! field.options.is_empty()) return true;
    return false;
}

export [[vui::compose]]
auto home_radio_chips(const HomeRadioState& radio, vui::Scalar width, ConfigureHomeRadio configure)
    -> cx::Element {
    if (! radio.definition) return {};
    constexpr Scalar inset = 8;
    Vec<cx::Element> chips;
    for (usize index; index < radio.definition->fields.len(); ++index) {
        const auto& field = radio.definition->fields[index];
        if (field.options.is_empty()) continue;
        const auto key   = cx::Key { field.key.as_str() };
        auto       group = cx::group(key);
        chips.push(radio_field_chip(radio, index, configure).key(key));
    }
    return cx::Column { chip_flow(rstd::move(chips), rstd::cmp::max(Scalar(0), width - 2 * inset)) }
        .style(NodeStyleBuilder {}.width(width).padding(inset).hit_self(false).build());
}

export [[vui::compose]]
auto home_radio_menu(const HomeRadioState& radio, cx::NodeRef anchor, cx::Action<void()> dismiss,
                     ConfigureHomeRadio configure, RestartHomeRadio restart) -> cx::Element {
    if (! radio.definition) return cx::fragment();
    const auto& definition = *radio.definition.get();
    Index       count      = Index(definition.can_restart);
    for (const auto& field : definition.fields) {
        if (! field.options.is_empty()) ++count;
    }
    if (count == 0) return cx::fragment();

    return mat::dropdown_menu({
        .expanded = true,
        .anchor   = rstd::move(anchor),
        .on_dismiss_request =
            [dismiss](PopupCloseReason) {
                dismiss();
            },
        .content =
            [radio, count, dismiss, configure, restart] {
                const auto&      definition = *radio.definition.get();
                Vec<cx::Element> groups;
                Index            index {};
                for (usize field_index; field_index < definition.fields.len(); ++field_index) {
                    const auto& field = definition.fields[field_index];
                    if (field.options.is_empty()) continue;
                    groups.push(
                        field_group(
                            radio, field_index, { index++, count }, dismiss, configure, true)
                            .key(cx::Key { field.key.as_str() }));
                }
                if (definition.can_restart) {
                    groups.push(restart_group(radio, { index, count }, dismiss, restart)
                                    .key(cx::Key { vui::Serial(0) }));
                }

                return cx::fragment(rstd::move(groups));
            },
    });
}
} // namespace qcm::vui_ui
