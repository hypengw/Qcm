export module qcm.vui_ui:preview.network_settings;
import :settings;
import :l10n.settings;
import :l10n.window;
import lihttpto;
import rstd;
import vui.material3;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace cx            = vui::compose;
namespace mat           = vui::material3;
namespace window_text   = qcm::vui_ui::l10n::window;
namespace settings_text = qcm::vui_ui::l10n::settings;

export namespace qcm::vui_ui
{
struct NetworkProxy {
    SettingsId      id {};
    String          name, url, display_url;
    Vec<SettingsId> provider_ids;
};

enum class ProxyValidation
{
    Valid,
    AddressTooLong,
    InvalidAddress,
    InvalidEndpoint,
    InvalidName
};

struct ProxyDraft {
    Option<SettingsId> proxy;
    vui::TextEdit      name, url;
    Vec<SettingsId>    provider_ids;
    ProxyValidation    name_error {}, url_error {};
};

using NetworkSnapshotRef = rstd::rc::Rc<const Vec<NetworkProxy>>;
using ProxyDraftRef      = rstd::rc::Rc<const ProxyDraft>;

enum class NetworkAction
{
    BeginAdd,
    BeginEdit,
    SetProvider,
    Reset,
    Delete,
    Save,
    Back
};

struct NetworkCommand {
    NetworkAction action {};
    SettingsId    id {};
    bool          checked {};
};

using NetworkActions = cx::Action<void(NetworkCommand)>;
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
using namespace vui;

auto contains(const Vec<SettingsId>& providers, SettingsId id) -> bool {
    for (auto provider : providers)
        if (provider == id) return true;
    return false;
}

auto provider_rows(const SettingsSnapshotRef& settings) -> Vec<const ProviderSettingsEntry*> {
    Vec<const ProviderSettingsEntry*> rows;
    if (! settings) return rows;
    Vec<SettingsId> seen;
    for (const auto& provider : settings->providers) {
        if (! provider.id || contains(seen, provider.id)) continue;
        rows.push(&provider);
        seen.push(SettingsId(provider.id));
    }
    return rows;
}

auto assigned_to(const Vec<NetworkProxy>& proxies, SettingsId provider) -> const NetworkProxy* {
    for (const auto& proxy : proxies)
        if (contains(proxy.provider_ids, provider)) return &proxy;
    return nullptr;
}

auto new_draft(const NetworkProxy* proxy) -> ProxyDraftRef {
    return rstd::rc::make_rc<ProxyDraft>(
               ProxyDraft {
                   .proxy        = proxy ? Some(SettingsId(proxy->id)) : None<SettingsId>(),
                   .name         = TextEdit::create(proxy ? proxy->name.as_str() : ""_str).unwrap(),
                   .url          = TextEdit::create(proxy ? proxy->url.as_str() : ""_str).unwrap(),
                   .provider_ids = proxy ? proxy->provider_ids.clone() : Vec<SettingsId> {},
               })
        .to_const();
}

auto clone_draft(const ProxyDraft& draft) -> ProxyDraft {
    return { draft.proxy,      draft.name.clone(), draft.url.clone(), draft.provider_ids.clone(),
             draft.name_error, draft.url_error };
}

auto validate_address(ref<str> address, NetworkProxy& proxy) -> ProxyValidation {
    if (address.len() > usize(4096)) return ProxyValidation::AddressTooLong;
    auto parsed = lihttpto::Url::parse(address.trim());
    if (parsed.is_err()) return ProxyValidation::InvalidAddress;
    const auto scheme = parsed->scheme();
    const auto host   = parsed->host();
    const auto port   = parsed->effective_port();
    if (! scheme ||
        (*scheme != "http"_str && *scheme != "https"_str && *scheme != "socks5"_str &&
         *scheme != "socks5h"_str) ||
        ! host || host->is_empty() || ! port || *port == u16() ||
        (! parsed->path().is_empty() && parsed->path() != "/"_str) || parsed->query() ||
        parsed->fragment())
        return ProxyValidation::InvalidEndpoint;

    // The list must not display proxy credentials.
    proxy.url         = String::make(parsed->as_ref());
    proxy.display_url = rstd::format("{}://{}", *scheme, *host);
    if (auto explicit_port = parsed->port()) {
        proxy.display_url.push_ascii(':');
        proxy.display_url.push_str(*explicit_port);
    }
    proxy.display_url.push_str(parsed->path());
    return ProxyValidation::Valid;
}
} // namespace
} // namespace qcm::vui_ui

export namespace qcm::vui_ui::preview
{
class NetworkPreview {
public:
    auto snapshot() const -> NetworkSnapshotRef { return snapshot_; }
    auto draft() const -> ProxyDraftRef { return draft_; }
    void discard() { draft_ = {}; }

    auto has_changes(ref<str> name, ref<str> url) const -> bool {
        if (! draft_) return false;
        const auto& providers = draft_->provider_ids;
        const auto* original  = draft_->proxy ? find_proxy(*draft_->proxy) : nullptr;
        if (! original) return ! name.is_empty() || ! url.is_empty() || ! providers.is_empty();
        if (name != original->name.as_str() || url != original->url.as_str() ||
            providers.len() != original->provider_ids.len())
            return true;
        for (auto id : providers)
            if (! contains(original->provider_ids, id)) return true;
        return false;
    }

    friend auto operator==(const NetworkPreview& a, const NetworkPreview& b) noexcept -> bool {
        return NetworkSnapshotRef::ptr_eq(a.snapshot_, b.snapshot_) &&
               ProxyDraftRef::ptr_eq(a.draft_, b.draft_);
    }

    void dispatch(NetworkCommand command, const SettingsSnapshotRef& settings) {
        using enum NetworkAction;
        if (! draft_) {
            if (command.action == BeginAdd) {
                draft_ = new_draft(nullptr);
            } else if (command.action == BeginEdit) {
                if (auto proxy = find_proxy(command.id)) draft_ = new_draft(proxy);
            }
            return;
        }

        switch (command.action) {
        case SetProvider: {
            const auto id = command.id;
            if (command.checked == contains(draft_->provider_ids, id)) return;
            if (command.checked) {
                bool available = false;
                for (const auto* provider : provider_rows(settings)) {
                    if (provider->id != id) continue;
                    available = true;
                    break;
                }
                if (! available) return;
            }
            auto next = clone_draft(*draft_.get());
            if (command.checked)
                next.provider_ids.push(SettingsId(id));
            else
                next.provider_ids.retain([id](SettingsId provider) {
                    return provider != id;
                });
            draft_ = rstd::rc::make_rc<ProxyDraft>(rstd::move(next)).to_const();
            break;
        }
        case Reset: draft_ = new_draft(draft_->proxy ? find_proxy(*draft_->proxy) : nullptr); break;
        case Delete:
            if (draft_->proxy) {
                auto next = rstd::rc::make_rc<Vec<NetworkProxy>>();
                for (const auto& proxy : *snapshot_.get())
                    if (proxy.id != *draft_->proxy) next.get()->push(copy_proxy(proxy));
                snapshot_ = next.to_const();
                discard();
            }
            break;
        case Save: save(settings); break;
        case Back: discard(); break;
        default: break;
        }
    }

private:
    auto find_proxy(SettingsId id) const -> const NetworkProxy* {
        for (const auto& proxy : *snapshot_.get())
            if (proxy.id == id) return &proxy;
        return nullptr;
    }

    static auto copy_proxy(const NetworkProxy& proxy) -> NetworkProxy {
        return { proxy.id,
                 proxy.name.clone(),
                 proxy.url.clone(),
                 proxy.display_url.clone(),
                 proxy.provider_ids.clone() };
    }

    void save(const SettingsSnapshotRef& settings) {
        const auto name_state = draft_->name.state();
        const auto url_state  = draft_->url.state();
        if (! name_state || ! url_state) return;
        const auto name = *name_state->text.text();
        const auto url  = *url_state->text.text();
        if (! has_changes(name, url)) return;

        NetworkProxy proxy { .id   = draft_->proxy ? *draft_->proxy : next_id_,
                             .name = String::make(name.trim()) };
        const auto   name_error = proxy.name.is_empty() || proxy.name.len() > usize(128)
                                      ? ProxyValidation::InvalidName
                                      : ProxyValidation::Valid;
        const auto   url_error  = validate_address(url, proxy);
        if (name_error != ProxyValidation::Valid || url_error != ProxyValidation::Valid) {
            auto next       = clone_draft(*draft_.get());
            next.name_error = name_error;
            next.url_error  = url_error;
            draft_          = rstd::rc::make_rc<ProxyDraft>(rstd::move(next)).to_const();
            return;
        }

        for (const auto* provider : provider_rows(settings))
            if (contains(draft_->provider_ids, provider->id))
                proxy.provider_ids.push(SettingsId(provider->id));

        auto saved = rstd::rc::make_rc<Vec<NetworkProxy>>();
        for (const auto& item : *snapshot_.get()) {
            if (item.id == proxy.id) {
                saved.get()->push(copy_proxy(proxy));
                continue;
            }
            auto other = copy_proxy(item);
            other.provider_ids.retain([&proxy](SettingsId id) {
                return ! contains(proxy.provider_ids, id);
            });
            saved.get()->push(rstd::move(other));
        }
        if (! draft_->proxy) {
            saved.get()->push(rstd::move(proxy));
            ++next_id_;
        }
        snapshot_ = saved.to_const();
        discard();
    }

    NetworkSnapshotRef snapshot_ { rstd::rc::make_rc<Vec<NetworkProxy>>().to_const() };
    ProxyDraftRef      draft_;
    SettingsId         next_id_ { 1 };
};
} // namespace qcm::vui_ui::preview

namespace qcm::vui_ui
{
namespace
{
auto network_click(NetworkActions send, NetworkCommand command) -> mat::ClickAction {
    return [send, command] {
        send(command);
    };
}

[[vui::compose]]
auto network_label(ref<str> text, const mat::Theme& theme, bool heading = false) -> cx::Element {
    return mat::text({ .value = String::make(text),
                       .role  = heading ? mat::TypographyRole::TitleMedium
                                        : mat::TypographyRole::BodyMedium,
                       .color = Some(Color(heading ? theme.colors.on_surface
                                                   : theme.colors.on_surface_variant)),
                       .wrap  = Some(TextWrap::WordOrCharacter) })
        .align_x(Alignment::Stretch);
}

[[vui::compose]]
auto validation_message(ProxyValidation result) -> String {
    switch (result) {
    case ProxyValidation::Valid: return {};
    case ProxyValidation::AddressTooLong: return window_text::network_address_too_long();
    case ProxyValidation::InvalidAddress: return window_text::network_invalid_address();
    case ProxyValidation::InvalidEndpoint: return window_text::network_invalid_endpoint();
    case ProxyValidation::InvalidName: return window_text::network_invalid_name();
    }
    rstd::unreachable();
}

[[vui::compose]]
auto proxy_input(const TextEdit& edit, String label, ProxyValidation error) -> cx::Element {
    return mat::text_field({
                               .model    = edit.clone(),
                               .label    = rstd::move(label),
                               .error    = validation_message(error),
                               .variant  = mat::TextFieldVariant::Filled,
                               .is_error = error != ProxyValidation::Valid,
                           })
        .align_x(Alignment::Stretch);
}

[[vui::compose]]
auto proxy_list(NetworkSnapshotRef snapshot, SettingsSnapshotRef settings, NetworkActions send,
                const mat::Theme& theme) -> cx::Element {
    auto body =
        cx::elements({ network_label(settings_text::proxy_assignment_help().as_str(), theme) });
    if (snapshot->is_empty()) {
        body.push(network_label(window_text::network_no_proxies().as_str(), theme));
    } else {
        body.push(network_label(settings_text::proxies().as_str(), theme, true));
        const auto       providers = provider_rows(settings);
        const auto       count     = Index(snapshot->len().to_primitive());
        const auto       colors    = settings_item_colors(theme);
        Vec<cx::Element> rows;
        for (Index i {}; i < count; ++i) {
            const auto& proxy = (*snapshot.get())[usize(i)];
            usize       assigned {};
            for (const auto* provider : providers)
                if (contains(proxy.provider_ids, provider->id)) ++assigned;
            auto supporting = settings_text::proxy_endpoint_provider_count(
                proxy.display_url.as_str(),
                i64(static_cast<rstd::int64_t>(assigned.to_primitive())));
            rows.push(mat::list_item({
                                         .headline   = proxy.name.clone(),
                                         .supporting = rstd::move(supporting),
                                         .on_click   = network_click(
                                             send, { NetworkAction::BeginEdit, proxy.id }),
                                         .segment = mat::list_item_segment(i, count),
                                         .colors  = Some(mat::ListItemColors(colors)),
                                     })
                          .key(cx::Key { Serial(proxy.id) }));
        }
        body.push(cx::column({ .gap = mat::list_item_segment_gap() }, rstd::move(rows)));
    }
    return cx::column({ .gap = 12 }, rstd::move(body));
}

[[vui::compose]]
auto proxy_form(NetworkSnapshotRef snapshot, ProxyDraftRef draft, SettingsSnapshotRef settings,
                NetworkActions send, const mat::Theme& theme) -> cx::Element {
    auto       body      = cx::elements({
        network_label(settings_text::proxy().as_str(), theme, true),
        proxy_input(draft->name, settings_text::proxy_name(), draft->name_error),
        proxy_input(draft->url, settings_text::proxy_url(), draft->url_error),
        network_label(window_text::network_proxy_example().as_str(), theme),
        network_label(settings_text::proxy_providers().as_str(), theme, true),
        network_label(settings_text::proxy_provider_help().as_str(), theme),
    });
    const auto providers = provider_rows(settings);
    if (providers.is_empty()) {
        body.push(network_label(settings_text::proxy_provider_empty().as_str(), theme));
    } else {
        const auto       count  = Index(providers.len().to_primitive());
        const auto       colors = settings_item_colors(theme);
        Vec<cx::Element> rows;
        for (Index i {}; i < count; ++i) {
            const auto& provider   = *providers[usize(i)];
            const auto* current    = assigned_to(*snapshot.get(), provider.id);
            const auto  checked    = contains(draft->provider_ids, provider.id);
            auto        supporting = current ? settings_text::proxy_current(current->name.as_str())
                                             : settings_text::proxy_direct_connection();
            rows.push(mat::toggleable_list_item(
                          {
                              .headline          = provider.name.clone(),
                              .supporting        = supporting.clone(),
                              .state_description = rstd::move(supporting),
                              .checked           = checked,
                              .on_change =
                                  [send, id = provider.id](bool selected) {
                                      send({ NetworkAction::SetProvider, id, selected });
                                  },
                              .segment = mat::list_item_segment(i, count),
                              .colors  = Some(mat::ListItemColors(colors)),
                              .trailing =
                                  [checked] {
                                      return mat::checkbox({ .checked = checked });
                                  },
                          })
                          .key(cx::Key { Serial(provider.id) }));
        }
        body.push(cx::column({ .gap = mat::list_item_segment_gap() }, rstd::move(rows)));
    }
    return cx::column({ .gap = 12 }, rstd::move(body));
}

[[vui::compose]]
auto network_button(String label, NetworkActions send, NetworkAction action, bool enabled = true)
    -> cx::Element {
    return mat::button({
        .label    = rstd::move(label),
        .on_click = network_click(send, { action }),
        .enabled  = enabled,
        .variant  = mat::ButtonVariant::Text,
    });
}
} // namespace

export [[vui::compose]]
auto network_settings_title(const preview::NetworkPreview& state) -> String {
    const auto draft = state.draft();
    if (! draft) return settings_text::network();
    return draft->proxy ? settings_text::proxy_edit_title() : settings_text::proxy_add_title();
}

export auto network_settings_back_action(const preview::NetworkPreview& state, NetworkActions send,
                                         mat::ClickAction leave_network) -> mat::ClickAction {
    if (! state.draft()) return leave_network;
    return network_click(send, { NetworkAction::Back });
}

export [[vui::compose]]
auto network_settings_actions(const preview::NetworkPreview& state, NetworkActions send)
    -> cx::Element {
    const auto draft = state.draft();
    if (! draft)
        return network_button(settings_text::proxy_add_action(), send, NetworkAction::BeginAdd);

    const auto name_state = cx::snapshot(draft->name.value());
    const auto url_state  = cx::snapshot(draft->url.value());
    const auto name       = *name_state.value().text.text();
    const auto url        = *url_state.value().text.text();
    const bool changed    = state.has_changes(name, url);
    const bool save       = changed && ! name.trim().is_empty() && ! url.trim().is_empty();

    auto buttons =
        cx::elements({ network_button(window_text::reset(), send, NetworkAction::Reset, changed) });
    if (draft->proxy)
        buttons.push(network_button(window_text::delete_action(), send, NetworkAction::Delete));
    buttons.push(network_button(window_text::save(), send, NetworkAction::Save, save));
    return cx::row(rstd::move(buttons));
}

export [[vui::compose]]
auto network_settings_view(const preview::NetworkPreview& state, SettingsSnapshotRef settings,
                           NetworkActions send, vui::Size viewport) -> cx::Element {
    if (viewport.width <= 0 || viewport.height <= 0) return {};
    const auto theme = mat::current_theme();
    const auto draft = state.draft();
    auto       body  = draft ? proxy_form(state.snapshot(), draft, settings, send, theme)
                             : proxy_list(state.snapshot(), settings, send, theme);
    const auto width = rstd::cmp::min(settings_max_width, viewport.width);
    auto content = cx::column({ .modifier = cx::Modifier {}.width(width).padding(settings_inset) },
                              { rstd::move(body) })
                       .align_x(Alignment::Center);
    return cx::scroll_view(rstd::move(content), { .motion = { .enabled = true } })
        .key(cx::Key { ! draft        ? "proxy-list"_str
                       : draft->proxy ? "proxy-edit"_str
                                      : "proxy-add"_str })
        .modifier(cx::Modifier {}.size(viewport));
}
} // namespace qcm::vui_ui
