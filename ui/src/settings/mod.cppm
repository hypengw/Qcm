export module qcm.vui_ui:settings;
import :icons;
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

struct SettingsOpenOptions {
    Option<SettingsRoute> initial_category;
};

constexpr SettingsRoute settings_categories[] { SettingsRoute::Theme,   SettingsRoute::Language,
                                                SettingsRoute::Audio,   SettingsRoute::Queue,
                                                SettingsRoute::Network, SettingsRoute::Performance,
                                                SettingsRoute::Storage };

constexpr auto is_settings_category(SettingsRoute route) -> bool {
    for (auto category : settings_categories)
        if (category == route) return true;
    return false;
}

constexpr auto settings_category_available(SettingsRoute route, bool backend_available) -> bool {
    if (route == SettingsRoute::ProviderManage) return backend_available;
    return is_settings_category(route) &&
           (backend_available || route == SettingsRoute::Theme ||
            route == SettingsRoute::Language || route == SettingsRoute::Performance);
}

struct SettingsDirectory {
    SettingsRoute                   selected { SettingsRoute::Main };
    bool                            backend_available { true }, locked {};
    cx::Action<void(SettingsRoute)> select;
};

constexpr vui::Scalar settings_inset       = 16;
constexpr vui::Scalar settings_max_width   = 600;
constexpr vui::Scalar settings_panel_width = 420;
constexpr vui::Insets settings_content_padding {
    settings_inset, settings_inset, settings_inset, settings_inset
};

constexpr auto settings_body_width(vui::Size viewport) -> vui::Scalar {
    using rstd::cmp::max;
    using rstd::cmp::min;
    return max(vui::Scalar(0), min(settings_max_width, viewport.width) - 2 * settings_inset);
}

auto settings_item_colors(const mat::Theme& theme) -> mat::ListItemColors {
    auto colors               = mat::list_item_colors(theme, true);
    colors.normal.container   = theme.colors.surface_container_lowest;
    colors.disabled.container = colors.normal.container;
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

constexpr Scalar directory_item_height = 60;
constexpr Insets sidebar_padding { .left = 12, .top = 4, .right = 12, .bottom = 12 };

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

auto search_text(ref<str> value) -> String {
    auto result = String::make(value);
    result.as_mut_str().make_ascii_lowercase();
    return result;
}

auto directory_colors(const mat::Theme& theme, Color container) -> mat::ListItemColors {
    auto colors             = mat::list_item_colors(theme);
    colors.normal.container = colors.disabled.container = container;
    colors.normal.leading                               = theme.colors.primary;
    colors.selected.container                           = theme.colors.primary;
    colors.selected.headline = colors.selected.leading = theme.colors.on_primary;
    colors.selected.supporting                         = theme.colors.on_primary.opacity(.9f);
    return colors;
}

[[vui::compose]]
auto provider_list(SettingsRoute route, SettingsSnapshotRef snapshot, SettingsActions send,
                   const mat::Theme& theme) -> cx::Element {
    const auto       colors = settings_item_colors(theme);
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
                     bool fit_height = false, vui::Insets content_padding = settings_content_padding)
    -> cx::Element {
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
                   .modifier(cx::Modifier {}.padding(content_padding)),
               { .motion = { .enabled = true }, .viewport_layout = { .fit_height = fit_height } })
        .key(cx::Key { vui::Serial(route) })
        .style(style.build());
}

export struct SettingsCategory {
    SettingsRoute   route;
    mat::VectorIcon icon;
    String          title, summary;
};

export using SettingsCategories = rstd::rc::Rc<const Vec<SettingsCategory>>;

export [[vui::compose]]
auto settings_category_matches(bool backend_available, ref<str> query = ""_str)
    -> SettingsCategories {
    const auto            needle = search_text(query->trim());
    Vec<SettingsCategory> items;
    const auto add = [&](SettingsRoute route, mat::VectorIcon icon, String title, String summary) {
        if (! needle.is_empty() &&
            ! search_text(title.as_str()).as_str().contains(needle.as_str()) &&
            ! search_text(summary.as_str()).as_str().contains(needle.as_str()))
            return;
        items.push({ route, icon, rstd::move(title), rstd::move(summary) });
    };
    using enum SettingsRoute;
    namespace tr = l10n::settings;
    if (backend_available)
        add(ProviderManage,
            icons::hard_drive(),
            settings_title(ProviderManage),
            tr::providers_summary());
    add(Theme, icons::palette(), settings_title(Theme), tr::theme_summary());
    add(Language, icons::title(), settings_title(Language), tr::language_summary());
    add(Audio, icons::media_output(), settings_title(Audio), tr::audio_summary());
    add(Queue, icons::queue_music(), settings_title(Queue), tr::queue_summary());
    add(Network, icons::router(), settings_title(Network), tr::network_summary());
    add(Performance, icons::speed(), settings_title(Performance), tr::performance_summary());
    add(Storage, icons::storage(), settings_title(Storage), tr::storage_summary());
    return rstd::rc::make_rc<Vec<SettingsCategory>>(rstd::move(items)).to_const();
}

namespace
{
[[vui::compose]]
auto reveal_category(cx::Element item, vui::Scalar viewport_height) -> cx::Element {
    const auto node = cx::node();
    cx::on_change({ viewport_height }, [node](cx::CommittedContext& context) {
        auto& session = context.session();
        (void)session.defer_idle([&session, node] {
            const auto id       = node.id();
            const auto snapshot = session.input().snapshot();
            if (! id || ! snapshot) return false;
            const auto revealed = session.document().bring_into_view(*snapshot, *id);
            return revealed && revealed->scrolled_viewports != 0;
        });
    });
    return rstd::move(item).reference(node);
}
} // namespace

export struct SettingsCategoryRowOptions {
    vui::Color  container { 0, 0, 0, 0 };
    vui::Scalar viewport_height {};
};

export [[vui::compose]]
auto settings_category_rows(const SettingsDirectory& directory, SettingsCategories items,
                            SettingsCategoryRowOptions options = {}) -> cx::Element {
    const auto theme = mat::current_theme();
    if (items->is_empty())
        return cx::Stack { cx::text(l10n::settings::no_settings_found())
                               .color(theme.colors.on_surface_variant)
                               .format(
                                   theme.typography.get(mat::TypographyRole::BodyMedium).format()) }
            .padding(16);
    const auto                colors = directory_colors(theme, options.container);
    const auto                shape  = mat::ShapeSpec::rounded(16);
    const mat::ListItemShapes shapes { shape, shape, shape, shape, Some(mat::ShapeSpec(shape)) };
    Vec<cx::Element>          rows;
    for (const auto& item : items->as_slice()) {
        const auto route = item.route;
        const auto key   = cx::Key { Serial(route) };
        auto       scope = cx::group(key);
        auto       row   = mat::selectable_list_item({
            .headline = item.title.clone(),
            .selected = directory.selected == route,
            .on_click =
                [select = directory.select, route] {
                    select(route);
                },
            .enabled            = ! directory.locked &&
                                  settings_category_available(route, directory.backend_available),
            .vertical_alignment = mat::ListItemAlignment::Center,
            .padding            = Some(Insets { 12, 2, 8, 8 }),
            .colors             = Some(mat::ListItemColors(colors)),
            .shapes             = Some(mat::ListItemShapes(shapes)),
            .leading =
                [icon = item.icon](const mat::ListItemScope& slot) {
                    return mat::symbol(icon, 20, slot.color).unwrap();
                },
            .supporting_content =
                [summary = item.summary.clone()](const mat::ListItemScope& slot) {
                    auto format      = slot.text_style.view();
                    format.max_lines = 1;
                    return slot.text(summary.as_str()).format(format).height(20);
                },
            .content =
                [](const mat::ListItemScope& slot) {
                    return slot.text(slot.headline()).height(22);
                },
        });
        row              = rstd::move(row).height(directory_item_height);
        if (directory.selected == route && options.viewport_height > 0)
            row = reveal_category(rstd::move(row), options.viewport_height);
        rows.push(rstd::move(row).key(key));
    }
    return cx::column(rstd::move(rows)).gap(4).align_x(Alignment::Stretch);
}

export [[vui::compose]]
auto settings_directory_view(SettingsDirectory directory, vui::Size viewport,
                             bool fit_height = false, bool sidebar = false) -> cx::Element {
    SettingsCategoryRowOptions options;
    if (sidebar)
        options.viewport_height = viewport.height;
    else
        options.container = mat::current_theme().colors.surface_container_low;
    auto body = settings_category_rows(directory,
                                       settings_category_matches(directory.backend_available),
                                       options);
    return settings_scroll(SettingsRoute::Main,
                           rstd::move(body),
                           viewport,
                           fit_height,
                           sidebar ? sidebar_padding : settings_content_padding);
}

export [[vui::compose]]
auto settings_view(SettingsRoute route, SettingsSnapshotRef snapshot, ProviderDraftRef draft,
                   SettingsActions send, vui::Size viewport) -> cx::Element {
    if (viewport.width <= 0 || viewport.height <= 0) return {};
    const auto  theme = mat::current_theme();
    cx::Element body;
    switch (route) {
    case SettingsRoute::Main:
        return settings_directory_view(
            { .select =
                  [send](SettingsRoute category) {
                      if (category == SettingsRoute::ProviderManage)
                          send({ SettingsAction::ManageProviders });
                      else
                          send({ .action = SettingsAction::OpenCategory, .route = category });
                  } },
            viewport);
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
