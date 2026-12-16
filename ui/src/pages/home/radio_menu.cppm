export module qcm.vui_ui:pages.home.radio_menu;
import :pages.home.recommendations;
import :icons;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using vui::Index;
using vui::PopupCloseReason;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
export inline constexpr vui::Scalar home_radio_controls_height = 40;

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

[[vui::compose]]
auto field_group(const HomeRadioState& radio, usize field_index, cx::Action<void()> dismiss,
                 ConfigureHomeRadio configure) -> cx::Element {
    const auto&      field    = radio.definition->fields[field_index];
    const auto       selected = current_value(radio, field);
    const auto       count    = Index(field.options.len().to_primitive());
    Vec<cx::Element> items;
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
    return mat::dropdown_menu_group({ .items = rstd::move(items) });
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
    cx::on_change({ busy }, [open, busy] {
        if (busy) (void)open.set(false);
    });
    const cx::Action<void()> dismiss { [open] {
        (void)open.set(false);
    } };
    auto chip       = mat::assist_chip({
        .label = String::make(label),
        .on_click =
            [open, expanded] {
                (void)open.set(! expanded);
            },
        .enabled                  = ! busy,
        .minimum_interactive_size = Some(Scalar(home_radio_controls_height)),
        .trailing =
            [](const mat::ChipContentScope& scope) {
                return mat::symbol(icons::expand_more(), scope.icon_size, scope.color).unwrap();
            },
    });
    auto semantics  = Button::default_semantics();
    semantics.label = String::make(name);
    semantics.value = String::make(label);
    auto menu       = mat::dropdown_menu({
        .expanded = expanded && ! busy,
        .anchor   = anchor,
        .on_dismiss_request =
            [dismiss](PopupCloseReason) {
                dismiss();
            },
        .options = { .presentation = cx::PopupPresentation::Overlay },
        .content =
            [radio = rstd::move(radio), field_index, dismiss, configure]() {
                return field_group(radio, field_index, dismiss, configure);
            },
    });
    return cx::fragment(
        { cx::with_semantics(rstd::move(chip).reference(anchor), rstd::move(semantics)),
          rstd::move(menu) });
}
} // namespace

export auto home_radio_has_options(const HomeRadioState& radio) -> bool {
    if (! radio.definition) return false;
    for (const auto& field : radio.definition->fields)
        if (! field.options.is_empty()) return true;
    return false;
}

export [[vui::compose]]
auto home_radio_controls(const HomeRadioState& radio, vui::Scalar width,
                         ConfigureHomeRadio configure) -> cx::Element {
    using namespace vui;
    if (! radio.definition) return {};
    Vec<cx::Element> chips;
    for (usize index; index < radio.definition->fields.len(); ++index) {
        const auto& field = radio.definition->fields[index];
        if (field.options.is_empty()) continue;
        const auto key   = cx::Key { field.key.as_str() };
        auto       group = cx::group(key);
        chips.push(radio_field_chip(radio, index, configure).key(key));
    }
    auto strip = cx::row({ .modifier = cx::Modifier {}
                                           .height(home_radio_controls_height)
                                           .padding(Insets { .left = 8, .right = 8 }),
                           .gap      = 8,
                           .hit_self = false },
                         rstd::move(chips));
    return cx::scroll_view(rstd::move(strip),
                           { .axes       = { .horizontal = true, .vertical = false },
                             .wheel_mode = ScrollWheelMode::SingleAxis,
                             .motion     = { .enabled = true } })
        .width(width)
        .height(home_radio_controls_height);
}
} // namespace qcm::vui_ui
