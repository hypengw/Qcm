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
    MixManagementMode                          mode {};
    BrowseRows                                 rows;
    rstd::rc::Rc<const rstd::string::SmallStr> error;
    bool                                       loading {}, has_more {}, submitting {};
    rstd::rc::Rc<const ClientMessage>          choice_error;
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
using namespace vui;

[[vui::compose]]
auto dialog_label(ref<str> label, const mat::DialogContentStyle& style) -> cx::Element {
    return mat::text({ .value = String::make(label),
                       .color = Some(Color(style.color)),
                       .wrap  = Some(TextWrap::WordOrCharacter),
                       .style = Some(TextFormatValue(style.text)) });
}

auto valid_mix_name(const TextEditState& state) -> bool {
    return ! state.composing && ! state.text.text()->trim().is_empty();
}

struct MixNameInput {
    TextEdit           edit;
    cx::FocusRequester focus;
    bool               valid;
};

[[vui::compose]]
auto remember_mix_name() -> MixNameInput {
    auto       edit    = cx::remember([] {
        return TextEdit::create(""_str).unwrap();
    });
    const auto current = cx::snapshot(edit.value());
    const auto focus   = *cx::require(cx::remember_focus_requester().get());
    cx::on_change({}, [focus] {
        (void)focus.request_focus_when_ready();
    });
    return { rstd::move(edit), focus, valid_mix_name(current.value()) };
}

[[vui::compose]]
auto create_dialog(const MixManagementSnapshot& snapshot, cx::Action<void(String)> create,
                   cx::Content cancel, cx::Action<void(PopupCloseReason)> dismiss,
                   mat::DialogOptions options) -> cx::Element {
    const auto [edit, focus, valid] = remember_mix_name();
    const bool pending              = snapshot.submitting;
    const auto submit = cx::TextFieldSubmitAction { [create, pending](const TextEditState& state) {
        if (! pending && valid_mix_name(state)) create(String::make(state.text.text()));
    } };
    return mat::alert_dialog({
        .on_dismiss_request = dismiss,
        .options            = rstd::move(options),
        .title =
            [](const mat::DialogContentStyle& style) {
                return dialog_label(l10n::browse::create_mix_dialog().as_str(), style);
            },
        .text = [edit = edit.clone(), submit, focus, pending, error = snapshot.error](
                    const mat::DialogContentStyle& style) -> cx::Element {
            auto field = mat::text_field({
                .model           = edit.clone(),
                .placeholder     = l10n::browse::mix_name(),
                .semantic_label  = l10n::browse::mix_name(),
                .on_submit       = submit,
                .variant         = mat::TextFieldVariant::Filled,
                .enabled         = ! pending,
                .focus_requester = Some(cx::FocusRequester(focus)),
            });
            auto parts = cx::elements({ rstd::move(field) });
            if (error && ! error->is_empty()) {
                auto error_style  = style;
                error_style.color = mat::current_theme().colors.error;
                parts.push(dialog_label(error->as_str(), error_style));
            }
            return cx::column({ .gap = 8 }, rstd::move(parts)).align_x(Alignment::Stretch);
        },
        .dismiss_button = rstd::move(cancel),
        .confirm_button =
            [pending, enabled = ! pending && valid, edit = edit.clone(), submit] {
                return mat::button({
                    .label = pending ? l10n::browse::creating_mix() : l10n::browse::create(),
                    .on_click =
                        [edit = edit.clone(), submit] {
                            if (const auto state = edit.state()) submit(*state);
                        },
                    .enabled = enabled,
                    .variant = mat::ButtonVariant::Text,
                });
            },
    });
}

[[vui::compose]]
auto link_dialog(const MixManagementSnapshot& snapshot, ActivateMedia link,
                 cx::Action<void()> load_more, cx::Content cancel,
                 cx::Action<void(PopupCloseReason)> dismiss, mat::DialogOptions options)
    -> cx::Element {
    return mat::alert_dialog({
        .on_dismiss_request = dismiss,
        .options            = rstd::move(options),
        .title =
            [](const mat::DialogContentStyle& style) {
                return dialog_label(l10n::browse::link_mix_dialog().as_str(), style);
            },
        .content =
            [snapshot, link, load_more](const mat::DialogContentStyle& style) {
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
            },
        .confirm_button = rstd::move(cancel),
    });
}
} // namespace

export struct MixManagementArgs {
    MixManagementSnapshot                   snapshot;
    cx::Action<void(String)>                create;
    ActivateMedia                           link;
    cx::Action<void()>                      load_more;
    cx::Action<void(vui::PopupCloseReason)> dismiss;
    vui::Size                               size;
};

export [[vui::compose]]
auto mix_management_dialog(MixManagementArgs args) -> cx::Element {
    const auto& snapshot = args.snapshot;
    const auto  size     = args.size;
    if (snapshot.mode == MixManagementMode::Closed || size.width <= 0 || size.height <= 0)
        return {};

    auto               mode_scope = cx::group(cx::Key { Serial(snapshot.mode) });
    const auto         width      = rstd::cmp::min(Scalar(420), size.width);
    mat::DialogOptions options { .width = Some(Scalar(width)) };
    if (snapshot.submitting) options.outside_press = OutsidePressPolicy::Ignore;
    cx::Content cancel = [dismiss = args.dismiss, pending = snapshot.submitting] {
        return mat::button({
            .label = l10n::browse::cancel(),
            .on_click =
                [dismiss] {
                    dismiss(PopupCloseReason::Escape);
                },
            .enabled = ! pending,
            .variant = mat::ButtonVariant::Text,
        });
    };

    if (snapshot.mode == MixManagementMode::Create)
        return create_dialog(
            snapshot, args.create, rstd::move(cancel), args.dismiss, rstd::move(options));
    return link_dialog(
        snapshot, args.link, args.load_more, rstd::move(cancel), args.dismiss, rstd::move(options));
}
} // namespace qcm::vui_ui
