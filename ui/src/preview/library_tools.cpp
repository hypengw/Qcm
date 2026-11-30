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
    auto button =
        mat::icon_button(label.clone(),
                         mat::ButtonSlot { [icon](const mat::ButtonContentScope& scope) {
                             return mat::symbol(icon, scope.icon_size, scope.color).unwrap();
                         } },
                         mat::ClickAction { [popup, kind] {
                             (void)popup.set(kind);
                         } },
                         { .variant = active ? mat::IconButtonVariant::FilledTonal
                                             : mat::IconButtonVariant::Standard });
    return mat::tooltip_box(
        rstd::move(button),
        mat::TooltipContent { [label = rstd::move(label)](const mat::TooltipScope&) {
            return mat::plain_tooltip(label.clone());
        } });
}

[[vui::compose]]
auto sort_item(String label, Index index, bool selected, LibraryCriteria next,
               ChangeLibraryCriteria change, PopupState popup) -> cx::Element {
    return mat::dropdown_menu_item(
        { .label = rstd::move(label) },
        mat::ClickAction { [next = rstd::move(next), selected, change, popup] {
            if (close_popup(popup, ToolsPopup::Sort) && ! selected) change(next);
        } },
        { .selected = Some(bool(selected)), .position = { index, 2 } });
}

[[vui::compose]]
auto sort_groups(const LibraryCriteria& criteria, ChangeLibraryCriteria change, PopupState popup)
    -> cx::Element {
    constexpr String (*sort_labels[])() { window_text::original_order, window_text::name };
    constexpr String (*direction_labels[])() { window_text::ascending, window_text::descending };
    auto sort = cx::elements({ mat::dropdown_menu_group_label(window_text::sort_by()) });
    auto direction =
        cx::elements({ mat::dropdown_menu_group_label(window_text::sort_direction()) });
    for (Index index {}; index < 2; ++index) {
        auto next = criteria;
        next.sort = index == 0 ? LibrarySort::Original : LibrarySort::Name;
        sort.push(
            sort_item(sort_labels[index](), index, criteria.sort == next.sort, next, change, popup)
                .key(cx::Key { Serial(index) }));
        next           = criteria;
        next.ascending = index == 0;
        direction.push(sort_item(direction_labels[index](),
                                 index,
                                 criteria.ascending == next.ascending,
                                 next,
                                 change,
                                 popup)
                           .key(cx::Key { Serial(index) }));
    }
    return cx::fragment(
        { mat::dropdown_menu_group(rstd::move(sort), { .position = { 0, 2 } }),
          mat::dropdown_menu_group(rstd::move(direction), { .position = { 1, 2 } }) });
}

[[vui::compose]]
auto filter_dialog(const LibraryCriteria& criteria, ChangeLibraryCriteria change, PopupState popup)
    -> cx::Element {
    const auto* draft  = cx::require(cx::remember<TextEdit>([&criteria] {
                                        return TextEdit::create(criteria.filter.as_str()).unwrap();
                                     }).get());
    const auto  submit = cx::Action<void(String)> { [criteria, change, popup](String filter) {
        if (! close_popup(popup, ToolsPopup::Filter) || criteria.filter == filter) return;
        auto next   = criteria;
        next.filter = rstd::move(filter);
        change(rstd::move(next));
    } };

    auto apply  = mat::button(window_text::apply(),
                              mat::ClickAction { [draft = draft->clone(), submit] {
                                 if (auto current = draft.state())
                                     submit(String::make(current->text.text()));
                              } },
                              { .variant = mat::ButtonVariant::Text });
    auto cancel = mat::button(window_text::cancel(),
                              mat::ClickAction { [popup] {
                                  (void)close_popup(popup, ToolsPopup::Filter);
                              } },
                              { .variant = mat::ButtonVariant::Text });
    return mat::alert_dialog(
        { .confirm = rstd::move(apply),
          .dismiss = Some(rstd::move(cancel)),
          .title   = Some(mat::DialogSlot { [](const mat::DialogContentStyle& style) {
              return cx::with_semantics(
                  cx::text(window_text::filter().as_str())
                      .format(style.text.view())
                      .color(style.color),
                  { .role = SemanticsRole::Text, .label = window_text::filter() });
          } }),
          .text    = Some(mat::DialogSlot {
              [draft = draft->clone(), submit] [[vui::compose]] (const mat::DialogContentStyle&) {
                  auto field = mat::text_field(draft,
                                               { .label = window_text::filter_text() },
                                               { .variant   = mat::TextFieldVariant::Outlined,
                                                 .submitted = Some(cx::TextFieldSubmitAction {
                                                     [submit](const TextEditState& value) {
                                                         submit(String::make(value.text.text()));
                                                     } }) });
                  auto clear = mat::button(window_text::clear(),
                                           mat::ClickAction { [submit] {
                                               submit(String {});
                                           } },
                                           { .variant = mat::ButtonVariant::Text })
                                   .style(NodeStyleBuilder {}.horizontal(Alignment::End).build());
                  return cx::Column { rstd::move(field), rstd::move(clear) }.style(
                      NodeStyleBuilder {}
                          .gap(4)
                          .horizontal(Alignment::Stretch)
                          .hit_self(false)
                          .build());
              } }) },
        dismiss_request(popup, ToolsPopup::Filter),
        { .width = Some(Scalar(360)) });
}
} // namespace

auto library_tools(const LibraryCriteria& criteria, ChangeLibraryCriteria change, vui::Scalar width,
                   cx::ContentFor<cx::Element> body) -> cx::Element {
    const auto popup   = cx::state(ToolsPopup::None);
    const auto visible = cx::read(popup.value()).value();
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

    auto overlays = cx::elements({ mat::dropdown_menu(
        visible == ToolsPopup::Sort,
        anchor,
        cx::Content { [criteria, change, popup] [[vui::compose]] () -> cx::Element {
            return sort_groups(criteria, change, popup);
        } },
        dismiss_request(popup, ToolsPopup::Sort)) });
    if (visible == ToolsPopup::Filter) overlays.push(filter_dialog(criteria, change, popup));

    return cx::window_popup_host(
        body.compose(cx::Key { "library-tools-body"_str }, rstd::move(toolbar)),
        rstd::move(overlays));
}
} // namespace qcm::vui_ui
