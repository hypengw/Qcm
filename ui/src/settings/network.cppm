export module qcm.vui_ui:settings.network;
import :backend.provider_admin;
import :icons;
import :l10n.settings;
import :memory;
import :provider.icon;
import :provider.status;
import :settings;
import :settings.panel;
import lihttpto;
import qcm.protocol.wire;
import rstd;
import rstd.json;
import rstd.serde;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::make_rc;
using rstd::rc::Rc;
using rstd::string::SmallStr;

namespace cx   = vui::compose;
namespace mat  = vui::material3;
namespace wire = qcm::protocol::wire;

namespace qcm::vui_ui::live_network
{
struct [[pmacro::derive("serde::derive"), pmacro::helper("serde::derive", ignore_unknown)]] Record {
    String   id, name, url;
    Vec<i64> provider_ids;
    String   display_url;

    auto clone() const -> Record {
        return { id.clone(), name.clone(), url.clone(), provider_ids.clone(), display_url.clone() };
    }
};

auto contains(const Vec<i64>& ids, i64 id) -> bool {
    for (auto value : ids.as_slice())
        if (id == value) return true;
    return false;
}

auto endpoint_label(ref<str> display_url) -> String {
    // Only a credential-free origin from the read response may be shown.
    auto url = lihttpto::Url::parse(display_url);
    if (! url || ! url->scheme() || ! url->host() || url->userinfo() || url->query() ||
        url->fragment() || (! url->path().is_empty() && url->path() != "/"_str))
        return {};
    return String::make(url->as_ref());
}

auto response_ok(const wire::M_Rsp& response) -> bool {
    return response.f_code == i32(int(wire::E_ErrorCode::v_ERROR_CODE_OK));
}
} // namespace qcm::vui_ui::live_network

export namespace qcm::vui_ui
{
enum class LiveNetworkRoute
{
    Closed,
    Network,
    Add,
    Edit,
};

enum class LiveNetworkAction
{
    BeginAdd,
    BeginEdit,
    SetProvider,
    Reset,
    Delete,
    Save,
    Reload,
    Back,
};

struct LiveNetworkCommand {
    LiveNetworkAction action {};
    String            proxy_id;
    i64               provider_id {};
    bool              checked {};
};

struct LiveNetworkProxy {
    String   id, name, endpoint;
    Vec<i64> provider_ids;
};

struct LiveNetworkError {
    enum class Kind
    {
        None,
        Verbatim,
        InvalidRequestSerial,
        ProxyMissing,
        LoadFailed,
        InvalidResponse,
        EncodeFailed,
        UpdateFailed,
    };

    Kind        kind {};
    SmallStr    detail;
    Option<i32> response_code;

    auto clone() const -> LiveNetworkError { return { kind, detail.clone(), response_code }; }
};

class LiveNetworkSession;

class LiveNetworkDraft {
    Rc<const live_network::Record> original_;
    vui::TextBoundaries            initial_name_, initial_url_;
    friend class LiveNetworkSession;

    static auto editor(ref<str> text) -> vui::TextEdit {
        return vui::TextEdit::create(text).unwrap_or_else([](auto) {
            return vui::TextEdit::create(""_str).unwrap();
        });
    }

    explicit LiveNetworkDraft(Rc<const live_network::Record> original, String address = {})
        : original_(rstd::move(original)),
          name(editor(original_ ? original_->name.as_str() : ""_str)),
          url(editor(original_ ? original_->url.as_str() : ""_str)),
          provider_ids(original_ ? original_->provider_ids.clone() : Vec<i64> {}),
          endpoint(rstd::move(address)) {
        initial_name_ = name.state().unwrap().text;
        initial_url_  = url.state().unwrap().text;
    }

    LiveNetworkDraft(const LiveNetworkDraft& current)
        : original_(current.original_),
          initial_name_(current.initial_name_),
          initial_url_(current.initial_url_),
          name(current.name.clone()),
          url(current.url.clone()),
          provider_ids(current.provider_ids.clone()),
          endpoint(current.endpoint.clone()) {}

    auto name_to_save(ref<str> text) const -> ref<str> {
        return original_ && text == initial_name_.text() ? original_->name.as_str() : text;
    }

    auto url_to_save(ref<str> text) const -> ref<str> {
        return original_ && text == initial_url_.text() ? original_->url.as_str() : text;
    }

public:
    vui::TextEdit name, url;
    Vec<i64>      provider_ids;
    String        endpoint;

    LiveNetworkDraft(LiveNetworkDraft&&)                    = default;
    auto operator=(LiveNetworkDraft&&) -> LiveNetworkDraft& = default;

    auto modified(ref<str> edited_name, ref<str> edited_url) const -> bool {
        if (! original_)
            return ! edited_name.is_empty() || ! edited_url.is_empty() || ! provider_ids.is_empty();
        if (edited_name != initial_name_.text() || edited_url != initial_url_.text() ||
            provider_ids.len() != original_->provider_ids.len())
            return true;
        for (auto id : provider_ids.as_slice())
            if (! live_network::contains(original_->provider_ids, id)) return true;
        return false;
    }

    auto savable(ref<str> edited_name, ref<str> edited_url) const -> bool {
        return ! name_to_save(edited_name).trim().is_empty() &&
               ! url_to_save(edited_url).trim().is_empty() && modified(edited_name, edited_url);
    }
};

struct LiveNetworkSnapshot {
    LiveNetworkRoute                route {};
    Rc<const Vec<LiveNetworkProxy>> proxies;
    Option<LiveNetworkDraft>        draft;
    LiveNetworkError                error;
    bool                            ready {}, loading {}, saving {};
    u64                             route_visit {};
    vui::PageId                     list_id {}, editor_id {};

    auto list_page() const -> Rc<const LiveNetworkSnapshot> {
        return make_rc<LiveNetworkSnapshot>(
                   LiveNetworkSnapshot { .route   = LiveNetworkRoute::Network,
                                         .proxies = proxies,
                                         .ready   = bool(proxies),
                                         .list_id = list_id })
            .to_const();
    }
};

class LiveNetworkSession {
    using Route   = LiveNetworkRoute;
    using Action  = LiveNetworkAction;
    using Record  = live_network::Record;
    using Message   = wire::E_MessageType;
    using Payload   = wire::M_QcmMessage::C_o_payload;
    using ErrorKind = LiveNetworkError::Kind;

    enum class Request
    {
        Read,
        Write,
    };

    Route                           route_ {};
    u64                             route_visit_ {};
    vui::PageId                     list_id_ {}, editor_id_ {};
    Vec<Rc<const Record>>           records_;
    Rc<const Vec<LiveNetworkProxy>> proxies_;
    Option<LiveNetworkDraft>        draft_;
    String                          edit_id_;
    LiveNetworkError                error_;
    u64                             revision_ {};
    i32                             serial_ {};
    Request                         request_ {};
    bool                            ready_ {};

    auto find(ref<str> id) const -> Option<usize> {
        for (usize i {}; i < records_.len(); ++i)
            if (records_[i]->id.as_str() == id) return Some(usize(i));
        return None();
    }

    auto editing() const -> bool { return route_ == Route::Edit || route_ == Route::Add; }
    auto saving() const -> bool { return serial_ != i32() && request_ == Request::Write; }
    auto can_back() const -> bool { return editing() && ! saving(); }

    static auto response_error(const wire::M_QcmMessage& message, ErrorKind fallback)
        -> LiveNetworkError {
        const auto& payload = message.o_payload;
        if (payload && payload->is_rsp()) {
            const auto& response = *payload->as_rsp();
            if (! live_network::response_ok(response)) {
                if (! response.f_message.is_empty())
                    return { .kind = ErrorKind::Verbatim,
                             .detail = store_text(response.f_message.as_str()) };
                return { .kind = fallback, .response_code = Some(i32(response.f_code)) };
            }
        }
        return { .kind = fallback };
    }

    void set_route(Route route) {
        if (route == Route::Network && route_ == Route::Closed) list_id_ = vui::new_page_id();
        editor_id_ =
            route == Route::Edit || route == Route::Add ? vui::new_page_id() : vui::PageId {};
        route_ = route;
        ++route_visit_;
    }

    void submit(Request request, Message type, Payload payload, auto&& send) {
        auto sent = send(type, rstd::move(payload));
        if (sent.is_err()) {
            error_ = { .kind = ErrorKind::Verbatim,
                       .detail = store_text(sent.unwrap_err().as_str()) };
        } else if (*sent == i32()) {
            error_ = { .kind = ErrorKind::InvalidRequestSerial };
        } else {
            request_ = request;
            serial_  = *sent;
            error_   = {};
        }
    }

    void load(auto&& send) {
        ready_ = false;
        submit(Request::Read,
               Message::v_GET_NETWORK_SETTINGS_REQ,
               Payload::make_get_network_settings_req(make_wire_box<wire::M_GetNetworkSettingsReq>()),
               send);
    }

    void reset_draft() {
        if (route_ == Route::Add) {
            draft_ = Some(LiveNetworkDraft({}));
        } else if (auto index = find(edit_id_.as_str())) {
            draft_ = Some(LiveNetworkDraft(records_[*index], (*proxies_)[*index].endpoint.clone()));
        } else {
            draft_ = None();
            error_ = { .kind = ErrorKind::ProxyMissing };
        }
    }

    void leave_editor() {
        set_route(Route::Network);
        draft_   = None();
        edit_id_ = {};
    }

    void accept_read(const wire::M_QcmMessage& message) {
        const auto& payload = message.o_payload;
        if (! payload || ! payload->is_get_network_settings_rsp()) {
            error_ = response_error(message, ErrorKind::LoadFailed);
            return;
        }
        const auto& response = *payload->as_get_network_settings_rsp();
        auto        decoded  = rstd::json::decode<Vec<Record>>(response.f_proxies_json.as_str());
        if (decoded.is_err()) {
            error_ = { .kind = ErrorKind::InvalidResponse };
            return;
        }

        Vec<Rc<const Record>> records;
        Vec<LiveNetworkProxy> proxies;
        for (auto& record : *decoded) {
            proxies.push({ record.id.clone(),
                           record.name.clone(),
                           live_network::endpoint_label(record.display_url.as_str()),
                           record.provider_ids.clone() });
            records.push(make_rc<Record>(rstd::move(record)).to_const());
        }
        records_  = rstd::move(records);
        proxies_  = make_rc<Vec<LiveNetworkProxy>>(rstd::move(proxies)).to_const();
        revision_ = response.f_revision;
        ready_    = true;
        if (editing()) reset_draft();
    }

    auto write(bool remove, auto&& send) -> bool {
        if (! editing() || ! draft_ || ! ready_ || serial_ != i32() ||
            (remove && route_ != Route::Edit))
            return false;

        Record edited;
        if (! remove) {
            const auto name_state = draft_->name.state();
            const auto url_state  = draft_->url.state();
            if (! name_state || ! url_state || name_state->composing || url_state->composing)
                return false;
            const auto name = *name_state->text.text();
            const auto url  = *url_state->text.text();
            if (! draft_->savable(name, url)) return false;
            edited = { edit_id_.clone(),
                       String::make(draft_->name_to_save(name)),
                       String::make(draft_->url_to_save(url)),
                       draft_->provider_ids.clone(),
                       {} };
        }

        Vec<Record> next;
        for (const auto& record : records_.as_slice()) {
            if (route_ == Route::Edit && record->id == edit_id_) {
                if (! remove) next.push(edited.clone());
                continue;
            }
            auto entry = record->clone();
            if (! remove)
                entry.provider_ids.retain([&](i64 id) {
                    return ! live_network::contains(edited.provider_ids, id);
                });
            next.push(rstd::move(entry));
        }
        if (route_ == Route::Add) next.push(rstd::move(edited));

        auto json = rstd::json::encode(next);
        if (json.is_err()) {
            error_ = { .kind = ErrorKind::EncodeFailed };
            return true;
        }
        auto request            = make_wire_box<wire::M_UpdateNetworkSettingsReq>();
        request->f_proxies_json = wire_text(json->as_str());
        request->f_revision     = revision_;
        submit(Request::Write,
               Message::v_UPDATE_NETWORK_SETTINGS_REQ,
               Payload::make_update_network_settings_req(rstd::move(request)),
               send);
        return true;
    }

public:
    auto snapshot() const -> Rc<const LiveNetworkSnapshot> {
        LiveNetworkSnapshot page { .route       = route_,
                                   .proxies     = proxies_,
                                   .draft       = draft_ ? Some(LiveNetworkDraft(*draft_))
                                                         : None<LiveNetworkDraft>(),
                                   .error       = error_.clone(),
                                   .ready       = ready_,
                                   .loading     = serial_ != i32() && request_ == Request::Read,
                                   .saving      = saving(),
                                   .route_visit = route_visit_,
                                   .list_id     = list_id_,
                                   .editor_id   = editor_id_ };
        return make_rc<LiveNetworkSnapshot>(rstd::move(page)).to_const();
    }

    auto can_back_to(Route expected_target, u64 expected_visit) const -> bool {
        return route_visit_ == expected_visit && expected_target == Route::Network && can_back();
    }

    void open(auto&& send) {
        if (route_ != Route::Closed) return;
        set_route(Route::Network);
        load(send);
    }

    void dismiss() {
        const auto visit = route_visit_;
        *this            = LiveNetworkSession {};
        route_visit_     = visit;
        set_route(Route::Closed);
    }
    void disconnected() { dismiss(); }

    auto dispatch(LiveNetworkCommand command, ProviderStatusSnapshot providers, auto&& send)
        -> bool {
        if (route_ == Route::Closed || saving()) return false;
        switch (command.action) {
        case Action::BeginAdd:
        case Action::BeginEdit:
            if (route_ != Route::Network || ! ready_ || serial_ != i32()) return false;
            if (command.action == Action::BeginEdit) {
                if (! find(command.proxy_id.as_str())) return false;
                set_route(Route::Edit);
                edit_id_ = rstd::move(command.proxy_id);
            } else {
                set_route(Route::Add);
            }
            error_ = {};
            reset_draft();
            return true;
        case Action::SetProvider:
            if (! editing() || ! ready_ || ! draft_ || command.provider_id <= i64()) return false;
            if (live_network::contains(draft_->provider_ids, command.provider_id) ==
                command.checked)
                return false;
            if (command.checked) {
                bool exists = false;
                if (providers)
                    for (const auto& row : providers->as_slice())
                        if (row.id == command.provider_id) exists = true;
                if (! exists) return false;
                draft_->provider_ids.push(i64(command.provider_id));
            } else {
                draft_->provider_ids.retain([&](i64 id) {
                    return id != command.provider_id;
                });
            }
            return true;
        case Action::Reset:
            if (! editing() || ! ready_ || ! draft_) return false;
            error_ = {};
            reset_draft();
            return true;
        case Action::Delete: return write(true, send);
        case Action::Save: return write(false, send);
        case Action::Reload:
            if (serial_ != i32()) return false;
            load(send);
            return true;
        case Action::Back:
            if (! can_back()) return false;
            serial_ = {};
            leave_editor();
            load(send);
            return true;
        }
        return false;
    }

    auto receive(const wire::M_QcmMessage& message, auto&& send) -> bool {
        if (serial_ == i32() || message.f_id != serial_) return false;
        serial_ = {};
        if (request_ == Request::Read) {
            accept_read(message);
        } else {
            const auto& payload = message.o_payload;
            if (! payload || ! payload->is_rsp() ||
                ! live_network::response_ok(*payload->as_rsp())) {
                error_ = response_error(message, ErrorKind::UpdateFailed);
            } else {
                leave_editor();
                records_.clear();
                proxies_ = {};
                load(send);
            }
        }
        return true;
    }
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace live_network
{
using namespace vui;
using Dispatch = cx::Action<void(LiveNetworkCommand)>;
using Action   = LiveNetworkAction;
using Route    = LiveNetworkRoute;

[[vui::compose]]
auto error_label(const LiveNetworkError& error) -> String {
    using enum LiveNetworkError::Kind;
    switch (error.kind) {
    case None: return {};
    case Verbatim: return String::make(error.detail.as_str());
    case InvalidRequestSerial: return l10n::settings::network_invalid_request_serial();
    case ProxyMissing: return l10n::settings::proxy_missing();
    case LoadFailed:
        if (error.response_code)
            return l10n::settings::network_load_failed_with_code(
                i64(error.response_code->to_primitive()));
        return l10n::settings::network_load_failed();
    case InvalidResponse: return l10n::settings::network_invalid_response();
    case EncodeFailed: return l10n::settings::network_encode_failed();
    case UpdateFailed:
        if (error.response_code)
            return l10n::settings::network_update_failed_with_code(
                i64(error.response_code->to_primitive()));
        return l10n::settings::network_update_failed();
    }
    rstd::unreachable();
}

auto click(Dispatch dispatch, Action action) -> mat::ClickAction {
    return [dispatch, action] {
        dispatch({ action });
    };
}

auto label(ref<str> text, const mat::Theme& theme, bool heading = false, bool error = false)
    -> cx::Element {
    auto format =
        theme.typography
            .get(heading ? mat::TypographyRole::TitleSmall : mat::TypographyRole::BodyMedium)
            .format();
    format.wrap = TextWrap::WordOrCharacter;
    auto color  = error     ? theme.colors.error
                  : heading ? theme.colors.on_surface
                            : theme.colors.on_surface_variant;
    return cx::text(text)
        .format(format)
        .color(color)
        .align_x(Alignment::Stretch)
        .hit_test_visible(false);
}

[[vui::compose]]
auto icon_button(String title, mat::VectorIcon icon, Dispatch dispatch, Action action, bool enabled,
                 bool busy = false) -> cx::Element {
    auto button = mat::icon_button({
        .label    = title.clone(),
        .on_click = click(dispatch, action),
        .enabled  = enabled,
        .content =
            [icon, busy](const mat::ButtonContentScope& scope) {
                if (busy)
                    return mat::circular_progress_indicator(
                        { .extent    = Some(Scalar(20)),
                          .thickness = Some(Scalar(2)),
                          .label     = l10n::settings::proxy_saving() });
                return mat::symbol(icon, scope.icon_size, scope.color).unwrap();
            },
    });
    return mat::tooltip_box({
        .anchor = rstd::move(button),
        .content =
            [title = rstd::move(title)] {
                return mat::plain_tooltip({ .label = title.clone() });
            },
    });
}

[[vui::compose]]
auto network_loading() -> cx::Element {
    return mat::circular_progress_indicator({ .extent    = Some(Scalar(24)),
                                              .thickness = Some(Scalar(2)),
                                              .label     = l10n::settings::network_loading() })
        .style(NodeStyleBuilder {}.horizontal(Alignment::Center).build());
}

[[vui::compose]]
auto proxy_list(Rc<const LiveNetworkSnapshot> snapshot, Dispatch dispatch, const mat::Theme& theme)
    -> cx::Element {
    auto rows = cx::elements({ label(l10n::settings::proxy_assignment_help().as_str(), theme) });
    if (snapshot->loading) rows.push(network_loading());
    const auto& proxies = snapshot->proxies;
    if (! proxies || proxies->is_empty()) {
        if (snapshot->ready) rows.push(label(l10n::settings::proxy_none().as_str(), theme));
        return cx::column(rstd::move(rows)).gap(12);
    }

    rows.push(label(l10n::settings::proxies().as_str(), theme, true));
    Vec<cx::Element> items;
    const auto       count = Index(proxies->len().to_primitive());
    const auto       colors = settings_item_colors(theme);
    for (Index i {}; i < count; ++i) {
        const auto& proxy = (*proxies)[usize(i)];
        const auto  key   = cx::Key { proxy.id.as_str() };
        auto        group = cx::group(key);
        const auto  n     = i64(proxy.provider_ids.len().to_primitive());
        auto        supporting =
            proxy.endpoint.is_empty()
                ? l10n::settings::proxy_provider_count(n)
                : l10n::settings::proxy_endpoint_provider_count(proxy.endpoint.as_str(), n);
        items.push(
            mat::list_item(
                {
                    .headline = proxy.name.clone(),
                    .on_click =
                        [dispatch, id = proxy.id.clone()] {
                            dispatch({ .action = Action::BeginEdit, .proxy_id = id.clone() });
                        },
                    .enabled = snapshot->ready,
                    .segment = mat::list_item_segment(i, count),
                    .colors  = Some(mat::ListItemColors(colors)),
                    .trailing =
                        [](const mat::ListItemScope& scope) {
                            return mat::symbol(icons::chevron_right(), scope.icon_size, scope.color)
                                .unwrap();
                        },
                    .footer =
                        [supporting = rstd::move(supporting)](const mat::ListItemScope& scope) {
                            auto format      = scope.text_style.view();
                            format.wrap      = TextWrap::WordOrCharacter;
                            format.max_lines = 0;
                            return scope.text(supporting.as_str())
                                .format(format)
                                .hit_test_visible(false);
                        },
                })
                .key(key));
    }
    rows.push(cx::column(rstd::move(items)).gap(mat::list_item_segment_gap()));
    return cx::column(rstd::move(rows)).gap(12);
}

[[vui::compose]]
auto provider_rows(Rc<const LiveNetworkSnapshot> snapshot, ProviderStatusSnapshot providers,
                   const ProviderKinds& kinds, Dispatch dispatch, const mat::Theme& theme,
                   bool enabled) -> cx::Element {
    if (! providers || providers->is_empty())
        return label(l10n::settings::proxy_provider_empty().as_str(), theme);
    Vec<cx::Element> rows;
    const auto       count = Index(providers->len().to_primitive());
    const auto       colors = settings_item_colors(theme);
    for (Index i {}; i < count; ++i) {
        const auto& provider = (*providers)[usize(i)];
        const auto  id       = provider.id;
        const auto  key      = cx::Key { Serial(id.to_primitive()) };
        auto        group    = cx::group(key);
        auto        status   = l10n::settings::proxy_direct_connection();
        if (snapshot->proxies)
            for (const auto& proxy : snapshot->proxies->as_slice()) {
                if (! contains(proxy.provider_ids, id)) continue;
                status = l10n::settings::proxy_current(proxy.name.as_str());
                break;
            }
        const bool checked = contains(snapshot->draft->provider_ids, id);
        rows.push(mat::toggleable_list_item(
                      {
                          .headline   = provider.name.clone(),
                          .supporting = rstd::move(status),
                          .checked    = checked,
                          .on_change =
                              [dispatch, id](bool selected) {
                                  dispatch({ .action      = Action::SetProvider,
                                             .provider_id = id,
                                             .checked     = selected });
                              },
                          .enabled = enabled,
                          .segment = mat::list_item_segment(i, count),
                          .colors  = Some(mat::ListItemColors(colors)),
                          .leading =
                              [picture = provider_kind_icon(kinds, provider.type.as_str())](
                                  const mat::ListItemScope& scope) {
                                  return provider_logo(picture, 24, scope.color);
                              },
                          .trailing =
                              [checked, enabled] {
                                  return mat::checkbox({ .checked = checked, .enabled = enabled });
                              },
                      })
                      .key(key));
    }
    return cx::column(rstd::move(rows)).gap(mat::list_item_segment_gap());
}

[[vui::compose]]
auto proxy_form(Rc<const LiveNetworkSnapshot> snapshot, ProviderStatusSnapshot providers,
                const ProviderKinds& kinds, Dispatch dispatch, const mat::Theme& theme)
    -> cx::Element {
    if (! snapshot->draft) return {};
    const auto& draft   = *snapshot->draft;
    const bool  enabled = snapshot->ready && ! snapshot->saving;
    const auto  stretch = NodeStyleBuilder {}.horizontal(Alignment::Stretch).build();
    auto        endpoint = draft.endpoint.is_empty()
                               ? String {}
                               : l10n::settings::proxy_saved_endpoint(draft.endpoint.as_str());
    return cx::Column {
        label(l10n::settings::proxy().as_str(), theme, true),
        mat::text_field({
                            .model   = draft.name.clone(),
                            .label   = l10n::settings::proxy_name(),
                            .enabled = enabled,
                        })
            .style(stretch),
        mat::text_field({
                            .model      = draft.url.clone(),
                            .label      = l10n::settings::proxy_url(),
                            .supporting = rstd::move(endpoint),
                            .enabled    = enabled,
                            .input      = { .secure = true },
                        })
            .style(stretch),
        label(l10n::settings::proxy_url_help().as_str(), theme),
        label(l10n::settings::proxy_providers().as_str(), theme, true),
        label(l10n::settings::proxy_provider_help().as_str(), theme),
        provider_rows(snapshot, providers, kinds, dispatch, theme, enabled),
    }
        .gap(12);
}

struct ProxyActions {
    bool reset, remove, save;
};

[[vui::compose]]
auto proxy_actions(const LiveNetworkSnapshot& snapshot) -> ProxyActions {
    if (! snapshot.ready || snapshot.saving || ! snapshot.draft) return {};
    const auto& draft     = *snapshot.draft;
    const auto  name_read = cx::snapshot(draft.name.value());
    const auto  url_read  = cx::snapshot(draft.url.value());
    const auto  name      = *name_read.value().text.text();
    const auto  url       = *url_read.value().text.text();
    const bool  composing = name_read.value().composing || url_read.value().composing;
    return { draft.modified(name, url), true, ! composing && draft.savable(name, url) };
}

auto actions(Rc<const LiveNetworkSnapshot> snapshot, Dispatch dispatch) -> mat::OptionalButtonSlot {
    if (snapshot->route == Route::Network) {
        return
            [ready = snapshot->ready, dispatch](const mat::ButtonContentScope&) {
                return icon_button(l10n::settings::proxy_add_action(),
                                   icons::add(),
                                   dispatch,
                                   Action::BeginAdd,
                                   ready);
            };
    }
    if (! snapshot->draft) return {};
    return
        [snapshot, dispatch](const mat::ButtonContentScope&) {
            const auto controls = proxy_actions(*snapshot);
            auto       buttons  = cx::elements({
                icon_button(l10n::settings::proxy_reset(),
                            icons::restart_alt(),
                            dispatch,
                            Action::Reset,
                            controls.reset),
            });
            if (snapshot->route == Route::Edit)
                buttons.push(icon_button(l10n::settings::proxy_delete(),
                                         icons::icon_delete(),
                                         dispatch,
                                         Action::Delete,
                                         controls.remove));
            buttons.push(icon_button(l10n::settings::proxy_save(),
                                     icons::save(),
                                     dispatch,
                                     Action::Save,
                                     controls.save,
                                     snapshot->saving));
            return cx::row(rstd::move(buttons));
        };
}
[[vui::compose]]
auto network_body(Rc<const LiveNetworkSnapshot> snapshot, ProviderStatusSnapshot providers,
                  ProviderKinds kinds, SettingsPanelViewport viewport, Dispatch dispatch)
    -> cx::Element {
    using namespace vui;
    const auto route      = snapshot->route;
    const auto size       = viewport.size;
    const auto inset      = rstd::cmp::min(Scalar(16), size.width / 8);
    const auto theme      = mat::current_theme();
    const bool fit_height = viewport.fit_height;

    Vec<cx::Element> rows;
    if (route == Route::Network) {
        rows.push(proxy_list(snapshot, dispatch, theme));
    } else {
        if (snapshot->loading) rows.push(network_loading());
        rows.push(proxy_form(snapshot, providers, kinds, dispatch, theme));
    }
    const auto error = error_label(snapshot->error);
    if (! error.is_empty()) {
        rows.push(label(error.as_str(), theme, false, true));
        if (! snapshot->loading && ! snapshot->saving)
            rows.push(mat::button({
                .label =
                    route == Route::Network ? l10n::settings::retry() : l10n::settings::reload(),
                .on_click = click(dispatch, Action::Reload),
                .variant  = mat::ButtonVariant::Outlined,
            }));
    }

    auto style = NodeStyleBuilder {}.width(size.width);
    if (fit_height)
        style.max_height(size.height);
    else
        style.height(size.height);
    return cx::scroll_view(
               cx::column(rstd::move(rows)).width(size.width).padding(inset).gap(12),
               { .motion = { .enabled = true }, .viewport_layout = { .fit_height = fit_height } })
        .reference(viewport.scroll)
        .style(style.build());
}
} // namespace live_network

export [[vui::compose]]
auto live_network_page(Rc<const LiveNetworkSnapshot> snapshot, ProviderStatusSnapshot providers,
                       ProviderKinds kinds, cx::Action<void(LiveNetworkCommand)> dispatch)
    -> SettingsPanelPage {
    using namespace live_network;
    const auto route = snapshot->route;
    auto       title = route == Route::Network ? settings_title(SettingsRoute::Network)
                       : route == Route::Edit  ? l10n::settings::proxy_edit_title()
                                               : l10n::settings::proxy_add_title();
    return { rstd::move(title),
             [snapshot, providers, kinds, dispatch](SettingsPanelViewport viewport) {
                 return network_body(snapshot, providers, kinds, viewport, dispatch);
             },
             actions(snapshot, dispatch),
             route != Route::Network || ! snapshot->loading || bool(snapshot->proxies) };
}
} // namespace qcm::vui_ui
