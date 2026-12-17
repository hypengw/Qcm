module qcm.vui_ui;
import :provider.admin_view;
import :backend.provider_admin;
import :images.covers;
import :icons;
import :components.page_popup;
import :components.page_scrollbar;
import :l10n.provider;
import :provider.admin_model;
import :provider.icon;
import :provider.qr;
import :provider.status;
import :settings;
import :settings.panel;
import qcm.protocol.local;
import rstd;
import vui.material3;
import vui.material3.tokens.foundation;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::cmp::max;
using rstd::cmp::min;
using rstd::rc::Rc;

namespace cx  = vui::compose;
namespace mat = vui::material3;

namespace qcm::vui_ui
{
namespace
{
using namespace vui;
using AdminDispatch = cx::Action<void(ProviderAdminCommand)>;
using AdminForm     = Rc<const ProviderAdminFormView>;
using enum ProviderAdminAction;

[[vui::compose]]
auto provider_type_label(ref<str> type) -> String {
    return type == qcm::protocol::local_provider_type ? l10n::provider::local_music()
                                                      : String::make(type);
}

[[vui::compose]]
auto admin_title(ProviderAdminRoute route) -> String {
    switch (route) {
    case ProviderAdminRoute::Closed: return {};
    case ProviderAdminRoute::Main: return settings_title(SettingsRoute::Main);
    case ProviderAdminRoute::Manage: return l10n::provider::manage_providers();
    case ProviderAdminRoute::Add: return l10n::provider::add_music_provider();
    case ProviderAdminRoute::Setup: return l10n::provider::set_up_provider();
    case ProviderAdminRoute::Edit: return l10n::provider::edit_provider();
    }
    rstd::unreachable();
}

[[vui::compose]]
auto auth_label(ProviderAuthMethod auth) -> String {
    switch (auth) {
    case ProviderAuthMethod::Username: return l10n::provider::username();
    case ProviderAuthMethod::Phone: return l10n::provider::phone();
    case ProviderAuthMethod::Email: return l10n::provider::email();
    case ProviderAuthMethod::Qr: return l10n::provider::qr_code();
    }
    rstd::unreachable();
}

[[vui::compose]]
auto auth_error(const ProviderAdminIssue& issue) -> String {
    if (! issue.detail.is_empty()) return String::make(issue.detail.as_str());
    switch (issue.auth) {
    case ProviderAuthOutcome::WrongPassword: return l10n::provider::wrong_password();
    case ProviderAuthOutcome::NoSuchUsername: return l10n::provider::no_such_username();
    case ProviderAuthOutcome::NoSuchPhone: return l10n::provider::no_such_phone();
    case ProviderAuthOutcome::NoSuchEmail: return l10n::provider::no_such_email();
    default: return l10n::provider::authentication_failed();
    }
}

[[vui::compose]]
auto issue_label(const ProviderAdminIssue& issue) -> String {
    using Issue       = ProviderAdminIssueKind;
    const auto detail = issue.detail.as_str();
    switch (issue.kind) {
    case Issue::None: return {};
    case Issue::ServerChanged: return l10n::provider::server_url_changed();
    case Issue::MissingName: return l10n::provider::enter_provider_name();
    case Issue::MissingServer: return l10n::provider::enter_server_url();
    case Issue::MissingFolder: return l10n::provider::enter_music_folder();
    case Issue::InvalidFolders: return l10n::provider::invalid_music_folders();
    case Issue::FolderPickerFailed: return l10n::provider::folder_picker_failed();
    case Issue::RestartQr: return l10n::provider::restart_qr_for_changed_server();
    case Issue::MissingCredentials: return l10n::provider::enter_credentials();
    case Issue::PluginUnavailable: return l10n::provider::provider_plugin_unavailable();
    case Issue::AuthFailed: return auth_error(issue);
    case Issue::SendFailed: return l10n::provider::send_failed(detail);
    case Issue::LoadTypesFailed: return l10n::provider::load_types_failed(detail);
    case Issue::LoadSettingsFailed: return l10n::provider::load_settings_failed(detail);
    case Issue::PrepareProviderFailed: return l10n::provider::prepare_provider_failed(detail);
    case Issue::LoadQrFailed: return l10n::provider::load_qr_failed(detail);
    case Issue::AuthResponseFailed: return l10n::provider::auth_response_failed(detail);
    case Issue::SaveProviderFailed: return l10n::provider::save_provider_failed(detail);
    case Issue::DeleteProviderFailed: return l10n::provider::delete_provider_failed(detail);
    }
    rstd::unreachable();
}

auto admin_click(AdminDispatch dispatch, ProviderAdminCommand command) -> mat::ClickAction {
    return [dispatch, command] {
        dispatch(command);
    };
}

[[vui::compose]]
auto admin_text(ref<str> text, const mat::Theme& theme,
                mat::TypographyRole role = mat::TypographyRole::BodyMedium, bool error = false,
                bool centered = false) -> cx::Element {
    auto color = error                                     ? theme.colors.error
                 : role == mat::TypographyRole::BodyMedium ? theme.colors.on_surface_variant
                                                           : theme.colors.on_surface;
    return mat::text({ .value     = String::make(text),
                       .role      = role,
                       .color     = Some(color),
                       .alignment = centered ? Some(TextAlignment::Center) : None<TextAlignment>(),
                       .wrap      = Some(TextWrap::WordOrCharacter) })
        .align_x(Alignment::Stretch);
}

auto row_icon(mat::VectorIcon icon) -> mat::ListItemSlot {
    return mat::ListItemSlot { [icon](const mat::ListItemScope& scope) {
        return mat::symbol(icon, scope.icon_size, scope.color).unwrap();
    } };
}

[[vui::compose]]
auto admin_icon_button(String label, mat::VectorIcon icon, mat::ClickAction click,
                       bool enabled = true) -> cx::Element {
    return mat::icon_button({
        .label    = rstd::move(label),
        .on_click = click,
        .enabled  = enabled,
        .tooltip  = mat::label_tooltip(),
        .content  = mat::button_icon_slot(icon),
    });
}

[[vui::compose]]
auto admin_button(String label, AdminDispatch dispatch, ProviderAdminAction action,
                  mat::ButtonVariant variant, bool enabled) -> cx::Element {
    return mat::button({
        .label    = rstd::move(label),
        .on_click = admin_click(dispatch, { action }),
        .enabled  = enabled,
        .variant  = variant,
    });
}

[[vui::compose]]
auto provider_rows(ProviderStatusSnapshot providers, ProviderKinds kinds, AdminDispatch dispatch,
                   bool busy, const mat::Theme& theme) -> cx::Element {
    if (! providers || providers->is_empty()) {
        if (busy) return {};
        return admin_text(l10n::provider::no_providers().as_str(), theme);
    }

    Vec<cx::Element> rows;
    const auto       count  = Index(providers->len().to_primitive());
    const auto       colors = settings_item_colors(theme);
    for (Index i {}; i < count; ++i) {
        const auto& provider = (*providers)[usize(i)];
        const auto  id       = provider.id;
        const auto  key      = cx::Key { Serial(id.to_primitive()) };
        auto        group    = cx::group(key);
        auto        type     = provider_type_label(provider.type.as_str());
        rows.push(mat::list_item(
                      {
                          .headline   = provider.name.clone(),
                          .supporting = type == provider.name ? String {} : rstd::move(type),
                          .on_click   = admin_click(dispatch, { BeginEdit, id }),
                          .enabled    = ! busy,
                          .segment    = mat::list_item_segment(i, count),
                          .colors     = Some(mat::ListItemColors(colors)),
                          .leading =
                              [picture = provider_kind_icon(kinds, provider.type.as_str())](
                                  const mat::ListItemScope& scope) {
                                  return provider_logo(picture, 24, scope.color);
                              },
                          .trailing =
                              [dispatch, id, busy] {
                                  return admin_icon_button(l10n::provider::delete_provider(),
                                                           icons::icon_delete(),
                                                           admin_click(dispatch, { Delete, id }),
                                                           ! busy);
                              },
                      })
                      .key(key));
    }
    return cx::column({ .gap = mat::list_item_segment_gap() }, rstd::move(rows));
}

[[vui::compose]]
auto kind_rows(Rc<const ProviderAdminSnapshot> snapshot, AdminDispatch dispatch,
               const mat::Theme& theme) -> cx::Element {
    Vec<cx::Element> rows;
    const bool       error = ! snapshot->error.is_empty();
    if (error)
        rows.push(admin_text(
            issue_label(snapshot->error).as_str(), theme, mat::TypographyRole::BodyMedium, true));

    const auto& kinds = snapshot->kinds;
    if (kinds && ! kinds->is_empty()) {
        Vec<cx::Element> types;
        const auto       count  = Index(kinds->len().to_primitive());
        const auto       colors = settings_item_colors(theme);
        for (Index i {}; i < count; ++i) {
            const auto&          type  = (*kinds)[usize(i)].name;
            auto                 title = provider_type_label(type.as_str());
            ProviderAdminCommand command { .action = BeginAdd, .index = i };
            if (type == qcm::protocol::local_provider_type)
                command.label = rstd::rc::make_rc<String>(title.clone()).to_const();
            types.push(mat::list_item({
                                          .headline = rstd::move(title),
                                          .on_click = admin_click(dispatch, command),
                                          .enabled  = ! snapshot->busy,
                                          .segment  = mat::list_item_segment(i, count),
                                          .colors   = Some(mat::ListItemColors(colors)),
                                          .leading =
                                              [kinds, i](const mat::ListItemScope& scope) {
                                                  return provider_logo(
                                                      (*kinds)[usize(i)].icon, 24, scope.color);
                                              },
                                          .trailing = row_icon(icons::chevron_right()),
                                      })
                           .key(cx::Key { Serial(i) }));
        }
        rows.push(cx::column({ .gap = mat::list_item_segment_gap() }, rstd::move(types)));
    } else if (! snapshot->busy && ! error) {
        rows.push(admin_text(l10n::provider::no_provider_types().as_str(), theme));
    }

    if (error && ! snapshot->busy)
        rows.push(admin_button(
            l10n::provider::retry(), dispatch, Reload, mat::ButtonVariant::Outlined, true));
    return cx::column({ .gap = 12 }, rstd::move(rows));
}

[[vui::compose]]
auto admin_input(mat::TextFieldArgs args) -> cx::Element {
    return mat::text_field(rstd::move(args)).align_x(Alignment::Stretch);
}

[[vui::compose]]
auto auth_selector(AdminForm owner, AdminDispatch dispatch, bool enabled, Scalar width,
                   const mat::Theme& theme) -> cx::Element {
    const auto& form  = *owner;
    const auto  count = Index(form.methods.len().to_primitive());

    if (width >= 90 * Scalar(count)) {
        Vec<mat::SegmentedButtonItem> methods;
        for (Index i {}; i < count; ++i) {
            const auto method = form.methods[usize(i)];
            methods.push({ .key      = cx::Key { Serial(i) },
                           .label    = auth_label(method),
                           .selected = form.auth && *form.auth == method,
                           .enabled  = enabled });
        }
        return mat::single_choice_segmented_button_row(
                   {
                       .items = rstd::move(methods),
                       .on_selected =
                           [dispatch, count](cx::Key key) {
                               for (Index i {}; i < count; ++i) {
                                   if (key != cx::Key { Serial(i) }) continue;
                                   dispatch({ .action = SelectAuth, .index = i });
                                   return;
                               }
                           },
                       .options = { .show_default_icon = false },
                   })
            .align_x(Alignment::Stretch);
    }

    Vec<cx::Element> rows;
    const auto       colors = settings_item_colors(theme);
    for (Index i {}; i < count; ++i) {
        const auto method = form.methods[usize(i)];
        rows.push(mat::selectable_list_item(
                      {
                          .headline = auth_label(method),
                          .selected = form.auth && *form.auth == method,
                          .on_click = admin_click(dispatch, { .action = SelectAuth, .index = i }),
                          .enabled  = enabled,
                          .segment  = mat::list_item_segment(i, count),
                          .colors   = Some(mat::ListItemColors(colors)),
                      })
                      .key(cx::Key { Serial(i) }));
    }
    return cx::column({ .gap = mat::list_item_segment_gap() }, rstd::move(rows))
        .align_x(Alignment::Stretch);
}

[[vui::compose]]
auto edit_auth_selector(AdminForm owner, AdminDispatch dispatch, bool enabled, Scalar width)
    -> cx::Element {
    Vec<cx::Element> chips;
    for (Index i {}; usize(i) < owner->methods.len(); ++i) {
        const auto method = owner->methods[usize(i)];
        chips.push(mat::input_chip(
                       {
                           .label    = auth_label(method),
                           .selected = owner->auth == Some(method),
                           .on_click = admin_click(dispatch, { .action = SelectAuth, .index = i }),
                           .enabled  = enabled,
                       })
                       .key(cx::Key { Serial(i) }));
    }
    return cx::scroll_view(
               cx::row({ .gap = 8 }, rstd::move(chips)),
               { .axes = { .horizontal = true, .vertical = false }, .motion = { .enabled = true } })
        .modifier(cx::Modifier {}.size(width, 36));
}

[[vui::compose]]
auto qr_panel(AdminForm owner, Scalar width, const mat::Theme& theme) -> cx::Element {
    if (width <= 0) return {};
    const auto& qr = owner->qr;

    const auto padding = min(Scalar(12), width / 4);
    const auto side    = min(Scalar(200), width - 2 * padding);
    const auto extent  = side + 2 * padding;

    auto tile  = qr.phase == ProviderQrPhase::Loading
                     ? mat::circular_progress_indicator(
                           { .extent = Some(min(Scalar(32), side)),
                             .color  = Some(Color(theme.colors.on_primary_fixed_variant)),
                             .label  = l10n::provider::loading_qr_code() })
                           .align_x(Alignment::Center)
                           .align_y(Alignment::Center)
                     : provider_qr_code(qr.url.as_str(), side);
    auto panel = cx::stack(
        { .modifier = cx::Modifier {}.size(extent, extent).padding(padding), .hit_self = false },
        { rstd::move(tile) });

    auto style              = mat::card_style(theme, mat::CardVariant::Elevated);
    style.shape             = mat::ShapeSpec::rounded(12);
    style.colors.container  = { 1, 1, 1, 1 };
    style.elevation.resting = mat::tokens::ElevationTokens::Level3;
    return mat::card({
                         .variant = mat::CardVariant::Elevated,
                         .style   = Some(style),
                         .content =
                             [panel = rstd::move(panel)] {
                                 return panel;
                             },
                     })
        .align_x(Alignment::Center)
        .hit_self(false);
}

[[vui::compose]]
auto qr_auth(AdminForm owner, AdminDispatch dispatch, bool enabled, bool editing, Scalar width,
             const mat::Theme& theme) -> cx::Element {
    const auto&      qr = owner->qr;
    Vec<cx::Element> rows;

    switch (qr.phase) {
    case ProviderQrPhase::Idle: {
        auto button = admin_button(l10n::provider::sign_in_with_qr(),
                                   dispatch,
                                   StartQr,
                                   mat::ButtonVariant::Outlined,
                                   enabled);
        rows.push(rstd::move(button).align_x(Alignment::Center));
        break;
    }
    case ProviderQrPhase::Loading:
    case ProviderQrPhase::Scan:
        if (qr.phase == ProviderQrPhase::Loading || ! qr.url.is_empty())
            rows.push(qr_panel(owner, width, theme));
        break;
    case ProviderQrPhase::Confirm:
    case ProviderQrPhase::Authenticated: {
        const auto side      = min(width, Scalar(96));
        const auto icon_side = side / 2;
        auto       icon = mat::symbol(icons::person(), icon_side, theme.colors.on_surface_variant)
                              .unwrap()
                              .align_x(Alignment::Center)
                              .align_y(Alignment::Center);
        rows.push(cx::stack({ .modifier =
                                  cx::Modifier {}
                                      .size(side, side)
                                      .background(theme.colors.surface_container_highest, side / 2),
                              .hit_test_visible = false },
                            { avatar_art(qr.avatar_url.clone(), side, rstd::move(icon)) })
                      .align_x(Alignment::Center));
        if (! qr.name.is_empty())
            rows.push(
                admin_text(qr.name.as_str(), theme, mat::TypographyRole::TitleSmall, false, true));
        const auto message = ! qr.remote_message.is_empty() ? qr.remote_message.clone()
                             : qr.phase == ProviderQrPhase::Confirm
                                 ? l10n::provider::confirm_on_phone()
                                 : l10n::provider::signed_in();
        rows.push(
            admin_text(message.as_str(), theme, mat::TypographyRole::BodyMedium, false, true));
        break;
    }
    }
    return cx::column(
        { .modifier = cx::Modifier {}.width(width), .gap = editing ? Scalar(12) : Scalar(8) },
        rstd::move(rows));
}

auto field_label(const ProviderAdminFieldView& field) -> ref<str> {
    return (field.name.is_empty() ? field.key : field.name).as_str();
}

[[vui::compose]]
auto choice_label(const ProviderAdminFieldView& field) -> String {
    if (field.selected && usize(*field.selected) < field.options.len())
        return field.options[usize(*field.selected)].clone();
    return l10n::provider::select_option();
}

auto field_caption(ref<str> value, mat::ListItemScope scope, Index lines = 0) -> cx::Element {
    auto format      = scope.text_style.view();
    format.wrap      = TextWrap::WordOrCharacter;
    format.max_lines = lines;
    return scope.text(value).format(format).hit_test_visible(false);
}

auto field_footer(AdminForm form, Index index, Color error_color) -> mat::OptionalListItemSlot {
    const auto& field             = form->fields[usize(index)];
    const bool  description_below = field.kind != ProviderSettingKind::Boolean;
    if ((! description_below || field.description.is_empty()) && field.error.is_empty()) return {};
    return [form, index, description_below, error_color](const mat::ListItemScope& scope) {
        const auto&      field = form->fields[usize(index)];
        Vec<cx::Element> lines;
        if (description_below && ! field.description.is_empty())
            lines.push(field_caption(field.description.as_str(), scope));
        if (! field.error.is_empty())
            lines.push(field_caption(field.error.as_str(), scope).color(error_color));
        return cx::column({ .gap = 4 }, rstd::move(lines));
    };
}

[[vui::compose]]
auto choice_trigger(ref<str> headline, String selected, cx::NodeRef anchor, mat::ClickAction show,
                    bool available, Scalar width) -> cx::Element {
    auto trigger =
        mat::button({
                        .label    = String::make(headline),
                        .on_click = show,
                        .enabled  = available,
                        .variant  = mat::ButtonVariant::Outlined,
                        .size     = Some(mat::ButtonSize::Small),
                        .modifier = cx::Modifier {}.width(width),
                        .trailing = mat::button_icon_slot(icons::expand_more()),
                        .content =
                            [label = selected.clone()](const mat::ButtonContentScope& scope) {
                                auto format      = scope.text_style.view();
                                format.max_lines = 1;
                                format.overflow  = TextOverflow::Ellipsis;
                                return scope.text(label.as_str()).format(format);
                            },
                    })
            .reference(anchor);
    auto semantics  = Button::default_semantics();
    semantics.label = String::make(headline);
    semantics.value = rstd::move(selected);
    return cx::with_semantics(rstd::move(trigger), rstd::move(semantics));
}

[[vui::compose]]
auto choice_options(AdminForm form, Index index, AdminDispatch dispatch, cx::State<bool> open)
    -> cx::Element {
    const auto&      field = form->fields[usize(index)];
    const auto       count = Index(field.options.len().to_primitive());
    Vec<cx::Element> items;
    for (Index option {}; option < count; ++option) {
        const bool selected = field.selected && *field.selected == option;
        auto       item     = mat::dropdown_menu_item({
            .label = field.options[usize(option)].clone(),
            .on_click =
                [open, dispatch, index, option, selected] {
                    if (open.set(false).is_ok() && ! selected)
                        dispatch({ .action = SetOption, .index = index, .option = option });
                },
            .selected = Some(bool(selected)),
            .position = { option, count },
        });
        items.push(rstd::move(item).key(cx::Key { Serial(option) }));
    }
    return mat::dropdown_menu_group({ .items = rstd::move(items) });
}

[[vui::compose]]
auto field_menu(AdminForm form, Index index, AdminDispatch dispatch, SettingsMenu menu)
    -> cx::Element {
    return mat::dropdown_menu({
        .expanded           = menu.enabled && menu.open.get(),
        .anchor             = menu.anchor,
        .on_dismiss_request = menu.dismiss(),
        .options            = { .presentation = cx::PopupPresentation::Overlay },
        .content =
            [form, index, dispatch, open = menu.open] {
                return choice_options(form, index, dispatch, open);
            },
    });
}

[[vui::compose]]
auto field_choice(AdminForm form, Index index, AdminDispatch dispatch, mat::ListItemArgs row,
                  Scalar width) -> cx::Element {
    const auto& field    = form->fields[usize(index)];
    const auto  menu     = remember_settings_menu(row.enabled && ! field.options.is_empty());
    const auto  show     = menu.show();
    auto        selected = choice_label(field);
    if (row.state_description.is_empty()) row.state_description = selected.clone();
    row.on_click = cx::action_if(menu.enabled, show);
    row.trailing =
        [selected = rstd::move(selected), menu, show, width](const mat::ListItemScope& scope) {
            return choice_trigger(
                scope.headline(), selected.clone(), menu.anchor, show, menu.enabled, width);
        };
    return cx::fragment(
        { mat::list_item(rstd::move(row)), field_menu(form, index, dispatch, menu) });
}

struct FieldStyle {
    mat::ListItemColors colors;
    Scalar              control_width;
    Color               error_color;
};

[[vui::compose]]
auto settings_field(AdminForm form, Index index, AdminDispatch dispatch, bool enabled,
                    mat::ListItemSegment segment, const FieldStyle& style) -> cx::Element {
    const auto& [colors, control_width, error_color] = style;
    const auto& field                                = form->fields[usize(index)];
    enabled                                          = enabled && field.enabled;
    const auto headline                              = [](const mat::ListItemScope& scope) {
        return field_caption(scope.headline(), scope, 2);
    };
    if (field.kind == ProviderSettingKind::Boolean) {
        mat::OptionalListItemSlot supporting;
        if (! field.description.is_empty())
            supporting = [form, index](const mat::ListItemScope& scope) {
                return field_caption(form->fields[usize(index)].description.as_str(), scope);
            };
        return mat::toggleable_list_item({
            .headline          = String::make(field_label(field)),
            .state_description = String::make(field.error.as_str()),
            .checked           = field.checked,
            .on_change =
                [dispatch, index](bool checked) {
                    dispatch({ .action = SetBoolean, .index = index, .checked = checked });
                },
            .enabled = enabled,
            .segment = segment,
            .colors  = Some(mat::ListItemColors(colors)),
            .trailing =
                [checked = field.checked, enabled] {
                    return mat::switch_control({ .checked = checked, .enabled = enabled });
                },
            .supporting_content = rstd::move(supporting),
            .footer             = field_footer(form, index, error_color),
            .content            = headline,
        });
    }
    mat::ListItemArgs row {
        .headline          = String::make(field_label(field)),
        .state_description = String::make(field.error.as_str()),
        .enabled           = enabled,
        .segment           = segment,
        .colors            = Some(mat::ListItemColors(colors)),
        .footer            = field_footer(form, index, error_color),
        .content           = headline,
    };
    if (field.kind == ProviderSettingKind::Choice)
        return field_choice(form, index, dispatch, rstd::move(row), control_width);

    if (field.text) {
        const auto focus = *cx::require(cx::remember_focus_requester().get());
        row.on_click     = [focus] {
            (void)focus.request_focus();
        };
        row.trailing = [model    = field.text->clone(),
                        is_error = ! field.error.is_empty(),
                        focus,
                        enabled,
                        control_width](const mat::ListItemScope& scope) {
            return mat::text_field({
                                       .model           = model.clone(),
                                       .semantic_label  = String::make(scope.headline()),
                                       .enabled         = enabled,
                                       .is_error        = is_error,
                                       .focus_requester = Some(cx::FocusRequester(focus)),
                                   })
                .modifier(cx::Modifier {}.width(control_width));
        };
    }
    return mat::list_item(rstd::move(row));
}

[[vui::compose]]
auto provider_form_heading(AdminForm form, Scalar width, Color color) -> cx::Element {
    const auto side = min(Scalar(42), width / 2);
    const auto gap  = min(Scalar(8), width / 8);
    auto       name = mat::text({ .value     = provider_type_label(form->type.as_str()),
                                  .role      = mat::TypographyRole::TitleLarge,
                                  .color     = Some(color),
                                  .max_lines = Some(Index(2)),
                                  .overflow  = Some(TextOverflow::Ellipsis),
                                  .wrap      = Some(TextWrap::WordOrCharacter) })
                          .max_width(width - side - gap);
    return cx::row({ .gap = gap, .vertical = Some(Alignment::Center), .hit_self = false },
                   { provider_logo(form->icon, side, color), rstd::move(name) })
        .align_x(Alignment::Center);
}

[[vui::compose]]
auto provider_section_title(ref<str> title, Scalar width, const mat::Theme& theme) -> cx::Element {
    const auto inset = min(Scalar(12), width / 4);
    return mat::text({ .value    = String::make(title),
                       .role     = mat::TypographyRole::TitleMedium,
                       .color    = Some(Color(theme.colors.primary)),
                       .modifier = cx::Modifier {}.padding(Insets { inset, 0, inset, 0 }) })
        .max_width(width);
}

[[vui::compose]]
auto provider_sections(AdminForm form, AdminDispatch dispatch, bool enabled, Scalar width,
                       const mat::Theme& theme) -> Vec<cx::Element> {
    Vec<cx::Element> rows;
    const FieldStyle style { settings_item_colors(theme),
                             min(Scalar(190), width / 2),
                             theme.colors.error };
    for (Index first {}, count = Index(form->fields.len().to_primitive()); first < count;) {
        const auto& first_field = form->fields[usize(first)];
        const auto  name        = first_field.group.as_str();
        auto        end         = first + 1;
        while (end < count && form->fields[usize(end)].group.as_str() == name) ++end;
        Vec<cx::Element> fields;
        for (auto i = first; i < end; ++i) {
            const auto key   = cx::Key { form->fields[usize(i)].key.as_str() };
            auto       group = cx::group(key);
            fields.push(settings_field(form,
                                       i,
                                       dispatch,
                                       enabled,
                                       mat::list_item_segment(i - first, end - first),
                                       style)
                            .key(key));
        }
        auto section = cx::column({ .gap = mat::list_item_segment_gap() }, rstd::move(fields));
        if (! name.is_empty()) {
            auto label = mat::text({ .value    = String::make(name),
                                     .role     = mat::TypographyRole::TitleMedium,
                                     .color    = Some(Color(theme.colors.primary)),
                                     .modifier = cx::Modifier {}.padding(Insets { 12, 0, 0, 0 }),
                                     .wrap     = Some(TextWrap::WordOrCharacter) })
                             .max_width(width);
            section    = cx::column({ .gap = 8 }, { rstd::move(label), rstd::move(section) });
        }
        rows.push(rstd::move(section).key(cx::Key { first_field.key.as_str() }));
        first = end;
    }

    return rows;
}

[[vui::compose]]
auto music_folders(AdminForm form, AdminDispatch dispatch, bool enabled, Scalar width,
                   const mat::Theme& theme) -> cx::Element {
    Vec<cx::Element> rows;
    rows.push(provider_section_title(l10n::provider::music_folders().as_str(), width, theme));
    rows.push(admin_text(l10n::provider::music_folders_help().as_str(), theme));
    for (Index i {}; usize(i) < form->folders.len(); ++i) {
        const auto& folder = form->folders[usize(i)];
        const auto  key    = cx::Key { folder.id };
        auto        group  = cx::group(key);
        rows.push(admin_input({
                                  .model     = folder.path.clone(),
                                  .label     = l10n::provider::folder_path(),
                                  .enabled   = enabled,
                                  .max_lines = 3,
                                  .trailing =
                                      [dispatch, i](const mat::TextFieldContentScope& scope) {
                                          return admin_icon_button(
                                              l10n::provider::remove_folder(),
                                              icons::remove(),
                                              admin_click(dispatch,
                                                          { .action = RemoveFolder, .index = i }),
                                              scope.enabled);
                                      },
                              })
                      .key(key));
    }
#if defined(__linux__) && ! defined(__ANDROID__)
    const auto title = rstd::rc::make_rc<String>(l10n::provider::choose_folders()).to_const();
    rows.push(mat::button({
                              .label    = title->clone(),
                              .on_click = admin_click(dispatch,
                                                      { .action = ChooseFolders, .label = title }),
                              .enabled  = enabled,
                              .variant  = mat::ButtonVariant::FilledTonal,
                          })
                  .align_x(Alignment::Stretch));
#endif
    rows.push(admin_button(l10n::provider::add_folder_path(),
                           dispatch,
                           AddFolder,
                           mat::ButtonVariant::Outlined,
                           enabled)
                  .align_x(Alignment::Stretch));
    return cx::column({ .modifier = cx::Modifier {}.width(width), .gap = 8 }, rstd::move(rows));
}

[[vui::compose]]
auto provider_form(AdminForm form, bool editing, bool busy, AdminDispatch dispatch, Scalar width,
                   const mat::Theme& theme, ref<str> error = ""_str) -> cx::Element {
    const bool qr          = form->auth && *form->auth == ProviderAuthMethod::Qr;
    const bool credentials = form->auth && ! qr;
    const bool enabled     = ! busy && (! editing || form->settings_ready);
    const bool name_enabled =
        ! busy || (! editing && qr && form->qr.phase == ProviderQrPhase::Loading);
    const bool password = credentials && form->password;

    Vec<cx::Element> rows;
    if (! form->type.is_empty() && width > 0)
        rows.push(provider_form_heading(form, width, theme.colors.on_surface));
    if (form->name) {
        if (editing)
            rows.push(
                provider_section_title(l10n::provider::basic_information().as_str(), width, theme));
        rows.push(admin_input({ .model   = form->name->clone(),
                                .label   = l10n::provider::provider_name(),
                                .enabled = name_enabled }));
    }
    if (form->auth || ! form->methods.is_empty()) {
        const auto title = l10n::provider::authentication();
        rows.push(editing ? provider_section_title(title.as_str(), width, theme)
                          : admin_text(title.as_str(), theme, mat::TypographyRole::TitleSmall));
        if (form->methods.len() > usize(1))
            rows.push(editing ? edit_auth_selector(form, dispatch, enabled, width)
                              : auth_selector(form, dispatch, enabled, width, theme));
    }
    if (form->type == qcm::protocol::local_provider_type)
        rows.push(music_folders(form, dispatch, enabled, width, theme));
    else if (form->server)
        rows.push(admin_input({ .model   = form->server->clone(),
                                .label   = l10n::provider::server_url(),
                                .enabled = ! busy }));
    if (qr) rows.push(qr_auth(form, dispatch, enabled, editing, width, theme));
    if (credentials && form->identity)
        rows.push(admin_input({ .model   = form->identity->clone(),
                                .label   = auth_label(*form->auth),
                                .enabled = enabled }));
    if (password)
        rows.push(admin_input({ .model   = form->password->clone(),
                                .label   = l10n::provider::password(),
                                .enabled = enabled,
                                .input   = { .secure = true } }));

    auto sections = provider_sections(form, dispatch, enabled, width, theme);
    for (auto& section : sections) rows.push(rstd::move(section));

    if (! error.is_empty())
        rows.push(admin_text(error, theme, mat::TypographyRole::BodyMedium, true));
    if (! editing && (! qr || form->qr.phase == ProviderQrPhase::Authenticated)) {
        rows.push(
            admin_button(credentials ? l10n::provider::connect() : l10n::provider::add_provider(),
                         dispatch,
                         Save,
                         mat::ButtonVariant::Filled,
                         enabled)
                .align_x(Alignment::Stretch));
    }
    return cx::column({ .modifier = cx::Modifier {}.width(width), .gap = 12 }, rstd::move(rows))
        .align_x(Alignment::Center);
}

auto provider_admin_actions(const ProviderAdminSnapshot& snapshot, AdminDispatch dispatch)
    -> mat::OptionalButtonSlot {
    const auto busy = snapshot.busy;
    if (snapshot.route == ProviderAdminRoute::Manage) {
        return [dispatch, busy](const mat::ButtonContentScope&) {
            return admin_icon_button(l10n::provider::add_provider(),
                                     icons::add(),
                                     admin_click(dispatch, { Add }),
                                     ! busy);
        };
    }
    if (snapshot.route == ProviderAdminRoute::Edit && snapshot.form) {
        const bool ready = snapshot.form->settings_ready;
        return [dispatch, busy, ready](const mat::ButtonContentScope&) {
            return cx::row({ admin_icon_button(l10n::provider::reset_changes(),
                                               icons::restart_alt(),
                                               admin_click(dispatch, { Reset }),
                                               ! busy),
                             admin_icon_button(l10n::provider::save(),
                                               icons::save(),
                                               admin_click(dispatch, { Save }),
                                               ! busy && ready) });
        };
    }
    return {};
}
[[vui::compose]]
auto provider_admin_body(Rc<const ProviderAdminSnapshot> snapshot, ProviderStatusSnapshot providers,
                         Size viewport, AdminDispatch dispatch) -> cx::Element {
    const auto       route = snapshot->route;
    const auto       width = settings_body_width(viewport);
    const auto       theme = mat::current_theme();
    Vec<cx::Element> rows;
    if (route != ProviderAdminRoute::Add && ! snapshot->error.is_empty())
        rows.push(admin_text(
            issue_label(snapshot->error).as_str(), theme, mat::TypographyRole::BodyMedium, true));

    switch (route) {
    case ProviderAdminRoute::Closed:
    case ProviderAdminRoute::Main: break;
    case ProviderAdminRoute::Manage:
        rows.push(provider_rows(providers, snapshot->kinds, dispatch, snapshot->busy, theme));
        break;
    case ProviderAdminRoute::Add: rows.push(kind_rows(snapshot, dispatch, theme)); break;
    case ProviderAdminRoute::Setup:
    case ProviderAdminRoute::Edit:
        if (snapshot->form)
            rows.push(provider_form(snapshot->form,
                                    route == ProviderAdminRoute::Edit,
                                    snapshot->busy,
                                    dispatch,
                                    width,
                                    theme));
        break;
    }

    const bool retry_settings =
        route == ProviderAdminRoute::Edit &&
        (! snapshot->error.is_empty() || ! snapshot->form || ! snapshot->form->settings_ready);
    if (! snapshot->busy && retry_settings)
        rows.push(admin_button(l10n::provider::reload_settings(),
                               dispatch,
                               Reload,
                               mat::ButtonVariant::Outlined,
                               true));
    auto layers = cx::elements(
        { cx::column({ .modifier = cx::Modifier {}.width(width), .gap = 12 }, rstd::move(rows)) });
    if (snapshot->busy && width > 0 && viewport.height >= 4) {
        layers.push(mat::linear_progress_indicator(
            { .extent = Some(Scalar(width)), .label = l10n::provider::request_in_progress() }));
    }
    return cx::stack({ .hit_self = false }, rstd::move(layers));
}

struct [[pmacro::derive("rstd::PartialEq")]] WelcomeContentLayout {
    Scalar width, body_height, scroll_height;
    bool   titled;

    static constexpr Scalar title_gap = 24;

    auto rows_index() const -> usize { return usize(titled ? 1 : 0); }

    auto rows_top(Scalar title_height, Scalar rows_height) const -> Scalar {
        const auto top = titled ? title_height + 2 * title_gap : Scalar(0);
        return max(top, min((body_height - rows_height) / 2, scroll_height - rows_height));
    }

    auto measure(LayoutMeasureContext& context, LayoutConstraints) -> Result<Size, UiError> {
        const LayoutConstraints limits { Some(width), None(), width };
        Scalar                  title_height {};
        if (titled) {
            auto title = context.measure_child(usize(), limits);
            if (title.is_err()) return Err(title.unwrap_err());
            title_height = title->height;
        }
        auto rows = context.measure_child(rows_index(), limits);
        if (rows.is_err()) return Err(rows.unwrap_err());
        return Ok(Size { width, rows_top(title_height, rows->height) + rows->height });
    }

    auto arrange(LayoutArrangeContext& context, Size size) -> Result<empty, UiError> {
        auto rows = context.desired_child(rows_index());
        if (rows.is_err()) return Err(rows.unwrap_err());
        Scalar top = rows_top(0, rows->height);
        if (titled) {
            auto title = context.desired_child(usize());
            if (title.is_err()) return Err(title.unwrap_err());
            top         = rows_top(title->height, rows->height);
            auto placed = context.arrange_child(
                usize(), { 0, top - title_gap - title->height, size.width, title->height });
            if (placed.is_err()) return placed;
        }
        return context.arrange_child(rows_index(), { 0, top, size.width, rows->height });
    }

    auto prepare(cx::PrepareContext& context, Option<UiId> previous, NodeStyle style)
        -> cx::ComposeResult<UiNodeRef> {
        return Ok(context.layout_adapter(previous, style, *this));
    }
};

struct WelcomeState {
    bool    setup, loading;
    cx::Key source;
};

auto welcome_state(const Rc<const ProviderAdminSnapshot>& snapshot) -> WelcomeState {
    const bool active = snapshot && snapshot->onboarding;
    const bool setup  = active && snapshot->route == ProviderAdminRoute::Setup;
    const bool loading =
        ! active ||
        (snapshot->error.is_empty() &&
         (setup ? ! snapshot->form
                : snapshot->busy && (! snapshot->kinds || snapshot->kinds->is_empty())));
    return { setup, loading, cx::Key { setup ? "welcome-setup"_str : "welcome-types"_str } };
}

[[vui::compose]]
auto welcome_bar(const Rc<const ProviderAdminSnapshot>& snapshot, AdminDispatch dispatch)
    -> cx::Element {
    const bool can_back =
        snapshot->can_navigate && snapshot->path && snapshot->path->len() > usize(1);
    return mat::top_app_bar({
        .title   = admin_title(ProviderAdminRoute::Setup),
        .options = { .container_color = Some(Color(mat::current_theme().colors.surface)) },
        .navigation =
            [dispatch, can_back] {
                return admin_icon_button(l10n::provider::back(),
                                         icons::arrow_back(),
                                         admin_click(dispatch, { Back }),
                                         can_back);
            },
    });
}

[[vui::compose]]
auto welcome_content(const Rc<const ProviderAdminSnapshot>& snapshot, AdminDispatch dispatch,
                     WelcomeContentLayout layout, bool setup) -> cx::Element {
    const auto       theme = mat::current_theme();
    const auto       width = layout.width;
    Vec<cx::Element> rows;
    if (setup) {
        if (snapshot->form)
            rows.push(provider_form(snapshot->form,
                                    false,
                                    snapshot->busy,
                                    dispatch,
                                    width,
                                    theme,
                                    issue_label(snapshot->error).as_str()));
        else
            rows.push(admin_text(issue_label(snapshot->error).as_str(),
                                 theme,
                                 mat::TypographyRole::BodyMedium,
                                 true));
    } else {
        rows.push(admin_text(admin_title(ProviderAdminRoute::Add).as_str(),
                             theme,
                             mat::TypographyRole::TitleLarge,
                             false,
                             true));
        rows.push(kind_rows(snapshot, dispatch, theme));
    }
    auto content =
        cx::element(layout,
                    { .style = { .layout = { .width = Some(Scalar(width)) }, .hit_self = false } },
                    rstd::move(rows));
    auto       body   = cx::scroll_view(rstd::move(content), { .motion = { .enabled = true } });
    const auto bounds = cx::Modifier {}.size(width, layout.scroll_height);
    if (setup) {
        const auto scroll = cx::node();
        return page_scrollbar(rstd::move(body).reference(scroll), scroll, bounds)
            .align_x(Alignment::Center);
    }
    return rstd::move(body).modifier(bounds).align_x(Alignment::Center);
}

[[vui::compose]]
auto welcome_body(const Rc<const ProviderAdminSnapshot>& snapshot, AdminDispatch dispatch,
                  WelcomeContentLayout layout, Scalar viewport_width, const WelcomeState& state)
    -> cx::Element {
    return cx::stack(
        { .modifier = cx::Modifier {}.size(viewport_width, layout.body_height), .hit_self = false },
        [&](cx::StackScope& panel) {
            if (state.loading) {
                panel.add(cx::stack({ .modifier = panel.align(Alignment::Center, Alignment::Center),
                                      .hit_self = false },
                                    { mat::circular_progress_indicator(
                                        { .extent = Some(Scalar(32)),
                                          .label  = l10n::provider::loading_providers() }) }));
            } else if (layout.scroll_height > 0) {
                auto group = cx::group(state.source);
                panel.add(welcome_content(snapshot, dispatch, layout, state.setup));
                if (snapshot->busy && layout.body_height >= 4)
                    panel.add(mat::linear_progress_indicator(
                        { .extent = Some(Scalar(viewport_width)),
                          .label  = l10n::provider::request_in_progress() }));
            }
        });
}
} // namespace

[[vui::compose]]
auto provider_admin_page(Rc<const ProviderAdminSnapshot> snapshot, ProviderStatusSnapshot providers,
                         AdminDispatch dispatch) -> SettingsPanelPage {
    return { admin_title(snapshot->route),
             [snapshot, providers, dispatch](vui::Size viewport) {
                 return provider_admin_body(snapshot, providers, viewport, dispatch);
             },
             provider_admin_actions(*snapshot, dispatch) };
}

auto provider_welcome_page(Rc<const ProviderAdminSnapshot> snapshot, vui::Size viewport,
                           cx::Action<void(ProviderAdminCommand)> dispatch,
                           mat::ClickAction                       open_settings) -> cx::Element {
    if (viewport.width <= 0 || viewport.height <= 0) return {};

    const auto       theme  = mat::current_theme();
    const auto       state  = welcome_state(snapshot);
    constexpr Scalar margin = 4;
    constexpr Scalar footer = 48 + 2 * margin;
    const auto       bar    = state.setup ? mat::top_app_bar_collapsed_height() : Scalar(0);
    const auto       height = max(Scalar(0), viewport.height - bar);
    const auto       inset  = min(Scalar(16), viewport.width / 8);
    const auto width = min(state.setup ? Scalar(300) : Scalar(400), viewport.width - 2 * inset);
    const WelcomeContentLayout layout {
        width, height, max(Scalar(0), height - footer), ! state.setup
    };
    Vec<cx::Element> page;
    if (state.setup) page.push(welcome_bar(snapshot, dispatch));
    page.push(welcome_body(snapshot, dispatch, layout, viewport.width, state));

    auto current = cx::column({ .modifier = cx::Modifier {}.size(viewport), .hit_self = false },
                              rstd::move(page))
                       .key(state.source);
    auto pages   = cx::animated_content(state.source,
                                        [content = rstd::move(current)] {
                                          return content;
                                        },
                                        { .transition = Some(page_replacement_motion()) })
                       .key(cx::Key { "welcome-page-change"_str });
    return cx::stack(
        { .modifier = cx::Modifier {}.size(viewport).background(theme.colors.surface) },
        [&](cx::StackScope& panel) {
            panel.add(rstd::move(pages));
            panel.add(cx::stack(
                { .modifier = panel.align(Alignment::Start, Alignment::End).padding(margin),
                  .hit_self = false },
                { admin_icon_button(
                    settings_title(SettingsRoute::Main), icons::settings(), open_settings) }));
        });
}

} // namespace qcm::vui_ui
