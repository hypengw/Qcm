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
    using Issue        = ProviderAdminIssueKind;
    const auto detail = issue.detail.as_str();
    switch (issue.kind) {
    case Issue::None: return {};
    case Issue::ServerChanged: return l10n::provider::server_url_changed();
    case Issue::MissingName: return l10n::provider::enter_provider_name();
    case Issue::MissingServer: return l10n::provider::enter_server_url();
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

auto admin_text(ref<str> text, const mat::Theme& theme,
                mat::TypographyRole role = mat::TypographyRole::BodyMedium, bool error = false,
                bool centered = false) -> cx::Element {
    auto format = theme.typography.get(role).format();
    format.wrap = TextWrap::WordOrCharacter;
    if (centered) format.alignment = TextAlignment::Center;
    auto color = error                                     ? theme.colors.error
                 : role == mat::TypographyRole::BodyMedium ? theme.colors.on_surface_variant
                                                           : theme.colors.on_surface;
    return cx::with_semantics(cx::text(text)
                                  .format(format)
                                  .color(color)
                                  .align_x(Alignment::Stretch)
                                  .hit_test_visible(false),
                              { .role = SemanticsRole::Text, .label = String::make(text) });
}

auto row_icon(mat::VectorIcon icon) -> mat::ListItemSlot {
    return mat::ListItemSlot { [icon](const mat::ListItemScope& scope) {
        return mat::symbol(icon, scope.icon_size, scope.color).unwrap();
    } };
}

[[vui::compose]]
auto admin_icon_button(String label, mat::VectorIcon icon, mat::ClickAction click,
                       bool enabled = true) -> cx::Element {
    auto button = mat::icon_button({
        .label    = label.clone(),
        .on_click = click,
        .enabled  = enabled,
        .content  = mat::button_icon_slot(icon),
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
auto settings_main(cx::Action<void(SettingsRoute)> open_category, cx::OptionalAction<void()> manage,
                   bool backend_available) -> cx::Element {
    const auto colors = settings_item_colors(mat::current_theme());
    Vec<cx::Element> rows;
    if (manage) {
        rows.push(mat::list_item({
            .headline = settings_title(SettingsRoute::ProviderManage),
            .on_click = *manage,
            .segment  = mat::ListItemSegment::Single,
            .colors   = Some(mat::ListItemColors(colors)),
            .leading  = row_icon(icons::hard_drive()),
        }));
        rows.push(mat::list_item_divider());
    }
    constexpr Index count = sizeof(settings_categories) / sizeof(settings_categories[0]);
    constexpr mat::VectorIcon (*symbols[count])() { &icons::palette, &icons::title,
                                                    &icons::media_output, &icons::queue_music,
                                                    &icons::router, &icons::speed, &icons::storage };
    for (Index i {}; i < count; ++i) {
        const auto route   = settings_categories[i];
        const bool enabled = backend_available || route == SettingsRoute::Language ||
                             route == SettingsRoute::Theme ||
                             route == SettingsRoute::Performance;
        rows.push(mat::list_item({
                                     .headline = settings_title(route),
                                     .on_click =
                                         [open_category, route] {
                                             open_category(route);
                                         },
                                     .enabled = enabled,
                                     .segment = mat::list_item_segment(i, count),
                                     .colors  = Some(mat::ListItemColors(colors)),
                                     .leading = row_icon(symbols[i]()),
                                 })
                      .key(cx::Key { Serial(route) }));
    }
    return cx::column(rstd::move(rows)).gap(mat::list_item_segment_gap());
}

[[vui::compose]]
auto provider_rows(ProviderStatusSnapshot providers, ProviderKinds kinds, AdminDispatch dispatch,
                   bool busy, const mat::Theme& theme) -> cx::Element {
    if (! providers || providers->is_empty()) {
        if (busy) return {};
        return admin_text(l10n::provider::no_providers().as_str(), theme);
    }

    Vec<cx::Element> rows;
    const auto       count = Index(providers->len().to_primitive());
    const auto       colors = settings_item_colors(theme);
    for (Index i {}; i < count; ++i) {
        const auto& provider = (*providers)[usize(i)];
        const auto  id       = provider.id;
        const auto  key      = cx::Key { Serial(id.to_primitive()) };
        auto        group    = cx::group(key);
        rows.push(mat::list_item(
                      {
                          .headline   = provider.name.clone(),
                          .supporting = provider.type.clone(),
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
    return cx::column(rstd::move(rows)).gap(mat::list_item_segment_gap());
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
        const auto       count = Index(kinds->len().to_primitive());
        const auto       colors = settings_item_colors(theme);
        for (Index i {}; i < count; ++i) {
            types.push(
                mat::list_item(
                    {
                        .headline = (*kinds)[usize(i)].name.clone(),
                        .on_click = admin_click(dispatch, { .action = BeginAdd, .index = i }),
                        .enabled  = ! snapshot->busy,
                        .segment  = mat::list_item_segment(i, count),
                        .colors   = Some(mat::ListItemColors(colors)),
                        .leading =
                            [kinds, i](const mat::ListItemScope& scope) {
                                return provider_logo((*kinds)[usize(i)].icon, 24, scope.color);
                            },
                        .trailing = row_icon(icons::chevron_right()),
                    })
                    .key(cx::Key { Serial(i) }));
        }
        rows.push(cx::column(rstd::move(types)).gap(mat::list_item_segment_gap()));
    } else if (! snapshot->busy && ! error) {
        rows.push(admin_text(l10n::provider::no_provider_types().as_str(), theme));
    }

    if (error && ! snapshot->busy)
        rows.push(admin_button(
            l10n::provider::retry(), dispatch, Reload, mat::ButtonVariant::Outlined, true));
    return cx::column(rstd::move(rows)).gap(12);
}

[[vui::compose]]
auto admin_input(mat::TextFieldArgs args) -> cx::Element {
    return mat::text_field(rstd::move(args))
        .style(NodeStyleBuilder {}.horizontal(Alignment::Stretch).build());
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
        return mat::single_choice_segmented_button_row({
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
        });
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
    return cx::column(rstd::move(rows)).gap(mat::list_item_segment_gap());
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
               cx::row(rstd::move(chips)).gap(8),
               { .axes = { .horizontal = true, .vertical = false }, .motion = { .enabled = true } })
        .layout(LayoutStyle { .width = Some(width), .height = Some<Scalar>(36) });
}

[[vui::compose]]
auto qr_panel(AdminForm owner, Scalar width, const mat::Theme& theme) -> cx::Element {
    if (width <= 0) return {};
    const auto& qr = owner->qr;

    const auto padding = min(Scalar(12), width / 4);
    const auto side    = min(Scalar(200), width - 2 * padding);
    const auto extent  = side + 2 * padding;

    auto tile = qr.phase == ProviderQrPhase::Loading
                    ? mat::circular_progress_indicator(
                          { .extent = Some(min(Scalar(32), side)),
                            .color  = Some(Color(theme.colors.on_primary_fixed_variant)),
                            .label  = l10n::provider::loading_qr_code() })
                          .style(NodeStyleBuilder {}
                                     .horizontal(Alignment::Center)
                                     .vertical(Alignment::Center)
                                     .build())
                    : provider_qr_code(qr.url.as_str(), side);
    auto panel =
        cx::Stack { rstd::move(tile) }.width(extent).height(extent).padding(padding).hit_self(
            false);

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
        .style(NodeStyleBuilder {}.horizontal(Alignment::Center).hit_self(false).build());
}

[[vui::compose]]
auto qr_auth(AdminForm owner, AdminDispatch dispatch, bool enabled, bool editing, Scalar width,
             const mat::Theme& theme) -> cx::Element {
    const auto& qr = owner->qr;
    Vec<cx::Element> rows;

    switch (qr.phase) {
    case ProviderQrPhase::Idle: {
        auto button = admin_button(l10n::provider::sign_in_with_qr(),
                                   dispatch,
                                   StartQr,
                                   mat::ButtonVariant::Outlined,
                                   enabled);
        if (editing)
            button = rstd::move(button).style(NodeStyleBuilder {}.horizontal(Alignment::Center).build());
        rows.push(rstd::move(button));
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
                              .style(NodeStyleBuilder {}
                                         .width(icon_side)
                                         .height(icon_side)
                                         .horizontal(Alignment::Center)
                                         .vertical(Alignment::Center)
                                         .build());
        rows.push(cx::Stack { avatar_art(qr.avatar_url.clone(), side, rstd::move(icon)) }.style(
            NodeStyleBuilder {}
                .width(side)
                .height(side)
                .horizontal(Alignment::Center)
                .radius(side / 2)
                .background(theme.colors.surface_container_highest)
                .hit_test_visible(false)
                .build()));
        if (! qr.name.is_empty())
            rows.push(
                admin_text(qr.name.as_str(), theme, mat::TypographyRole::TitleSmall, false, true));
        const auto message = ! qr.remote_message.is_empty() ? qr.remote_message.clone()
                             : qr.phase == ProviderQrPhase::Confirm ? l10n::provider::confirm_on_phone()
                                                                   : l10n::provider::signed_in();
        rows.push(admin_text(message.as_str(), theme, mat::TypographyRole::BodyMedium, false, true));
        break;
    }
    }
    auto column = cx::column(rstd::move(rows));
    return editing ? rstd::move(column).width(width).gap(12) : rstd::move(column).gap(8);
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
        return cx::column(rstd::move(lines)).gap(4);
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
                        .trailing = mat::button_icon_slot(icons::expand_more()),
                        .content =
                            [label = selected.clone()](const mat::ButtonContentScope& scope) {
                                auto format      = scope.text_style.view();
                                format.max_lines = 1;
                                format.overflow  = TextOverflow::Ellipsis;
                                return cx::text(label.as_str()).format(format).color(scope.color);
                            },
                    })
            .reference(anchor)
            .style(NodeStyleBuilder {}.width(width).build());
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
    auto selected = choice_label(field);
    if (row.state_description.is_empty()) row.state_description = selected.clone();
    row.on_click = cx::action_if(menu.enabled, show);
    row.trailing =
        [selected = rstd::move(selected), menu, show, width](const mat::ListItemScope& scope) {
            return choice_trigger(
                scope.headline(), selected.clone(), menu.anchor, show, menu.enabled, width);
        };
    return cx::Column { mat::list_item(rstd::move(row)), field_menu(form, index, dispatch, menu) };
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
    const auto& field = form->fields[usize(index)];
    enabled             = enabled && field.enabled;
    const auto headline = [](const mat::ListItemScope& scope) {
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
                .style(NodeStyleBuilder {}.width(control_width).build());
        };
    }
    return mat::list_item(rstd::move(row));
}

auto provider_form_heading(const ProviderAdminFormView& form, Scalar width, const mat::Theme& theme)
    -> cx::Element {
    const auto side   = min(Scalar(42), width / 2);
    const auto gap    = min(Scalar(8), width / 8);
    auto       format = theme.typography.get(mat::TypographyRole::TitleLarge).format();
    format.wrap       = TextWrap::WordOrCharacter;
    format.max_lines  = 2;
    format.overflow   = TextOverflow::Ellipsis;
    auto name = cx::with_semantics(cx::text(form.type.as_str())
                                       .format(format)
                                       .color(theme.colors.on_surface)
                                       .max_width(width - side - gap)
                                       .align_y(Alignment::Center)
                                       .hit_test_visible(false),
                                   { .role = SemanticsRole::Text, .label = form.type.clone() });
    return cx::Row { provider_logo(form.icon, side, theme.colors.on_surface), rstd::move(name) }
        .gap(gap)
        .align_x(Alignment::Center)
        .hit_self(false);
}

auto provider_section_title(ref<str> title, Scalar width, const mat::Theme& theme) -> cx::Element {
    const auto inset = min(Scalar(12), width / 4);
    return cx::with_semantics(cx::text(title)
                                  .format(theme.typography.get(mat::TypographyRole::TitleMedium).format())
                                  .color(theme.colors.primary)
                                  .style(NodeStyleBuilder {}
                                             .max_width(width - 2 * inset)
                                             .transform({ .tx = inset })
                                             .hit_test_visible(false)
                                             .build()),
                              { .role = SemanticsRole::Text, .label = String::make(title) });
}

[[vui::compose]]
auto provider_sections(AdminForm form, AdminDispatch dispatch, bool enabled, Scalar width,
                       const mat::Theme& theme) -> Vec<cx::Element> {
    Vec<cx::Element> rows;
    const FieldStyle style {
        settings_item_colors(theme), min(Scalar(190), width / 2), theme.colors.error
    };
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
        auto section = cx::column(rstd::move(fields)).gap(mat::list_item_segment_gap());
        if (! name.is_empty()) {
            auto format      = theme.typography.get(mat::TypographyRole::TitleMedium).format();
            format.wrap      = TextWrap::WordOrCharacter;
            const auto label = cx::text(name)
                                   .format(format)
                                   .color(theme.colors.primary)
                                   .style(NodeStyleBuilder {}
                                              .max_width(max(Scalar(0), width - 12))
                                              .transform({ .tx = 12 })
                                              .hit_test_visible(false)
                                              .build());
            section          = cx::Column { label, rstd::move(section) }.gap(8);
        }
        rows.push(rstd::move(section).key(cx::Key { first_field.key.as_str() }));
        first = end;
    }

    return rows;
}

[[vui::compose]]
auto provider_form(AdminForm form, bool editing, bool busy, AdminDispatch dispatch, Scalar width,
                   const mat::Theme& theme, ref<str> error = ""_str) -> cx::Element {
    const bool qr          = form->auth && *form->auth == ProviderAuthMethod::Qr;
    const bool credentials = form->auth && ! qr;
    const bool enabled     = ! busy && (! editing || form->settings_ready);
    const bool name_enabled =
        ! busy || (! editing && qr && form->qr.phase == ProviderQrPhase::Loading);
    const bool password         = credentials && form->password;

    Vec<cx::Element> rows;
    if (! form->type.is_empty() && width > 0) rows.push(provider_form_heading(*form, width, theme));
    if (form->name) {
        if (editing)
            rows.push(provider_section_title(l10n::provider::basic_information().as_str(), width, theme));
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
    if (form->server)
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
                .style(NodeStyleBuilder {}.horizontal(Alignment::Stretch).build()));
    }
    auto column = cx::column(rstd::move(rows));
    return editing ? rstd::move(column).width(width).gap(12).align_x(Alignment::Center)
                   : rstd::move(column).gap(12);
}

auto provider_admin_actions(const ProviderAdminSnapshot& snapshot, AdminDispatch dispatch)
    -> mat::OptionalButtonSlot {
    const auto busy = snapshot.busy;
    if (snapshot.route == ProviderAdminRoute::Manage) {
        return
            [dispatch, busy](const mat::ButtonContentScope&) {
                return admin_icon_button(l10n::provider::add_provider(),
                                         icons::add(),
                                         admin_click(dispatch, { Add }),
                                         ! busy);
            };
    }
    if (snapshot.route == ProviderAdminRoute::Edit && snapshot.form) {
        const bool ready = snapshot.form->settings_ready;
        return
            [dispatch, busy, ready](const mat::ButtonContentScope&) {
                return cx::Row { admin_icon_button(l10n::provider::reset_changes(),
                                                   icons::restart_alt(),
                                                   admin_click(dispatch, { Reset }),
                                                   ! busy),
                                 admin_icon_button(l10n::provider::save(),
                                                   icons::save(),
                                                   admin_click(dispatch, { Save }),
                                                   ! busy && ready) };
            };
    }
    return {};
}
[[vui::compose]]
auto provider_admin_body(Rc<const ProviderAdminSnapshot> snapshot, ProviderStatusSnapshot providers,
                         SettingsPanelViewport viewport, AdminDispatch dispatch,
                         cx::Action<void(SettingsRoute)> open_category) -> cx::Element {
    const auto       route      = snapshot->route;
    const auto       size       = viewport.size;
    const auto       inset      = min(Scalar(16), size.width / 8);
    const auto       width      = size.width - 2 * inset;
    const auto       theme      = mat::current_theme();
    const bool       fit_height = viewport.fit_height;
    Vec<cx::Element> rows;
    if (route != ProviderAdminRoute::Add && ! snapshot->error.is_empty())
        rows.push(admin_text(
            issue_label(snapshot->error).as_str(), theme, mat::TypographyRole::BodyMedium, true));

    switch (route) {
    case ProviderAdminRoute::Closed: break;
    case ProviderAdminRoute::Main:
        rows.push(settings_main(open_category, admin_click(dispatch, { Manage }), true));
        break;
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
                                    route == ProviderAdminRoute::Edit ? min(Scalar(600), width) : width,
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
    auto style = NodeStyleBuilder {}.width(size.width);
    if (fit_height)
        style.max_height(size.height);
    else
        style.height(size.height);
    auto layers = cx::elements(
        { cx::scroll_view(
              cx::column(rstd::move(rows)).width(size.width).padding(inset).gap(12),
              { .motion = { .enabled = true }, .viewport_layout = { .fit_height = fit_height } })
              .reference(viewport.scroll)
              .style(style.build()) });
    if (snapshot->busy && size.height >= 4) {
        layers.push(
            mat::linear_progress_indicator({ .extent = Some(Scalar(size.width)),
                                             .label  = l10n::provider::request_in_progress() }));
    }
    return cx::stack(rstd::move(layers)).hit_self(false);
}

struct WelcomeContentLayout {
    auto operator==(const WelcomeContentLayout&) const -> bool = default;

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
    return mat::top_app_bar(
        {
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
    auto content = cx::element(layout, rstd::move(rows)).width(width).hit_self(false);
    auto body    = cx::scroll_view(rstd::move(content), { .motion = { .enabled = true } })
                       .width(width)
                       .height(layout.scroll_height)
                       .align_x(Alignment::Center)
                       .align_y(Alignment::Start);
    if (setup) {
        const auto scroll = cx::node();
        body              = page_scrollbar(rstd::move(body).reference(scroll), scroll);
    }
    return body;
}

[[vui::compose]]
auto welcome_body(const Rc<const ProviderAdminSnapshot>& snapshot, AdminDispatch dispatch,
                  WelcomeContentLayout layout, Scalar viewport_width, const WelcomeState& state)
    -> cx::Element {
    Vec<cx::Element> layers;
    if (state.loading) {
        layers.push(cx::Stack {
            mat::circular_progress_indicator(
                { .extent = Some(Scalar(32)), .label = l10n::provider::loading_providers() }) }
                        .align_x(Alignment::Center)
                        .align_y(Alignment::Center)
                        .hit_self(false));
    } else if (layout.scroll_height > 0) {
        auto group = cx::group(state.source);
        layers.push(welcome_content(snapshot, dispatch, layout, state.setup));
        if (snapshot->busy && layout.body_height >= 4)
            layers.push(
                mat::linear_progress_indicator({ .extent = Some(Scalar(viewport_width)),
                                                 .label = l10n::provider::request_in_progress() }));
    }
    return cx::stack(rstd::move(layers))
        .width(viewport_width)
        .height(layout.body_height)
        .hit_self(false);
}
} // namespace

[[vui::compose]]
auto provider_admin_page(Rc<const ProviderAdminSnapshot> snapshot, ProviderStatusSnapshot providers,
                         AdminDispatch dispatch, cx::Action<void(SettingsRoute)> open_category)
    -> SettingsPanelPage {
    return { admin_title(snapshot->route),
             [snapshot, providers, dispatch, open_category](SettingsPanelViewport viewport) {
                 return provider_admin_body(snapshot, providers, viewport, dispatch, open_category);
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

    auto current = cx::column(rstd::move(page))
                       .key(state.source)
                       .width(viewport.width)
                       .height(viewport.height)
                       .hit_self(false);
    auto pages   = cx::animated_content(state.source,
                                        [content = rstd::move(current)] {
                                          return content;
                                        },
                                        { .transition = Some(page_replacement_motion()) })
                       .key(cx::Key { "welcome-page-change"_str });
    return cx::Stack { rstd::move(pages),
                       cx::Stack { admin_icon_button(settings_title(SettingsRoute::Main),
                                                     icons::settings(),
                                                     open_settings) }
                           .align_x(Alignment::Start)
                           .align_y(Alignment::End)
                           .padding(margin)
                           .hit_self(false) }
        .width(viewport.width)
        .height(viewport.height)
        .background(theme.colors.surface);
}

[[vui::compose]]
auto startup_settings_page(cx::Action<void(SettingsRoute)> open_category,
                           cx::OptionalAction<void()> manage, bool backend_available)
    -> SettingsPanelPage {
    return { settings_title(SettingsRoute::Main),
             [open_category, manage, backend_available](SettingsPanelViewport viewport) {
                 return settings_scroll(SettingsRoute::Main,
                                        settings_main(open_category, manage, backend_available),
                                        viewport.size,
                                        viewport.fit_height)
                     .reference(viewport.scroll);
             } };
}
} // namespace qcm::vui_ui
