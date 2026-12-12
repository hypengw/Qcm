export module qcm.vui_ui:settings;
import :l10n.settings;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx  = vui::compose;
namespace mat = vui::material3;

export namespace qcm::vui_ui
{
enum class SettingsRoute
{
    Main,
    ProviderManage,
    ProviderAdd,
    ProviderSetup,
    ProviderEdit,
    Theme,
    Language,
    Audio,
    Queue,
    Network,
    Performance,
    Storage
};

constexpr SettingsRoute settings_categories[] {
    SettingsRoute::Theme,   SettingsRoute::Language,    SettingsRoute::Audio,
    SettingsRoute::Queue,   SettingsRoute::Network,     SettingsRoute::Performance,
    SettingsRoute::Storage
};

constexpr auto is_settings_category(SettingsRoute route) -> bool {
    for (auto category : settings_categories)
        if (category == route) return true;
    return false;
}

constexpr vui::Scalar settings_inset       = 16;
constexpr vui::Scalar settings_max_width   = 600;
constexpr vui::Scalar settings_panel_width = 420;

constexpr auto settings_body_width(vui::Size viewport) -> vui::Scalar {
    using rstd::cmp::max;
    using rstd::cmp::min;
    return max(vui::Scalar(0), min(settings_max_width, viewport.width) - 2 * settings_inset);
}

auto settings_item_colors(const mat::Theme& theme) -> mat::ListItemColors {
    auto colors               = mat::list_item_colors(theme, true);
    colors.normal.container   = theme.colors.surface_container;
    colors.disabled.container = theme.colors.surface_container;
    return colors;
}

[[vui::compose]]
auto settings_title(SettingsRoute route) -> String {
    switch (route) {
    case SettingsRoute::Main: return l10n::settings::settings();
    case SettingsRoute::ProviderManage: return l10n::settings::provider_manage();
    case SettingsRoute::ProviderAdd: return l10n::settings::provider_add_title();
    case SettingsRoute::ProviderSetup: return l10n::settings::provider_setup_title();
    case SettingsRoute::ProviderEdit: return l10n::settings::provider_edit_title();
    case SettingsRoute::Theme: return l10n::settings::theme();
    case SettingsRoute::Language: return l10n::settings::language();
    case SettingsRoute::Audio: return l10n::settings::audio();
    case SettingsRoute::Queue: return l10n::settings::queue();
    case SettingsRoute::Network: return l10n::settings::network();
    case SettingsRoute::Performance: return l10n::settings::performance();
    case SettingsRoute::Storage: return l10n::settings::storage();
    }
    rstd::unreachable();
}

struct SettingsMenu {
    cx::NodeRef     anchor;
    cx::State<bool> open;
    bool            enabled;

    auto show() const -> mat::ClickAction {
        return [open = open] {
            (void)open.set(true);
        };
    }
    auto dismiss() const -> cx::Action<void(vui::PopupCloseReason)> {
        return [open = open](vui::PopupCloseReason) {
            (void)open.set(false);
        };
    }
};

[[vui::compose]]
auto remember_settings_menu(bool enabled = true) -> SettingsMenu {
    SettingsMenu menu { cx::node(), cx::state(false), enabled };
    if (! enabled)
        cx::on_change({}, [open = menu.open] {
            (void)open.set(false);
        });
    return menu;
}

using SettingsId = vui::Index;

enum class ProviderFieldKind
{
    Text,
    Boolean,
    Option
};

struct ProviderFieldOption {
    SettingsId id {};
    String     label;
};

struct ProviderFieldDefinition {
    SettingsId               id {};
    ProviderFieldKind        kind {};
    String                   group, label, description;
    Vec<ProviderFieldOption> options;
};

struct ProviderTypeSettings {
    SettingsId                   id {};
    String                       name;
    bool                         server_url {};
    Vec<ProviderFieldDefinition> fields;
};

using ProviderTypeSettingsRef = rstd::rc::Rc<const ProviderTypeSettings>;

struct ProviderSettingsEntry {
    SettingsId id {};
    String     name, type_name;
};

struct SettingsSnapshot {
    Vec<ProviderTypeSettingsRef> types;
    Vec<ProviderSettingsEntry>   providers;
};

using SettingsSnapshotRef = rstd::rc::Rc<const SettingsSnapshot>;

struct ProviderFieldDraft {
    SettingsId            id {};
    Option<vui::TextEdit> text;
    bool                  checked {};
    SettingsId            selected_option {};
};

struct ProviderFieldError {
    SettingsId id {};
    String     message;
};

enum class ProviderAuthStatus
{
    NotLoggedIn,
    Failed
};

struct ProviderDraft {
    Option<SettingsId>      provider;
    ProviderTypeSettingsRef type;
    vui::TextEdit           name;
    Option<vui::TextEdit>   server_url;
    Vec<ProviderFieldDraft> fields;
    Vec<ProviderFieldError> field_errors;
    String                  name_error, server_url_error;
    ProviderAuthStatus      auth {};
};

using ProviderDraftRef = rstd::rc::Rc<const ProviderDraft>;

enum class SettingsAction
{
    ManageProviders,
    ChooseProviderType,
    BeginAdd,
    BeginEdit,
    SetBoolean,
    SetOption,
    Connect,
    Save,
    Back,
    OpenCategory
};

struct SettingsCommand {
    SettingsAction action {};
    SettingsId     id {};
    bool           checked {};
    SettingsId     option {};
    SettingsRoute  route {};
};

using SettingsActions = cx::Action<void(SettingsCommand)>;

auto settings_back_action(SettingsRoute route, SettingsActions send, mat::ClickAction close)
    -> mat::ClickAction {
    if (route == SettingsRoute::Main) return close;
    return [send] {
        send({ SettingsAction::Back });
    };
}
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
using namespace vui;

auto click(SettingsActions send, SettingsCommand command) -> mat::ClickAction {
    return [send, command] {
        send(command);
    };
}

auto label(ref<str> value, const mat::Theme& theme, mat::TypographyRole role, Color color)
    -> cx::Element {
    return cx::with_semantics(cx::text(value)
                                  .format(theme.typography.get(role).format())
                                  .color(color)
                                  .align_x(Alignment::Stretch)
                                  .hit_test_visible(false),
                              { .role = SemanticsRole::Text, .label = String::make(value) });
}

auto heading(ref<str> value, const mat::Theme& theme) -> cx::Element {
    return label(value, theme, mat::TypographyRole::TitleMedium, theme.colors.on_surface);
}

[[vui::compose]]
auto command_button(String title, SettingsActions send, SettingsAction action,
                    mat::ButtonVariant variant) -> cx::Element {
    return mat::button({
        .label    = rstd::move(title),
        .on_click = click(send, { action }),
        .variant  = variant,
    });
}

[[vui::compose]]
auto main_settings(SettingsActions send, const mat::Theme& theme) -> cx::Element {
    const auto colors = settings_item_colors(theme);
    auto rows = cx::elements({ mat::list_item({
        .headline = settings_title(SettingsRoute::ProviderManage),
        .on_click = click(send, { SettingsAction::ManageProviders }),
        .segment  = mat::list_item_segment(0, 1),
        .colors   = Some(mat::ListItemColors(colors)),
    }) });
    rows.push(mat::list_item_divider());
    constexpr Index count = sizeof(settings_categories) / sizeof(SettingsRoute);
    for (Index i {}; i < count; ++i) {
        const auto route = settings_categories[i];
        rows.push(mat::list_item(
                      {
                          .headline = settings_title(route),
                          .on_click = click(
                              send, { .action = SettingsAction::OpenCategory, .route = route }),
                          .segment = mat::list_item_segment(i, count),
                          .colors  = Some(mat::ListItemColors(colors)),
                      })
                      .key(cx::Key { Serial(route) }));
    }
    return cx::column(rstd::move(rows)).gap(2);
}

[[vui::compose]]
auto provider_list(SettingsRoute route, SettingsSnapshotRef snapshot, SettingsActions send,
                   const mat::Theme& theme) -> cx::Element {
    const auto colors = settings_item_colors(theme);
    Vec<cx::Element> rows;
    if (route == SettingsRoute::ProviderAdd) {
        const auto count = Index(snapshot->types.len().to_primitive());
        for (Index i {}; i < count; ++i) {
            const auto& type = *snapshot->types[usize(i)].get();
            rows.push(
                mat::list_item({
                                   .headline = type.name.clone(),
                                   .on_click = click(send, { SettingsAction::BeginAdd, type.id }),
                                   .segment  = mat::list_item_segment(i, count),
                                   .colors   = Some(mat::ListItemColors(colors)),
                               })
                    .key(cx::Key { vui::Serial(type.id) }));
        }
        if (! count) rows.push(heading(l10n::settings::no_provider_types().as_str(), theme));
    } else {
        const auto count = Index(snapshot->providers.len().to_primitive());
        for (Index i {}; i < count; ++i) {
            const auto& item = snapshot->providers[usize(i)];
            rows.push(
                mat::list_item({
                                   .headline   = item.name.clone(),
                                   .supporting = item.type_name.clone(),
                                   .on_click = click(send, { SettingsAction::BeginEdit, item.id }),
                                   .segment  = mat::list_item_segment(i, count),
                                   .colors   = Some(mat::ListItemColors(colors)),
                               })
                    .key(cx::Key { vui::Serial(item.id) }));
        }
        if (! count) rows.push(heading(l10n::settings::no_providers().as_str(), theme));
    }
    return cx::column(rstd::move(rows)).gap(4);
}

[[vui::compose]]
auto text_input(const TextEdit& edit, String caption, String help, String error) -> cx::Element {
    const auto invalid = ! error.is_empty();
    return mat::text_field({
                               .model      = edit.clone(),
                               .label      = rstd::move(caption),
                               .supporting = rstd::move(help),
                               .error      = rstd::move(error),
                               .variant    = mat::TextFieldVariant::Filled,
                               .is_error   = invalid,
                           })
        .style(NodeStyleBuilder {}.horizontal(Alignment::Stretch).build());
}

[[vui::compose]]
auto field_editor(ProviderDraftRef draft, usize definition_index, usize field_index,
                  SettingsActions send, const mat::Theme& theme) -> cx::Element {
    const auto& def   = draft->type->fields[definition_index];
    const auto& field = draft->fields[field_index];
    auto        error = ""_str;
    for (const auto& issue : draft->field_errors)
        if (issue.id == field.id) error = issue.message.as_str();
    const auto caption = def.label.as_str();
    if (def.kind == ProviderFieldKind::Text && field.text)
        return text_input(
            *field.text, def.label.clone(), def.description.clone(), String::make(error));

    Vec<cx::Element> rows;
    if (def.kind == ProviderFieldKind::Boolean) {
        auto toggle = mat::switch_control({
            .label   = def.label.clone(),
            .checked = field.checked,
            .on_change =
                [send, id = def.id](bool next) {
                    send({ SettingsAction::SetBoolean, id, next });
                },
        });
        rows.push(cx::Row { heading(caption, theme), rstd::move(toggle) }.gap(12));
    } else if (def.kind == ProviderFieldKind::Option) {
        rows.push(heading(caption, theme));
        const auto colors = settings_item_colors(theme);
        for (const auto& option : def.options) {
            auto select = click(
                send, { .action = SettingsAction::SetOption, .id = def.id, .option = option.id });
            rows.push(mat::selectable_list_item({
                                                    .headline = option.label.clone(),
                                                    .selected = field.selected_option == option.id,
                                                    .on_click = rstd::move(select),
                                                    .colors   = Some(mat::ListItemColors(colors)),
                                                })
                          .key(cx::Key { vui::Serial(option.id) }));
        }
    }
    if (! def.description.is_empty())
        rows.push(label(def.description.as_str(),
                        theme,
                        mat::TypographyRole::BodySmall,
                        theme.colors.on_surface_variant));
    if (! error.is_empty())
        rows.push(label(error, theme, mat::TypographyRole::BodySmall, theme.colors.error));
    return cx::column(rstd::move(rows)).gap(4);
}

[[vui::compose]]
auto provider_form(ProviderDraftRef draft, SettingsActions send, const mat::Theme& theme)
    -> cx::Element {
    auto rows = cx::elements(
        { heading(draft->type->name.as_str(), theme),
          heading(l10n::settings::provider_basic_information().as_str(), theme),
          text_input(
              draft->name, l10n::settings::provider_name(), String {}, draft->name_error.clone()),
          heading(l10n::settings::provider_authentication().as_str(), theme) });
    if (draft->server_url)
        rows.push(text_input(*draft->server_url,
                             l10n::settings::provider_server_url(),
                             String {},
                             draft->server_url_error.clone()));
    rows.push(label(l10n::settings::provider_not_logged_in().as_str(),
                    theme,
                    mat::TypographyRole::BodyMedium,
                    theme.colors.on_surface_variant));
    if (draft->auth == ProviderAuthStatus::Failed)
        rows.push(label(l10n::settings::provider_preview_connection_failed().as_str(),
                        theme,
                        mat::TypographyRole::BodyMedium,
                        theme.colors.error));
    rows.push(command_button(l10n::settings::provider_connect(),
                             send,
                             SettingsAction::Connect,
                             mat::ButtonVariant::Outlined)
                  .style(NodeStyleBuilder {}.horizontal(Alignment::Start).build()));

    auto group = ""_str;
    for (usize i; i < draft->type->fields.len(); ++i) {
        const auto& definition = draft->type->fields[i];
        const auto  next       = definition.group.as_str();
        if (next != group && ! next.is_empty()) rows.push(heading(next, theme));
        group = next;
        for (usize j; j < draft->fields.len(); ++j) {
            if (definition.id != draft->fields[j].id) continue;
            rows.push(
                field_editor(draft, i, j, send, theme).key(cx::Key { vui::Serial(definition.id) }));
            break;
        }
    }

    return cx::column(rstd::move(rows)).gap(12);
}
} // namespace

export [[vui::compose]]
auto settings_actions(SettingsRoute route, SettingsActions send) -> cx::Element {
    switch (route) {
    case SettingsRoute::ProviderManage:
        return command_button(l10n::settings::provider_add_action(),
                              send,
                              SettingsAction::ChooseProviderType,
                              mat::ButtonVariant::Text);
    case SettingsRoute::ProviderSetup:
        return command_button(
            l10n::settings::add(), send, SettingsAction::Save, mat::ButtonVariant::Text);
    case SettingsRoute::ProviderEdit:
        return command_button(
            l10n::settings::update(), send, SettingsAction::Save, mat::ButtonVariant::Text);
    default: return {};
    }
}

export [[vui::compose]]
auto settings_scroll(SettingsRoute route, cx::Element body, vui::Size viewport,
                     bool fit_height = false) -> cx::Element {
    const auto width = rstd::cmp::min(settings_max_width, viewport.width);
    auto       style = NodeStyleBuilder {}.width(viewport.width);
    if (fit_height)
        style.max_height(viewport.height);
    else
        style.height(viewport.height);
    return cx::scroll_view(
               cx::Column { rstd::move(body) }
                   .width(width)
                   .align_x(Alignment::Center)
                   .padding(settings_inset),
               { .motion = { .enabled = true }, .viewport_layout = { .fit_height = fit_height } })
        .key(cx::Key { vui::Serial(route) })
        .style(style.build());
}

export [[vui::compose]]
auto settings_view(SettingsRoute route, SettingsSnapshotRef snapshot, ProviderDraftRef draft,
                   SettingsActions send, vui::Size viewport) -> cx::Element {
    if (viewport.width <= 0 || viewport.height <= 0) return {};
    const auto  theme = mat::current_theme();
    cx::Element body;
    switch (route) {
    case SettingsRoute::Main: body = main_settings(send, theme); break;
    case SettingsRoute::ProviderManage:
    case SettingsRoute::ProviderAdd:
        if (! snapshot) return {};
        body = provider_list(route, snapshot, send, theme);
        break;
    case SettingsRoute::ProviderSetup:
    case SettingsRoute::ProviderEdit:
        if (! draft) return {};
        body = provider_form(draft, send, theme);
        break;
    case SettingsRoute::Theme:
    case SettingsRoute::Language:
    case SettingsRoute::Audio:
    case SettingsRoute::Queue:
    case SettingsRoute::Network:
    case SettingsRoute::Performance:
    case SettingsRoute::Storage: return {};
    }
    return settings_scroll(route, rstd::move(body), viewport);
}
} // namespace qcm::vui_ui
