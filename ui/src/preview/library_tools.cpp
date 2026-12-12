module qcm.vui_ui;
import :preview.library_tools;
import :icons;
import :l10n.window;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;
namespace window_text = qcm::vui_ui::l10n::window;

namespace qcm::vui_ui
{
namespace
{
using namespace vui;

enum class ToolsPopup
{
    None,
    Sort,
    Filter
};

using PopupState = cx::State<ToolsPopup>;

auto close_popup(PopupState popup, ToolsPopup kind) -> bool {
    const auto current = vui::state::read(popup.value());
    return current && current->value() == kind && popup.set(ToolsPopup::None).is_ok();
}

auto dismiss_request(PopupState popup, ToolsPopup kind) -> cx::Action<void(PopupCloseReason)> {
    return cx::Action<void(PopupCloseReason)> { [popup, kind](PopupCloseReason) {
        (void)close_popup(popup, kind);
    } };
}

[[vui::compose]]
auto tool_button(String label, mat::VectorIcon icon, bool active, PopupState popup, ToolsPopup kind)
    -> cx::Element {
    auto button = mat::icon_button({
        .label = label.clone(),
        .on_click =
            [popup, kind] {
                (void)popup.set(kind);
            },
        .variant = active ? mat::IconButtonVariant::FilledTonal : mat::IconButtonVariant::Standard,
        .content =
            [icon](const mat::ButtonContentScope& scope) {
                return mat::symbol(icon, scope.icon_size, scope.color).unwrap();
            },
    });
    return mat::tooltip_box({
        .anchor = rstd::move(button),
        .content =
            [label = rstd::move(label)] {
                return mat::plain_tooltip({ .label = label.clone() });
            },
    });
}

[[vui::compose]]
auto sort_item(String label, Index index, bool selected, LibraryCriteria next,
               ChangeLibraryCriteria change, PopupState popup) -> cx::Element {
    return mat::dropdown_menu_item({
        .label = rstd::move(label),
        .on_click =
            [next = rstd::move(next), selected, change, popup] {
                if (close_popup(popup, ToolsPopup::Sort) && ! selected) change(next);
            },
        .selected = Some(bool(selected)),
        .position = { index, 2 },
    });
}

[[vui::compose]]
auto sort_groups(const LibraryCriteria& criteria, ChangeLibraryCriteria change, PopupState popup)
    -> cx::Element {
    String sort_labels[] { window_text::original_order(), window_text::name() };
    String direction_labels[] { window_text::ascending(), window_text::descending() };
    auto   sort =
        cx::elements({ mat::dropdown_menu_group_label({ .label = window_text::sort_by() }) });
    auto direction = cx::elements(
        { mat::dropdown_menu_group_label({ .label = window_text::sort_direction() }) });
    for (Index index {}; index < 2; ++index) {
        auto next = criteria;
        next.sort = index == 0 ? LibrarySort::Original : LibrarySort::Name;
        sort.push(sort_item(rstd::move(sort_labels[index]),
                            index,
                            criteria.sort == next.sort,
                            next,
                            change,
                            popup)
                      .key(cx::Key { Serial(index) }));
        next           = criteria;
        next.ascending = index == 0;
        direction.push(sort_item(rstd::move(direction_labels[index]),
                                 index,
                                 criteria.ascending == next.ascending,
                                 next,
                                 change,
                                 popup)
                           .key(cx::Key { Serial(index) }));
    }
    return cx::fragment({ mat::dropdown_menu_group(
                              { .items = rstd::move(sort), .options = { .position = { 0, 2 } } }),
                          mat::dropdown_menu_group({
                              .items   = rstd::move(direction),
                              .options = { .position = { 1, 2 } },
                          }) });
}

[[vui::compose]]
auto filter_dialog(const LibraryCriteria& criteria, ChangeLibraryCriteria change, PopupState popup)
    -> cx::Element {
    auto        draft  = cx::remember([&criteria] {
        return TextEdit::create(criteria.filter.as_str()).unwrap();
    });
    const auto  submit = cx::Action<void(String)> { [criteria, change, popup](String filter) {
        if (! close_popup(popup, ToolsPopup::Filter) || criteria.filter == filter) return;
        auto next   = criteria;
        next.filter = rstd::move(filter);
        change(rstd::move(next));
    } };

    return mat::alert_dialog({
        .on_dismiss_request = dismiss_request(popup, ToolsPopup::Filter),
        .options            = { .width = Some(Scalar(360)) },
        .title =
            [](const mat::DialogContentStyle& style) {
                return cx::with_semantics(
                    cx::text(window_text::filter().as_str())
                        .format(style.text.view())
                        .color(style.color),
                    { .role = SemanticsRole::Text, .label = window_text::filter() });
            },
        .text =
            [draft = draft.clone(), submit] {
                auto field = mat::text_field({
                    .model = draft.clone(),
                    .label = window_text::filter_text(),
                    .on_submit =
                        [submit](const TextEditState& value) {
                            submit(String::make(value.text.text()));
                        },
                    .variant = mat::TextFieldVariant::Outlined,
                });
                auto clear = mat::button({
                                             .label = window_text::clear(),
                                             .on_click =
                                                 [submit] {
                                                     submit(String {});
                                                 },
                                             .variant = mat::ButtonVariant::Text,
                                         })
                                 .style(NodeStyleBuilder {}.horizontal(Alignment::End).build());
                return cx::Column { rstd::move(field), rstd::move(clear) }.style(
                    NodeStyleBuilder {}
                        .gap(4)
                        .horizontal(Alignment::Stretch)
                        .hit_self(false)
                        .build());
            },
        .dismiss_button =
            [popup] {
                return mat::button({ .label = window_text::cancel(),
                                     .on_click =
                                         [popup] {
                                             (void)close_popup(popup, ToolsPopup::Filter);
                                         },
                                     .variant = mat::ButtonVariant::Text });
            },
        .confirm_button =
            [draft = rstd::move(draft), submit] {
                return mat::button({ .label = window_text::apply(),
                                     .on_click =
                                         [draft = draft.clone(), submit] {
                                             if (auto current = draft.state())
                                                 submit(String::make(current->text.text()));
                                         },
                                     .variant = mat::ButtonVariant::Text });
            },
    });
}
} // namespace

auto library_tools(const LibraryCriteria& criteria, ChangeLibraryCriteria change, vui::Scalar width,
                   cx::ContentFor<cx::Element> body) -> cx::Element {
    const auto popup   = cx::state(ToolsPopup::None);
    const auto visible = popup.get();
    const auto anchor  = cx::node();
    auto       sort    = tool_button(window_text::sort_library(),
                                     icons::sort(),
                                     criteria.sort != LibrarySort::Original || ! criteria.ascending,
                                     popup,
                                     ToolsPopup::Sort)
                             .reference(anchor)
                             .style(NodeStyleBuilder {}.vertical(Alignment::Center).build());
    auto       filter  = tool_button(window_text::filter_library(),
                                     icons::filter_list(),
                                     ! criteria.filter.is_empty(),
                                     popup,
                                     ToolsPopup::Filter)
                             .style(NodeStyleBuilder {}.vertical(Alignment::Center).build());
    auto toolbar = cx::Row { rstd::move(sort), rstd::move(filter) }.style(
        NodeStyleBuilder {}
            .width(rstd::cmp::max(Scalar(0), width))
            .height(48)
            .gap(width >= 104 ? 8 : 0)
            .hit_self(false)
            .build());

    auto overlays = cx::elements({ mat::dropdown_menu({
        .expanded           = visible == ToolsPopup::Sort,
        .anchor             = anchor,
        .on_dismiss_request = dismiss_request(popup, ToolsPopup::Sort),
        .content            = [criteria, change, popup]() -> cx::Element {
            return sort_groups(criteria, change, popup);
        },
    }) });
    if (visible == ToolsPopup::Filter) overlays.push(filter_dialog(criteria, change, popup));

    return cx::window_popup_host(
        body.compose(cx::Key { "library-tools-body"_str }, rstd::move(toolbar)),
        rstd::move(overlays));
}
} // namespace qcm::vui_ui
