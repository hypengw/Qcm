export module qcm.vui_ui:pages.mix.management;
import :backend.presentation_message;
import :l10n.browse;
import :media.browse;
import :pages.mix.choice_list;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
enum class MixManagementMode
{
    Closed,
    Create,
    Link
};

struct MixManagementSnapshot {
    MixManagementMode          mode {};
    BrowseRows                 rows;
    rstd::rc::Rc<const rstd::string::SmallStr> error;
    bool                       loading {}, has_more {}, submitting {};
    rstd::rc::Rc<const ClientMessage> choice_error;
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
using namespace vui;

auto dialog_label(ref<str> label, const mat::DialogContentStyle& style) -> cx::Element {
    auto format = style.text.view();
    format.wrap = TextWrap::WordOrCharacter;
    return cx::text(label).format(format).color(style.color);
}

auto dialog_title(String (*label)()) -> mat::DialogSlot {
    return mat::DialogSlot { [label] [[vui::compose]] (const mat::DialogContentStyle& style) {
        return dialog_label(label().as_str(), style);
    } };
}

auto valid_mix_name(const TextEditState& state) -> bool {
    return ! state.composing && ! state.text.text()->trim().is_empty();
}

[[vui::compose]]
auto create_dialog(const MixManagementSnapshot& snapshot, cx::Action<void(String)> create,
                   cx::Element cancel, cx::Action<void(PopupCloseReason)> dismiss,
                   const mat::DialogOptions& options) -> cx::Element {
    const auto& edit    = *cx::require(cx::remember<TextEdit>([] {
                                        return TextEdit::create(""_str).unwrap();
                                       }).get());
    const auto  current = cx::read(edit.value());
    const auto  focus   = *cx::require(cx::remember_focus_requester().get());
    cx::effect({}, [focus](cx::CommittedContext&) {
        (void)focus.request_focus_when_ready();
        return cx::EffectLease {};
    });
    const bool pending = snapshot.submitting;
    const auto submit  = cx::TextFieldSubmitAction { [create, pending](const TextEditState& state) {
        if (! pending && valid_mix_name(state)) create(String::make(state.text.text()));
    } };
    auto confirm = mat::button(pending ? l10n::browse::creating_mix() : l10n::browse::create(),
                               mat::ClickAction { [edit = edit.clone(), submit] {
                                   if (const auto state = edit.state()) submit(*state);
                               } },
                               { .variant = mat::ButtonVariant::Text,
                                 .enabled = ! pending && valid_mix_name(current.value()) });

    return mat::alert_dialog(
        { .confirm = rstd::move(confirm),
          .dismiss = Some(rstd::move(cancel)),
          .title   = Some(dialog_title(l10n::browse::create_mix_dialog)),
          .text    = Some(mat::DialogSlot {
              [edit = edit.clone(), submit, focus, pending, error = snapshot.error]
              [[vui::compose]] (const mat::DialogContentStyle& style) -> cx::Element {
                  auto field =
                      mat::text_field(edit,
                                      { .placeholder    = l10n::browse::mix_name(),
                                        .semantic_label = l10n::browse::mix_name() },
                                      { .variant         = mat::TextFieldVariant::Filled,
                                        .enabled         = ! pending,
                                        .submitted       = Some(cx::TextFieldSubmitAction(submit)),
                                        .focus_requester = Some(cx::FocusRequester(focus)) });
                  auto parts = cx::elements({ rstd::move(field) });
                  if (error && ! error->is_empty()) {
                      auto error_style  = style;
                      error_style.color = cx::require(mat::current_theme()).colors.error;
                      parts.push(dialog_label(error->as_str(), error_style));
                  }
                  return cx::column(rstd::move(parts))
                      .style(NodeStyleBuilder {}.horizontal(Alignment::Stretch).gap(8).build());
              } }) },
        dismiss,
        options);
}

[[vui::compose]]
auto link_dialog(const MixManagementSnapshot& snapshot, ActivateMedia link,
                 cx::Action<void()> load_more, cx::Element cancel,
                 cx::Action<void(PopupCloseReason)> dismiss, const mat::DialogOptions& options)
    -> cx::Element {
    return mat::alert_dialog(
        { .confirm = rstd::move(cancel),
          .title   = Some(dialog_title(l10n::browse::link_mix_dialog)),
          .body    = Some(mat::DialogSlot {
              [snapshot, link, load_more] [[vui::compose]] (const mat::DialogContentStyle& style) {
                  return mix_choice_list({ .rows        = snapshot.rows,
                                           .load_error  = snapshot.choice_error,
                                           .write_error = snapshot.error,
                                           .loading     = snapshot.loading,
                                           .has_more    = snapshot.has_more,
                                           .submitting  = snapshot.submitting,
                                           .show_covers = true },
                                         link,
                                         load_more,
                                         style);
              } }) },
        dismiss,
        options);
}
} // namespace

export [[vui::compose]]
auto mix_management_dialog(const MixManagementSnapshot& snapshot, cx::Action<void(String)> create,
                           ActivateMedia link, cx::Action<void()> load_more,
                           cx::Action<void(vui::PopupCloseReason)> dismiss, vui::Size size)
    -> cx::Element {
    if (snapshot.mode == MixManagementMode::Closed || size.width <= 0 || size.height <= 0)
        return {};

    auto               mode_scope = cx::group(cx::Key { Serial(snapshot.mode) });
    const auto         width      = rstd::cmp::min(Scalar(420), size.width);
    mat::DialogOptions options { .width = Some(Scalar(width)) };
    if (snapshot.submitting) options.outside_press = OutsidePressPolicy::Ignore;
    auto cancel =
        mat::button(l10n::browse::cancel(),
                    mat::ClickAction { [dismiss] {
                        dismiss(PopupCloseReason::Escape);
                    } },
                    { .variant = mat::ButtonVariant::Text, .enabled = ! snapshot.submitting });

    if (snapshot.mode == MixManagementMode::Create)
        return create_dialog(snapshot, create, rstd::move(cancel), dismiss, options);
    return link_dialog(snapshot, link, load_more, rstd::move(cancel), dismiss, options);
}
} // namespace qcm::vui_ui
