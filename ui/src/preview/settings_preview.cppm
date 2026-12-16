export module qcm.vui_ui:preview.settings_preview;
import :settings;
import rstd;
import vui;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace qcm::vui_ui::preview
{
namespace
{
constexpr SettingsId preview_type = 1;
constexpr SettingsId library_name = 1;
constexpr SettingsId scan_music   = 2;
constexpr SettingsId quality      = 3;
constexpr SettingsId original     = 1;
constexpr SettingsId standard     = 2;

struct ProviderValues {
    SettingsId id {};
    String     name, server, library;
    bool       scan { true };
    SettingsId quality_option { original };

    auto clone() const -> ProviderValues {
        return { id, name.clone(), server.clone(), library.clone(), scan, quality_option };
    }
};

auto provider_type() -> ProviderTypeSettingsRef {
    auto type              = rstd::rc::make_rc<ProviderTypeSettings>();
    type.get()->id         = preview_type;
    type.get()->name       = "Preview Music Provider"_Str;
    type.get()->server_url = true;
    type.get()->fields.push({ .id    = library_name,
                              .kind  = ProviderFieldKind::Text,
                              .group = "Library"_Str,
                              .label = "Library name"_Str });
    type.get()->fields.push({ .id    = scan_music,
                              .kind  = ProviderFieldKind::Boolean,
                              .group = "Library"_Str,
                              .label = "Scan on startup"_Str });
    Vec<ProviderFieldOption> options;
    options.push({ original, "Original"_Str });
    options.push({ standard, "Standard"_Str });
    type.get()->fields.push({ .id      = quality,
                              .kind    = ProviderFieldKind::Option,
                              .group   = "Audio"_Str,
                              .label   = "Streaming quality"_Str,
                              .options = rstd::move(options) });
    return type.to_const();
}

auto new_draft(ProviderTypeSettingsRef type, const ProviderValues& values, bool editing)
    -> ProviderDraftRef {
    Vec<ProviderFieldDraft> fields;
    fields.push({ .id   = library_name,
                  .text = Some(vui::TextEdit::create(values.library.as_str()).unwrap()) });
    fields.push({ .id = scan_music, .checked = values.scan });
    fields.push({ .id = quality, .selected_option = values.quality_option });
    return rstd::rc::make_rc<ProviderDraft>(
               ProviderDraft {
                   .provider   = editing ? Some(SettingsId(values.id)) : None<SettingsId>(),
                   .type       = rstd::move(type),
                   .name       = vui::TextEdit::create(values.name.as_str()).unwrap(),
                   .server_url = Some(vui::TextEdit::create(values.server.as_str()).unwrap()),
                   .fields     = rstd::move(fields),
               })
        .to_const();
}

auto clone_draft(const ProviderDraft& draft) -> ProviderDraft {
    ProviderDraft next {
        .provider   = draft.provider,
        .type       = draft.type,
        .name       = draft.name.clone(),
        .server_url = draft.server_url ? Some(draft.server_url->clone()) : None<vui::TextEdit>(),
        .name_error = draft.name_error.clone(),
        .server_url_error = draft.server_url_error.clone(),
        .auth             = draft.auth,
    };
    for (const auto& field : draft.fields) {
        next.fields.push({ field.id,
                           field.text ? Some(field.text->clone()) : None<vui::TextEdit>(),
                           field.checked,
                           field.selected_option });
    }
    for (const auto& issue : draft.field_errors)
        next.field_errors.push({ issue.id, issue.message.clone() });
    return next;
}

auto committed_text(const vui::TextEdit& edit) -> String {
    auto value = edit.state();
    return value ? String::make(value->text.text()->trim_ascii()) : String {};
}

auto server_error(ref<str> url) -> String {
    if ((url.starts_with("http://"_str) && url.len() > usize(7)) ||
        (url.starts_with("https://"_str) && url.len() > usize(8)))
        return {};
    return "Enter a server URL starting with http:// or https://."_Str;
}
} // namespace
} // namespace qcm::vui_ui::preview

export namespace qcm::vui_ui::preview
{
class SettingsPreview {
public:
    SettingsPreview(): type_(provider_type()) {
        auto items = rstd::rc::make_rc<Vec<ProviderValues>>();
        items.get()->push(
            { 1, "Preview Library"_Str, "https://music.example.invalid"_Str, "Music"_Str });
        applied_ = items.to_const();
        publish();
    }

    auto snapshot() const -> SettingsSnapshotRef { return snapshot_; }
    auto draft() const -> ProviderDraftRef { return draft_; }
    void discard() { draft_ = {}; }

    friend auto operator==(const SettingsPreview& a, const SettingsPreview& b) noexcept -> bool {
        return SettingsSnapshotRef::ptr_eq(a.snapshot_, b.snapshot_) &&
               ProviderDraftRef::ptr_eq(a.draft_, b.draft_);
    }

    auto dispatch(SettingsRoute route, SettingsCommand command) -> Option<SettingsRoute> {
        using enum SettingsRoute;
        switch (command.action) {
        case SettingsAction::OpenCategory:
            if (route != Main || ! is_settings_category(command.route)) return None();
            return Some(SettingsRoute(command.route));
        case SettingsAction::ManageProviders:
            return route == Main ? Some(ProviderManage) : None<SettingsRoute>();
        case SettingsAction::ChooseProviderType:
            return route == ProviderManage ? Some(ProviderAdd) : None<SettingsRoute>();
        case SettingsAction::BeginAdd:
            if (route != ProviderAdd || command.id != type_->id) return None();
            draft_ = new_draft(type_, { .library = "Music"_Str }, false);
            return Some(ProviderSetup);
        case SettingsAction::BeginEdit:
            if (route != ProviderManage) return None();
            for (const auto& item : *applied_.get()) {
                if (item.id != command.id) continue;
                draft_ = new_draft(type_, item, true);
                return Some(ProviderEdit);
            }
            return None();
        case SettingsAction::Back:
            if (is_settings_category(route)) return Some(Main);
            switch (route) {
            case ProviderSetup: draft_ = {}; return Some(ProviderAdd);
            case ProviderEdit: draft_ = {}; return Some(ProviderManage);
            case ProviderAdd: return Some(ProviderManage);
            case ProviderManage: return Some(Main);
            default: return None();
            }
        default: break;
        }

        if (! draft_ || (route != ProviderSetup && route != ProviderEdit) ||
            bool(draft_->provider) != (route == ProviderEdit))
            return None();
        auto next = clone_draft(*draft_.get());
        switch (command.action) {
        case SettingsAction::SetBoolean:
            if (command.id != scan_music) return None();
            for (auto& field : next.fields)
                if (field.id == command.id) field.checked = command.checked;
            break;
        case SettingsAction::SetOption:
            if (command.id != quality || (command.option != original && command.option != standard))
                return None();
            for (auto& field : next.fields)
                if (field.id == command.id) field.selected_option = command.option;
            break;
        case SettingsAction::Connect: {
            const auto url        = committed_text(*next.server_url);
            next.server_url_error = server_error(url.as_str());
            next.auth = next.server_url_error.is_empty() ? ProviderAuthStatus::Failed
                                                         : ProviderAuthStatus::NotLoggedIn;
            break;
        }
        case SettingsAction::Save:
            if (save(next)) {
                draft_ = {};
                return Some(ProviderManage);
            }
            break;
        default: return None();
        }
        draft_ = rstd::rc::make_rc<ProviderDraft>(rstd::move(next)).to_const();
        return None();
    }

private:
    void publish() {
        auto next = rstd::rc::make_rc<SettingsSnapshot>();
        next.get()->types.push(ProviderTypeSettingsRef(type_));
        for (const auto& item : *applied_.get())
            next.get()->providers.push({ item.id, item.name.clone(), type_->name.clone() });
        snapshot_ = next.to_const();
    }

    auto save(ProviderDraft& next) -> bool {
        ProviderValues value { .name   = committed_text(next.name),
                               .server = committed_text(*next.server_url) };
        for (const auto& field : next.fields) {
            if (field.id == library_name && field.text) value.library = committed_text(*field.text);
            if (field.id == scan_music) value.scan = field.checked;
            if (field.id == quality) value.quality_option = field.selected_option;
        }
        next.name_error       = value.name.is_empty() ? "Enter a provider name."_Str : String {};
        next.server_url_error = server_error(value.server.as_str());
        next.field_errors     = {};
        if (value.library.is_empty())
            next.field_errors.push({ library_name, "Enter a library name."_Str });
        if (! next.name_error.is_empty() || ! next.server_url_error.is_empty() ||
            ! next.field_errors.is_empty())
            return false;

        auto items = rstd::rc::make_rc<Vec<ProviderValues>>();
        if (next.provider) {
            value.id = *next.provider;
            for (const auto& item : *applied_.get())
                items.get()->push(item.id == value.id ? value.clone() : item.clone());
        } else {
            value.id = next_id_++;
            for (const auto& item : *applied_.get()) items.get()->push(item.clone());
            items.get()->push(rstd::move(value));
        }
        applied_ = items.to_const();
        publish();
        return true;
    }

    ProviderTypeSettingsRef                 type_;
    rstd::rc::Rc<const Vec<ProviderValues>> applied_;
    SettingsSnapshotRef                     snapshot_;
    ProviderDraftRef                        draft_;
    SettingsId                              next_id_ { 2 };
};
} // namespace qcm::vui_ui::preview
