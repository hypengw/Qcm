export module qcm.vui_ui:provider.admin_model;
import :backend.provider_admin;
import rstd;
import vui.controls;
import vui.svg;

using namespace rstd::prelude;
using rstd::rc::Rc;
using rstd::string::SmallStr;

export namespace qcm::vui_ui
{
enum class ProviderAdminRoute
{
    Closed,
    Main,
    Manage,
    Add,
    Setup,
    Edit
};

enum class ProviderAdminAction
{
    Add,
    BeginAdd,
    BeginEdit,
    Delete,
    Back,
    Reset,
    Save,
    Reload,
    StartQr,
    SelectAuth,
    ChooseFolders,
    AddFolder,
    RemoveFolder,
    SetBoolean,
    SetOption
};

struct ProviderAdminCommand {
    ProviderAdminAction action;
    i64                 id {};
    vui::Index          index {}, option {};
    bool                checked {};
    Rc<const String>    label;
};

struct ProviderFolderRequest {
    vui::Serial      serial {};
    Rc<const String> title;
};

struct ProviderFolderEdit {
    vui::Serial   id;
    vui::TextEdit path;
};

struct ProviderAdminFieldView {
    String                key, name, group, description;
    SmallStr              error;
    ProviderSettingKind   kind;
    Option<vui::TextEdit> text;
    Vec<String>           options;
    Option<vui::Index>    selected;
    bool                  checked {}, enabled { true };
};

enum class ProviderQrPhase
{
    Idle,
    Loading,
    Scan,
    Confirm,
    Authenticated
};

struct ProviderAdminQrView {
    ProviderQrPhase phase {};
    String          url, remote_message, name, avatar_url;
};

enum class ProviderAdminIssueKind
{
    None,
    ServerChanged,
    MissingName,
    MissingServer,
    MissingFolder,
    InvalidFolders,
    FolderPickerFailed,
    RestartQr,
    MissingCredentials,
    PluginUnavailable,
    AuthFailed,
    SendFailed,
    LoadTypesFailed,
    LoadSettingsFailed,
    PrepareProviderFailed,
    LoadQrFailed,
    AuthResponseFailed,
    SaveProviderFailed,
    DeleteProviderFailed
};

struct ProviderAdminIssue {
    ProviderAdminIssueKind kind {};
    SmallStr               detail;
    ProviderAuthOutcome    auth { ProviderAuthOutcome::Failed };

    auto is_empty() const -> bool { return kind == ProviderAdminIssueKind::None; }
    auto clone() const -> ProviderAdminIssue { return { kind, detail.clone(), auth }; }
};

struct ProviderAdminFormView {
    String                      type;
    Option<vui::svg::Picture>   icon;
    Option<vui::TextEdit>       name, server, identity, password;
    Vec<ProviderFolderEdit>     folders;
    Vec<ProviderAuthMethod>     methods;
    Option<ProviderAuthMethod>  auth;
    Vec<ProviderAdminFieldView> fields;
    bool                        settings_ready {};
    ProviderAdminQrView         qr;
};

struct ProviderAdminVisit {
    ProviderAdminRoute route;
    vui::PageId        id;
};

struct ProviderAdminSnapshot {
    ProviderAdminRoute                route {};
    ProviderKinds                     kinds;
    Rc<const ProviderAdminFormView>   form;
    bool                              busy {}, onboarding {}, awaiting_provider {};
    ProviderAdminIssue                error;
    u64                               route_visit {};
    Rc<const Vec<ProviderAdminVisit>> path;
    bool                              can_navigate {};

    auto settings_root() const -> Option<vui::PageId> {
        if (onboarding || ! path || path->is_empty()) return None();
        return Some(vui::PageId((*path)[usize()].id));
    }

    auto ancestor(ProviderAdminVisit visit) const -> Rc<const ProviderAdminSnapshot> {
        return rstd::rc::make_rc<ProviderAdminSnapshot>(
                   ProviderAdminSnapshot { .route = visit.route, .kinds = kinds })
            .to_const();
    }
};
} // namespace qcm::vui_ui
