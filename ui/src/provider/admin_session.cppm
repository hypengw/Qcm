export module qcm.vui_ui:provider.admin_session;
import :backend.provider_admin;
import :memory;
import :provider.admin_model;
import :provider.status;
import qcm.protocol.local;
import qcm.protocol.wire;
import rstd;
import rstd.json;
import vui.controls;
import vui.svg;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::collections::BTreeMap;
using rstd::collections::HashMap;
using rstd::rc::make_rc;
using rstd::rc::Rc;
using rstd::time::Duration;
using rstd::time::Instant;
namespace wire = qcm::protocol::wire;
namespace json = rstd::json;

namespace qcm::vui_ui
{
namespace
{
auto provider_text(ref<str> text = ""_str) -> vui::TextEdit {
    return vui::TextEdit::create(text).unwrap();
}

auto provider_text_value(const vui::TextEdit& edit) -> String {
    const auto state = edit.state();
    if (state.is_ok()) return String::make(*state->text.text());
    return {};
}

auto provider_text_value(const Option<vui::TextEdit>& edit) -> String {
    return edit ? provider_text_value(*edit) : String {};
}

auto text_of(const json::Value& value) -> String {
    if (auto text = value.as_str()) return String::make(*text);
    if (value.is_null()) return {};
    return json::to_string(value);
}

auto method_for(const ProviderKind& kind, const ProviderAccount& account)
    -> Option<ProviderAuthMethod> {
    for (auto method : kind.auth.as_slice())
        if (account.method == Some(method)) return Some(method);
    if (! kind.auth.is_empty()) return Some(ProviderAuthMethod(kind.auth[usize()]));
    return None();
}
} // namespace

export class ProviderAdminSession {
    using Route   = ProviderAdminRoute;
    using Action  = ProviderAdminAction;
    using Methods = ProviderAuthMethod;
    using Outcome = ProviderAuthOutcome;
    using Kind    = ProviderSettingKind;
    using QrPhase = ProviderQrPhase;
    using Issue   = ProviderAdminIssueKind;
    enum class Request
    {
        Metas,
        Settings,
        CreateLogin,
        CreateQr,
        CreateAnonymous,
        Qr,
        PollQr,
        Login,
        Add,
        Update,
        Delete
    };
    struct Pending {
        Request kind;
        u64     draft;
    };

    Route                             route_ {};
    u64                               route_visit_ {};
    Rc<const Vec<ProviderAdminVisit>> path_;
    ProviderKinds                     kinds_;
    ProviderKinds                     form_kinds_;
    usize                             kind_ {};
    i64                               provider_ {};
    ProviderAccount                   original_account_;
    String                            original_name_;
    Option<Methods>                   auth_;
    Option<vui::TextEdit>             name_, server_, identity_, password_;
    Vec<ProviderFolderEdit>           folders_;
    ProviderFolderRequest             picker_;
    Option<ProviderSettingsData>      settings_;
    json::Map                         values_;
    Vec<Option<vui::TextEdit>>        editors_;
    BTreeMap<String, SmallStr>        errors_;
    ProviderAdminIssue                error_;
    String                            tmp_, qr_server_, qr_key_;
    ProviderAdminQrView               qr_;
    bool                              onboarding_ {}, awaiting_provider_ {};
    Option<Instant>                   poll_at_;
    HashMap<i32, Pending>             pending_;
    i32                               request_ {};
    Option<Request>                   current_;
    u64                               draft_ {};

    auto kind() const -> const ProviderKind& { return (*form_kinds_)[kind_]; }

    auto local() const -> bool { return kind().name == qcm::protocol::local_provider_type; }

    auto form_open() const -> bool { return route_ == Route::Edit || route_ == Route::Setup; }

    auto is_write() const -> bool {
        return current_ == Some(Request::Add) || current_ == Some(Request::Update) ||
               current_ == Some(Request::Delete);
    }

    auto busy() const -> bool {
        return awaiting_provider_ || picker_.serial ||
               (current_ && current_ != Some(Request::PollQr));
    }

    void set_route(Route route, bool reset_path = false) {
        route_ = route;
        ++route_visit_;
        if (route == Route::Closed) {
            path_ = {};
            return;
        }
        auto path = path_ && ! reset_path ? Vec<ProviderAdminVisit>::from(path_->as_slice())
                                          : Vec<ProviderAdminVisit> {};
        for (usize i {}; i < path.len(); ++i) {
            if (path[i].route == route) {
                path.truncate(i + usize(1));
                path_ = make_rc<Vec<ProviderAdminVisit>>(rstd::move(path)).to_const();
                return;
            }
        }
        path.push({ route, vui::new_page_id() });
        path_ = make_rc<Vec<ProviderAdminVisit>>(rstd::move(path)).to_const();
    }

    auto can_navigate() const -> bool { return ! awaiting_provider_ && ! is_write(); }

    auto back_target() const -> Option<Route> {
        if (! can_navigate() || ! path_ || path_->len() < usize(2)) return None();
        return Some(Route((*path_)[path_->len() - usize(2)].route));
    }

    auto send_request(Request request, ProviderAdminRequest message, auto& send) -> bool {
        auto serial = send(message.type, rstd::move(message.payload));
        if (serial.is_err()) {
            auto detail = rstd::move(serial).unwrap_err();
            error_ = detail.is_empty()
                         ? ProviderAdminIssue {}
                         : ProviderAdminIssue { Issue::SendFailed, store_text(detail.as_str()) };
            return false;
        }
        request_ = *serial;
        current_ = Some(request);
        (void)pending_.insert(i32(request_), Pending { request, draft_ });
        return true;
    }

    static void delete_tmp(ref<str> key, auto& send) {
        if (key.is_empty()) return;
        auto request = delete_tmp_provider_request(key);
        (void)send(request.type, rstd::move(request.payload));
    }

    void release_tmp(auto& send) {
        delete_tmp(tmp_.as_str(), send);
        tmp_ = {};
    }

    void clear_qr_challenge() {
        qr_key_  = {};
        qr_      = {};
        poll_at_ = None();
    }

    void reset_qr(auto& send) {
        release_tmp(send);
        qr_server_ = {};
        clear_qr_challenge();
    }

    auto qr_server_matches(auto& send) -> bool {
        const auto server = provider_text_value(server_);
        if (server.as_str()->trim_ascii() == qr_server_.as_str()) return true;
        reset_qr(send);
        error_ = { Issue::ServerChanged };
        return false;
    }

    void invalidate_requests() {
        ++draft_;
        request_ = {};
        picker_  = {};
        current_ = None();
    }

    void leave_form(auto& send) {
        invalidate_requests();
        reset_qr(send);
        form_kinds_       = {};
        provider_         = {};
        original_account_ = {};
        original_name_    = {};
        auth_             = None();
        name_             = None();
        server_           = None();
        identity_         = None();
        password_         = None();
        settings_         = None();
        values_           = {};
        folders_.clear();
        editors_.clear();
        errors_            = {};
        error_             = {};
        awaiting_provider_ = false;
    }

    void enter_add(auto& send, bool welcome = false) {
        set_route(Route::Add, welcome);
        error_ = {};
        if (! kinds_ && current_ != Some(Request::Metas))
            (void)send_request(Request::Metas, provider_metas_request(), send);
    }

    void append_folder(ref<str> path) {
        auto edit = vui::TextEdit::create(path, { .single_line = false });
        if (edit.is_err()) {
            error_ = { Issue::FolderPickerFailed };
            return;
        }
        folders_.push({ vui::new_session(), rstd::move(edit).unwrap() });
    }

    auto selected_folders() const -> Vec<String> {
        Vec<String> result;
        for (const auto& folder : folders_.as_slice()) {
            auto value = provider_text_value(folder.path);
            if (! value.is_empty()) result.push(rstd::move(value));
        }
        return result;
    }

    void reset_editors() {
        name_ = Some(provider_text(original_name_.as_str()));
        folders_.clear();
        if (local()) {
            auto roots = qcm::protocol::decode_local_roots(original_account_.server.as_str());
            for (const auto& root : roots.as_slice()) append_folder(root.as_str());
        } else if (kind().server_url) {
            server_ = Some(provider_text(original_account_.server.as_str()));
        }
        auth_     = method_for(kind(), original_account_);
        identity_ = Some(provider_text(original_account_.identity.as_str()));
        password_ = Some(provider_text());
        editors_.clear();
        if (! settings_) return;
        values_ = settings_->values.clone();
        for (const auto& field : settings_->fields.as_slice()) {
            const auto value = values_.get(field.key.as_str());
            if (field.kind == Kind::Integer || field.kind == Kind::Text) {
                auto text = value ? text_of(**value) : String {};
                editors_.push(Some(provider_text(text.as_str())));
            } else
                editors_.push(None());
        }
    }

    auto setting_value(usize index) const -> json::Value {
        const auto& field = settings_->fields[index];
        if (editors_[index]) {
            auto text = provider_text_value(editors_[index]);
            if (field.kind == Kind::Integer) {
                if (auto number = rstd::from_str<i64>(text.as_str()); number.is_ok())
                    return json::Value::Number(json::Number::from_i64(*number));
            }
            return json::Value::String(rstd::move(text));
        }
        const auto value = values_.get(field.key.as_str());
        return value ? (*value)->clone() : json::Value::Null();
    }

    auto collect_settings() const -> json::Map {
        auto values = values_.clone();
        for (usize i; i < editors_.len(); ++i)
            if (editors_[i])
                (void)values.insert(settings_->fields[i].key.clone(), setting_value(i));
        return values;
    }

    auto account() const -> ProviderAccount {
        if (local()) {
            auto roots = selected_folders();
            if (roots.is_empty()) return {};
            return { .server = qcm::protocol::encode_local_roots(roots) };
        }
        auto server   = provider_text_value(server_);
        auto identity = provider_text_value(identity_);
        return { auth_,
                 String::make(server.as_str().trim_ascii()),
                 String::make(identity.as_str().trim_ascii()) };
    }

    auto name() const -> String {
        const auto text = provider_text_value(name_);
        return String::make(text.as_str().trim_ascii());
    }

    auto send_add(auto& send) -> bool {
        const auto value = name();
        if (value.is_empty()) {
            error_ = { Issue::MissingName };
            return false;
        }
        return send_request(
            Request::Add, provider_add_request(tmp_.as_str(), value.as_str()), send);
    }

    enum class QrStart
    {
        Explicit,
        Automatic
    };

    auto start_qr(auto& send, QrStart start = QrStart::Explicit) -> bool {
        if (! form_open() || auth_ != Some(Methods::Qr) || busy() ||
            (route_ == Route::Edit && ! settings_))
            return false;
        auto next = account();
        if (kind().server_url && next.server.is_empty()) {
            if (start == QrStart::Automatic) return false;
            error_ = { Issue::MissingServer };
            return true;
        }
        invalidate_requests();
        reset_qr(send);
        error_     = {};
        qr_server_ = rstd::move(next.server);
        (void)send_request(
            Request::CreateQr, create_tmp_provider_request(kind().name.as_str(), provider_), send);
        return true;
    }

    void fetch_qr(auto& send) {
        if (qr_server_matches(send) &&
            ! send_request(Request::Qr, provider_qr_request(tmp_.as_str()), send))
            reset_qr(send);
    }

    auto save(auto& send) -> bool {
        if (! form_open() || current_ || picker_.serial || (route_ == Route::Edit && ! settings_))
            return false;
        error_     = {};
        auto value = name();
        if (value.is_empty()) {
            error_ = { Issue::MissingName };
            return true;
        }
        auto       login   = account();
        auto       secret  = provider_text_value(password_);
        const bool changed = login.method != original_account_.method ||
                             login.server != original_account_.server ||
                             login.identity != original_account_.identity || ! secret.is_empty();
        const bool use_qr  = auth_ == Some(Methods::Qr);
        const bool qr_authenticated = qr_.phase == QrPhase::Authenticated;
        if (qr_authenticated && login.server != qr_server_) {
            reset_qr(send);
            error_ = { Issue::RestartQr };
            return true;
        }
        if (use_qr && ! qr_authenticated && (route_ == Route::Setup || changed))
            return start_qr(send);
        if (local() && login.server.is_empty()) {
            error_ = { Issue::MissingFolder };
            return true;
        }
        const bool authenticate =
            ! use_qr && (auth_.is_some() || local()) && (route_ == Route::Setup || changed);
        if (authenticate && auth_ &&
            (login.identity.is_empty() || secret.is_empty() ||
             (kind().server_url && login.server.is_empty()))) {
            error_ = { Issue::MissingCredentials };
            return true;
        }
        if (route_ == Route::Setup) {
            if (qr_authenticated) {
                (void)send_add(send);
            } else {
                reset_qr(send);
                (void)send_request(authenticate ? Request::CreateLogin : Request::CreateAnonymous,
                                   create_tmp_provider_request(kind().name.as_str()),
                                   send);
            }
            return true;
        }
        auto values = collect_settings();
        if (! changed && ! qr_authenticated && value == original_name_ &&
            values == settings_->values)
            return false;
        auto update = provider_update_request(provider_,
                                              value.as_str(),
                                              qr_authenticated ? tmp_.as_str() : ""_str,
                                              authenticate ? &login : nullptr,
                                              secret.as_str(),
                                              values,
                                              settings_->revision);
        if (update.is_err())
            error_ = { Issue::SaveProviderFailed, store_text(update.unwrap_err().as_str()) };
        else
            (void)send_request(Request::Update, rstd::move(update).unwrap(), send);
        return true;
    }

    auto change_setting(ProviderAdminCommand command) -> bool {
        const auto i = usize(command.index);
        if (route_ != Route::Edit || busy() || ! settings_ || i >= settings_->fields.len())
            return false;
        const auto& field = settings_->fields[i];
        if (command.action == Action::SetBoolean && field.kind == Kind::Boolean) {
            (void)values_.insert(field.key.clone(), json::Value::Bool(command.checked));
        } else if (command.action == Action::SetOption && field.kind == Kind::Choice &&
                   usize(command.option) < field.options.len()) {
            (void)values_.insert(field.key.clone(),
                                 field.options[usize(command.option)].value.clone());
        } else
            return false;
        (void)errors_.remove(field.key.as_str());
        return true;
    }

    auto form_snapshot() const -> Rc<const ProviderAdminFormView> {
        if (! form_open()) return {};
        const auto qr_phase = current_ == Some(Request::CreateQr) || current_ == Some(Request::Qr)
                                  ? QrPhase::Loading
                                  : qr_.phase;
        ProviderAdminFormView form {
            .type           = kind().name.clone(),
            .icon           = kind().icon ? Some(vui::svg::Picture(*kind().icon)) : None(),
            .name           = name_ ? Some(name_->clone()) : None(),
            .server         = server_ ? Some(server_->clone()) : None(),
            .identity       = identity_ ? Some(identity_->clone()) : None(),
            .password       = password_ ? Some(password_->clone()) : None(),
            .methods        = kind().auth.clone(),
            .auth           = auth_,
            .settings_ready = settings_.is_some(),
            .qr             = { qr_phase,
                                qr_.phase == QrPhase::Scan ? qr_.url.clone() : String(),
                                qr_.remote_message.clone(),
                                qr_.name.clone(),
                                qr_.avatar_url.clone() }
        };
        for (const auto& folder : folders_.as_slice())
            form.folders.push({ folder.id, folder.path.clone() });
        if (settings_) {
            const auto values = collect_settings();
            for (usize i; i < settings_->fields.len(); ++i) {
                const auto&            def   = settings_->fields[i];
                const auto             value = values.get(def.key.as_str());
                const auto             error = errors_.get(def.key.as_str());
                ProviderAdminFieldView field {
                    .key         = def.key.clone(),
                    .name        = def.name.clone(),
                    .group       = def.group.clone(),
                    .description = def.description.clone(),
                    .error       = error ? (*error)->clone() : SmallStr {},
                    .kind        = def.kind,
                    .text        = editors_[i] ? Some(editors_[i]->clone()) : None(),
                    .checked     = value && (*value)->as_bool().unwrap_or(false)
                };
                if (def.enabled_when) {
                    const auto condition = values.get(def.enabled_when->key.as_str());
                    field.enabled        = condition && **condition == def.enabled_when->value;
                }
                for (usize j; j < def.options.len(); ++j) {
                    const auto& option = def.options[j];
                    field.options.push(option.name.clone());
                    if (value && **value == option.value)
                        field.selected = Some(vui::Index(j.to_primitive()));
                }
                form.fields.push(rstd::move(field));
            }
        }
        return make_rc<ProviderAdminFormView>(rstd::move(form)).to_const();
    }

    void apply_auth(Request request, const wire::M_QcmMessage& message, auto& send) {
        if (request == Request::PollQr && ! qr_server_matches(send)) return;
        auto result = project_provider_auth(message);
        if (result.is_err()) {
            if (request == Request::PollQr) reset_qr(send);
            error_ = { request == Request::Update ? Issue::SaveProviderFailed
                                                  : Issue::AuthResponseFailed,
                       store_text(result.unwrap_err().as_str()) };
            return;
        }
        if (result->outcome == Outcome::Ok) {
            if (request == Request::Update) {
                leave_form(send);
                set_route(Route::Manage);
            } else if (request == Request::Login) {
                (void)send_add(send);
            } else {
                qr_key_            = {};
                qr_.url            = {};
                poll_at_           = None();
                qr_.phase          = QrPhase::Authenticated;
                qr_.remote_message = {};
                if (! result->name.is_empty() || ! result->avatar_url.is_empty()) {
                    qr_.name       = rstd::move(result->name);
                    qr_.avatar_url = rstd::move(result->avatar_url);
                }
                if (route_ == Route::Edit)
                    (void)save(send);
                else if (route_ == Route::Setup && ! name().is_empty())
                    (void)send_add(send);
            }
            return;
        }
        if (request == Request::PollQr) {
            switch (result->outcome) {
            case Outcome::QrExpired:
                clear_qr_challenge();
                fetch_qr(send);
                return;
            case Outcome::QrWaitScan:
            case Outcome::QrWaitConfirm: {
                const bool scanned = result->outcome == Outcome::QrWaitConfirm;
                qr_.phase          = scanned ? QrPhase::Confirm : QrPhase::Scan;
                qr_.name           = scanned ? rstd::move(result->name) : String();
                qr_.avatar_url     = scanned ? rstd::move(result->avatar_url) : String();
                qr_.remote_message = rstd::move(result->message);
                poll_at_           = Some(Instant::now() + Duration::from_secs(u64(2)));
                return;
            }
            default: break;
            }
            reset_qr(send);
        }
        if (local() && result->message == qcm::protocol::invalid_local_roots) {
            error_ = { Issue::InvalidFolders };
            return;
        }
        error_  = { Issue::AuthFailed, store_text(result->message.as_str()), result->outcome };
        errors_ = rstd::move(result->field_errors);
    }

public:
    auto folder_request() const -> const ProviderFolderRequest& { return picker_; }

    auto complete_folder_request(vui::Serial serial, Option<Vec<String>> paths) -> bool {
        if (! serial || serial != picker_.serial) return false;
        picker_ = {};
        if (! paths) {
            error_ = { Issue::FolderPickerFailed };
            return true;
        }
        rstd::collections::HashSet<String> selected;
        for (auto& path : selected_folders()) (void)selected.insert(rstd::move(path));
        for (const auto& path : *paths)
            if (selected.insert(path.clone())) append_folder(path.as_str());
        return true;
    }

    auto snapshot() const -> ProviderAdminSnapshot {
        return { .route             = route_,
                 .kinds             = kinds_,
                 .form              = form_snapshot(),
                 .busy              = busy(),
                 .onboarding        = onboarding_,
                 .awaiting_provider = awaiting_provider_,
                 .error             = error_.clone(),
                 .route_visit       = route_visit_,
                 .path              = path_,
                 .can_navigate      = can_navigate() };
    }

    auto can_back_to(Route expected_target, u64 expected_visit) const -> bool {
        return route_visit_ == expected_visit && back_target() == Some(expected_target);
    }

    void metas(const wire::M_ProviderMetaStatusMsg& message) {
        auto kinds = make_rc<Vec<ProviderKind>>();
        for (const auto& meta : message.f_metas.as_slice()) kinds.get()->push(provider_kind(*meta));
        kinds_ = kinds.to_const();
    }

    auto open() -> Option<vui::PageId> {
        if (route_ != Route::Closed) return None();
        set_route(Route::Main);
        return Some(vui::PageId((*path_)[usize()].id));
    }

    auto select_settings_route(Route target, vui::PageId root, auto&& send) -> bool {
        if (onboarding_ || ! path_ || (*path_)[usize()].id != root || ! can_navigate())
            return false;
        if (target == Route::Manage) {
            if (route_ != Route::Main) return false;
        } else if (target == Route::Main) {
            if (route_ == Route::Main) return false;
            leave_form(send);
        } else {
            return false;
        }
        set_route(target);
        return true;
    }

    auto begin_welcome(auto&& send) -> bool {
        if (onboarding_ || is_write()) return false;
        if (kinds_ || current_ != Some(Request::Metas)) leave_form(send);
        onboarding_ = true;
        enter_add(send, true);
        return true;
    }

    auto end_welcome(auto&& send) -> bool {
        if (! onboarding_ || is_write()) return false;
        leave_form(send);
        onboarding_ = false;
        set_route(Route::Closed);
        return true;
    }

    auto dismiss(auto&& send) -> bool {
        if (route_ == Route::Closed || onboarding_ || ! can_navigate()) return false;
        leave_form(send);
        set_route(Route::Closed);
        return true;
    }

    void disconnected() {
        const auto visit = route_visit_;
        *this            = ProviderAdminSession {};
        route_visit_     = visit;
        set_route(Route::Closed);
    }

    auto deadline() const -> Option<Instant> { return poll_at_; }

    auto advance(auto&& send) -> bool {
        if (! poll_at_ || Instant::now() < *poll_at_ || current_ || qr_key_.is_empty())
            return false;
        if (! qr_server_matches(send)) return true;
        poll_at_ = None();
        ProviderAccount qr_account { Some(Methods::Qr), qr_server_.clone(), {} };
        if (! send_request(Request::PollQr,
                           provider_auth_request(tmp_.as_str(), qr_account, qr_key_.as_str()),
                           send))
            reset_qr(send);
        return true;
    }

    auto dispatch(ProviderAdminCommand command, ProviderStatusSnapshot providers, auto&& send)
        -> bool {
        if (awaiting_provider_) return false;
        switch (command.action) {
        case Action::Add:
            if (route_ != Route::Manage || busy()) return false;
            enter_add(send);
            return true;
        case Action::BeginEdit:
        case Action::BeginAdd: {
            if (busy() || ! kinds_) return false;
            const bool editing = command.action == Action::BeginEdit;
            if (route_ != (editing ? Route::Manage : Route::Add)) return false;
            const ProviderStatusRow* selected = nullptr;
            auto                     index    = usize(command.index);
            if (editing) {
                if (providers)
                    for (const auto& provider : providers->as_slice())
                        if (command.id == provider.id) selected = &provider;
                if (! selected) return false;
                for (index = usize(); index < kinds_->len(); ++index)
                    if ((*kinds_)[index].name == selected->type) break;
                if (index == kinds_->len()) {
                    error_ = { Issue::PluginUnavailable };
                    return true;
                }
            }
            if (index >= kinds_->len()) return false;
            leave_form(send);
            set_route(editing ? Route::Edit : Route::Setup);
            form_kinds_ = kinds_;
            kind_       = index;
            if (selected) {
                provider_         = selected->id;
                original_name_    = selected->name.clone();
                original_account_ = selected->account.clone();
            } else if (local() && command.label) {
                original_name_ = command.label->clone();
            }
            reset_editors();
            if (editing)
                (void)send_request(Request::Settings, provider_settings_request(provider_), send);
            else
                (void)start_qr(send, QrStart::Automatic);
            return true;
        }
        case Action::Delete:
            if (route_ != Route::Manage || busy() || ! providers) return false;
            for (const auto& provider : providers->as_slice()) {
                if (provider.id == command.id) {
                    error_ = {};
                    (void)send_request(Request::Delete, delete_provider_request(command.id), send);
                    return true;
                }
            }
            return false;
        case Action::Back: {
            if (route_ == Route::Main) return dismiss(send);
            const auto target = back_target();
            if (! target) return false;
            if (form_open()) {
                set_route(*target);
                leave_form(send);
            } else {
                if (route_ == Route::Add) invalidate_requests();
                error_ = {};
                set_route(*target);
            }
            return true;
        }
        case Action::Reset:
            if (! form_open() || is_write()) return false;
            invalidate_requests();
            reset_qr(send);
            error_  = {};
            errors_ = {};
            reset_editors();
            if (route_ == Route::Edit) (void)start_qr(send, QrStart::Automatic);
            return true;
        case Action::Save: return save(send);
        case Action::Reload:
            if (busy()) return false;
            error_ = {};
            if (route_ == Route::Add || route_ == Route::Manage)
                (void)send_request(Request::Metas, provider_metas_request(), send);
            else if (route_ == Route::Edit)
                (void)send_request(Request::Settings, provider_settings_request(provider_), send);
            return true;
        case Action::StartQr: return start_qr(send);
        case Action::ChooseFolders:
        case Action::AddFolder:
        case Action::RemoveFolder: {
            if (! form_open() || ! local() || busy() || (route_ == Route::Edit && ! settings_))
                return false;
            error_ = {};
            if (command.action == Action::ChooseFolders) {
                picker_ = { vui::new_session(), command.label };
            } else if (command.action == Action::AddFolder) {
                append_folder(""_str);
            } else {
                if (usize(command.index) >= folders_.len()) return false;
                (void)folders_.remove(usize(command.index));
            }
            return true;
        }
        case Action::SelectAuth: {
            const auto pos = usize(command.index);
            if (! form_open() || busy() || pos >= kind().auth.len()) return false;
            const auto next = Some(Methods(kind().auth[pos]));
            if (next == auth_) return false;
            invalidate_requests();
            reset_qr(send);
            error_    = {};
            auth_     = next;
            identity_ = Some(provider_text(
                auth_ == original_account_.method ? original_account_.identity.as_str() : ""_str));
            password_ = Some(provider_text());
            (void)start_qr(send, QrStart::Automatic);
            return true;
        }
        case Action::SetBoolean:
        case Action::SetOption: return change_setting(command);
        }
        return false;
    }

    auto receive(const wire::M_QcmMessage& message, auto&& send) -> bool {
        auto request = pending_.remove(message.f_id);
        if (! request) return false;
        const auto action = request->kind;
        if (request->draft != draft_ || message.f_id != request_) {
            if (action == Request::CreateLogin || action == Request::CreateQr ||
                action == Request::CreateAnonymous)
                if (auto key = project_tmp_provider(message); key.is_ok())
                    delete_tmp(key->as_str(), send);
            return true;
        }
        request_ = {};
        current_ = None();
        switch (action) {
        case Request::Metas: {
            auto result = project_provider_metas(message);
            if (result.is_err())
                error_ = { Issue::LoadTypesFailed, store_text(result.unwrap_err().as_str()) };
            else
                kinds_ = make_rc<Vec<ProviderKind>>(rstd::move(result).unwrap()).to_const();
            break;
        }
        case Request::Settings: {
            auto result = project_provider_settings(message);
            if (result.is_err())
                error_ = { Issue::LoadSettingsFailed, store_text(result.unwrap_err().as_str()) };
            else {
                settings_ = Some(rstd::move(result).unwrap());
                reset_editors();
                errors_ = {};
                (void)start_qr(send, QrStart::Automatic);
            }
            break;
        }
        case Request::CreateLogin:
        case Request::CreateQr:
        case Request::CreateAnonymous: {
            auto result = project_tmp_provider(message);
            if (result.is_err()) {
                error_ = { action == Request::CreateQr ? Issue::LoadQrFailed
                                                       : Issue::PrepareProviderFailed,
                           store_text(result.unwrap_err().as_str()) };
                break;
            }
            tmp_ = rstd::move(result).unwrap();
            if (action == Request::CreateQr) {
                fetch_qr(send);
            } else if (action == Request::CreateAnonymous) {
                (void)send_add(send);
            } else {
                auto secret = provider_text_value(password_);
                (void)send_request(Request::Login,
                                   provider_auth_request(tmp_.as_str(), account(), secret.as_str()),
                                   send);
            }
            break;
        }
        case Request::Qr: {
            if (! qr_server_matches(send)) break;
            auto result = project_provider_qr(message);
            if (result.is_err()) {
                reset_qr(send);
                error_ = { Issue::LoadQrFailed, store_text(result.unwrap_err().as_str()) };
                break;
            }
            clear_qr_challenge();
            qr_key_  = rstd::move(result->key);
            qr_      = { .phase = QrPhase::Scan, .url = rstd::move(result->url) };
            poll_at_ = Some(Instant::now() + Duration::from_secs(u64(2)));
            break;
        }
        case Request::PollQr:
        case Request::Login:
        case Request::Update: apply_auth(action, message, send); break;
        case Request::Add:
        case Request::Delete: {
            auto result = project_provider_write(message);
            if (result.is_err())
                error_ = { action == Request::Add ? Issue::SaveProviderFailed
                                                  : Issue::DeleteProviderFailed,
                           store_text(result.unwrap_err().as_str()) };
            else if (action == Request::Add) {
                if (onboarding_) {
                    // The provider roster, not the write reply, ends onboarding.
                    awaiting_provider_ = true;
                    release_tmp(send);
                } else {
                    leave_form(send);
                    set_route(Route::Manage);
                }
            }
            break;
        }
        }
        return true;
    }
};
} // namespace qcm::vui_ui
