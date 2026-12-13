export module qcm.vui_ui:backend.provider_admin;
import :icons.svg_icon;
import :memory;
import qcm.protocol.wire;
import rstd;
import rstd.json;
import rstd.serde;
import vui.svg;

using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::rc::Rc;
using rstd::string::SmallStr;

namespace wire = qcm::protocol::wire;

export namespace qcm::vui_ui
{
enum class ProviderAuthMethod
{
    Username,
    Phone,
    Email,
    Qr
};

struct ProviderKind {
    String                    name;
    bool                      server_url {};
    Vec<ProviderAuthMethod>   auth;
    Option<vui::svg::Picture> icon;
};

using ProviderKinds = Rc<const Vec<ProviderKind>>;

auto provider_kind_icon(const ProviderKinds& kinds, ref<str> type) -> Option<vui::svg::Picture> {
    if (kinds)
        for (const auto& kind : kinds->as_slice())
            if (kind.name.as_str() == type)
                return kind.icon ? Some(vui::svg::Picture(*kind.icon)) : None();
    return None();
}

struct ProviderAccount {
    Option<ProviderAuthMethod> method;
    String                     server, identity;

    auto clone() const -> ProviderAccount { return { method, server.clone(), identity.clone() }; }
};

enum class [[pmacro::derive("serde::derive"),
             pmacro::helper("serde::derive", string_enum)]] ProviderSettingKind
{
    Boolean [[pmacro::helper("serde::derive", rename("boolean"))]],
    Choice [[pmacro::helper("serde::derive", rename("choice"))]],
    Integer [[pmacro::helper("serde::derive", rename("integer"))]],
    Text [[pmacro::helper("serde::derive", rename("text"))]],
};

struct [[pmacro::derive("serde::derive"), pmacro::helper("serde::derive", ignore_unknown)]]
ProviderSettingOption {
    String            name;
    rstd::json::Value value;
};

struct [[pmacro::derive("serde::derive"), pmacro::helper("serde::derive", ignore_unknown)]]
ProviderSettingCondition {
    String            key;
    rstd::json::Value value;
};

struct [[pmacro::derive("serde::derive"), pmacro::helper("serde::derive", ignore_unknown)]]
ProviderSettingField {
    String key;
    String name;
    [[pmacro::helper("serde::derive", default)]]
    String group;
    [[pmacro::helper("serde::derive", default)]]
    String              description;
    ProviderSettingKind kind;
    [[pmacro::helper("serde::derive", default)]]
    Vec<ProviderSettingOption> options;
    [[pmacro::helper("serde::derive", default)]]
    Option<ProviderSettingCondition> enabled_when;
};

struct ProviderSettingsData {
    u64                       revision {};
    Vec<ProviderSettingField> fields;
    rstd::json::Map           values;
};

enum class ProviderAuthOutcome
{
    Ok,
    Failed,
    QrExpired,
    QrWaitScan,
    QrWaitConfirm,
    WrongPassword,
    NoSuchUsername,
    NoSuchPhone,
    NoSuchEmail
};

struct ProviderAuthResult {
    ProviderAuthOutcome                           outcome;
    String                                        message, name, avatar_url;
    rstd::collections::BTreeMap<String, SmallStr> field_errors;
};

struct ProviderQr {
    String key, url;
};

struct ProviderAdminRequest {
    wire::E_MessageType             type;
    wire::M_QcmMessage::C_o_payload payload;
};
} // namespace qcm::vui_ui

namespace qcm::vui_ui
{
namespace
{
namespace model = wire::p_model;
using Message   = wire::E_MessageType;
using Payload   = wire::M_QcmMessage::C_o_payload;

auto provider_id(i64 id) -> Option<WireBox<wire::p_id::M_ProviderId>> {
    auto value     = make_wire_box<wire::p_id::M_ProviderId>();
    value->f_value = id;
    return Some(rstd::move(value));
}

auto auth_info(const ProviderAccount& account, ref<str> secret) -> WireBox<model::M_AuthInfo> {
    using Method = model::M_AuthInfo::C_o_method;

    auto info          = make_wire_box<model::M_AuthInfo>();
    info->f_server_url = wire_text(account.server.as_str());
    if (! account.method) return info;

    switch (*account.method) {
    case ProviderAuthMethod::Username: {
        auto auth        = make_wire_box<model::M_UsernameAuth>();
        auth->f_username = wire_text(account.identity.as_str());
        auth->f_pw       = wire_text(secret);
        info->o_method   = Some(Method::make_username(rstd::move(auth)));
        break;
    }
    case ProviderAuthMethod::Phone: {
        auto auth      = make_wire_box<model::M_PhoneAuth>();
        auth->f_phone  = wire_text(account.identity.as_str());
        auth->f_pw     = wire_text(secret);
        info->o_method = Some(Method::make_phone(rstd::move(auth)));
        break;
    }
    case ProviderAuthMethod::Email: {
        auto auth      = make_wire_box<model::M_EmailAuth>();
        auth->f_email  = wire_text(account.identity.as_str());
        auth->f_pw     = wire_text(secret);
        info->o_method = Some(Method::make_email(rstd::move(auth)));
        break;
    }
    case ProviderAuthMethod::Qr: {
        auto auth      = make_wire_box<model::M_QrAuth>();
        auth->f_key    = wire_text(secret);
        info->o_method = Some(Method::make_qr(rstd::move(auth)));
        break;
    }
    }
    return info;
}

auto response_ok(const wire::M_Rsp& response) -> bool {
    return response.f_code == i32(int(wire::E_ErrorCode::v_ERROR_CODE_OK));
}

auto response_error(const wire::M_Rsp& response) -> String {
    if (! response.f_message.is_empty()) return String::make(response.f_message.as_str());
    return rstd::format("Provider response code {}", response.f_code);
}

auto unexpected_response(const wire::M_QcmMessage& message, ref<str> expected) -> String {
    const auto& payload = message.o_payload;
    if (payload && payload->is_rsp() && ! response_ok(*payload->as_rsp()))
        return response_error(*payload->as_rsp());
    return rstd::format("Expected {} payload", expected);
}

auto auth_result(i32 code, ref<str> message) -> ProviderAuthResult {
    using Code    = model::E_AuthResult;
    using Outcome = ProviderAuthOutcome;

    ProviderAuthResult result { .outcome = Outcome::Failed, .message = String::make(message) };
    switch (static_cast<Code>(code.to_primitive())) {
    case Code::v_Ok: result.outcome = Outcome::Ok; break;
    case Code::v_QrExpired: result.outcome = Outcome::QrExpired; break;
    case Code::v_QrWaitScan: result.outcome = Outcome::QrWaitScan; break;
    case Code::v_QrWaitComform: result.outcome = Outcome::QrWaitConfirm; break;
    case Code::v_WrongPassword: result.outcome = Outcome::WrongPassword; break;
    case Code::v_NoSuchUsername: result.outcome = Outcome::NoSuchUsername; break;
    case Code::v_NoSuchPhone: result.outcome = Outcome::NoSuchPhone; break;
    case Code::v_NoSuchEmail: result.outcome = Outcome::NoSuchEmail; break;
    default: break;
    }
    return result;
}
} // namespace

export auto provider_kind(const wire::p_model::M_ProviderMeta& meta) -> ProviderKind {
    using Type   = model::E_AuthType;
    using Method = ProviderAuthMethod;

    ProviderKind kind { .name       = String::make(meta.f_type_name.as_str()),
                        .server_url = meta.f_has_server_url,
                        .icon       = prepare_svg_icon(meta.f_svg.as_str().as_bytes()) };
    for (auto type : meta.f_auth_types.as_slice()) {
        switch (static_cast<Type>(type.to_primitive())) {
        case Type::v_AUTH_TYPE_USERNAME_AUTH: kind.auth.push(Method::Username); break;
        case Type::v_AUTH_TYPE_PHONE_AUTH: kind.auth.push(Method::Phone); break;
        case Type::v_AUTH_TYPE_EMAIL_AUTH: kind.auth.push(Method::Email); break;
        case Type::v_AUTH_TYPE_QR_AUTH: kind.auth.push(Method::Qr); break;
        default: break;
        }
    }
    return kind;
}

export auto provider_account(const wire::p_model::M_AuthInfo& info) -> ProviderAccount {
    using Method = ProviderAuthMethod;

    ProviderAccount account { .server = String::make(info.f_server_url.as_str()) };
    const auto&     method = info.o_method;
    if (! method) return account;
    if (method->is_username()) {
        account.method   = Some(Method::Username);
        account.identity = String::make(method->as_username()->f_username.as_str());
    } else if (method->is_phone()) {
        account.method   = Some(Method::Phone);
        account.identity = String::make(method->as_phone()->f_phone.as_str());
    } else if (method->is_email()) {
        account.method   = Some(Method::Email);
        account.identity = String::make(method->as_email()->f_email.as_str());
    } else if (method->is_qr()) {
        account.method = Some(Method::Qr);
    }
    return account;
}

export auto provider_metas_request() -> ProviderAdminRequest {
    return { Message::v_GET_PROVIDER_METAS_REQ,
             Payload::make_get_provider_metas_req(make_wire_box<wire::M_GetProviderMetasReq>()) };
}

export auto provider_settings_request(i64 id) -> ProviderAdminRequest {
    auto request           = make_wire_box<wire::M_GetProviderSettingsReq>();
    request->f_provider_id = provider_id(id);
    return { Message::v_GET_PROVIDER_SETTINGS_REQ,
             Payload::make_get_provider_settings_req(rstd::move(request)) };
}

export auto create_tmp_provider_request(ref<str> type, i64 network_provider = {})
    -> ProviderAdminRequest {
    auto request         = make_wire_box<wire::M_CreateTmpProviderReq>();
    request->f_type_name = wire_text(type);
    if (network_provider > i64()) request->f_network_provider_id = provider_id(network_provider);
    return { Message::v_CREATE_TMP_PROVIDER_REQ,
             Payload::make_create_tmp_provider_req(rstd::move(request)) };
}

export auto delete_tmp_provider_request(ref<str> key) -> ProviderAdminRequest {
    auto request   = make_wire_box<wire::M_DeleteTmpProviderReq>();
    request->f_key = wire_text(key);
    return { Message::v_DELETE_TMP_PROVIDER_REQ,
             Payload::make_delete_tmp_provider_req(rstd::move(request)) };
}

export auto provider_qr_request(ref<str> tmp) -> ProviderAdminRequest {
    auto request            = make_wire_box<wire::M_QrAuthUrlReq>();
    request->f_tmp_provider = wire_text(tmp);
    return { Message::v_QR_AUTH_URL_REQ, Payload::make_qr_auth_url_req(rstd::move(request)) };
}

export auto provider_auth_request(ref<str> tmp, const ProviderAccount& account,
                                  ref<str> secret_or_qr) -> ProviderAdminRequest {
    auto request            = make_wire_box<wire::M_AuthProviderReq>();
    request->f_tmp_provider = wire_text(tmp);
    request->f_auth_info    = Some(auth_info(account, secret_or_qr));
    return { Message::v_AUTH_PROVIDER_REQ, Payload::make_auth_provider_req(rstd::move(request)) };
}

export auto provider_add_request(ref<str> tmp, ref<str> name) -> ProviderAdminRequest {
    auto request            = make_wire_box<wire::M_AddProviderReq>();
    request->f_tmp_provider = wire_text(tmp);
    request->f_name         = wire_text(name);
    return { Message::v_ADD_PROVIDER_REQ, Payload::make_add_provider_req(rstd::move(request)) };
}

export auto provider_update_request(i64 id, ref<str> name, ref<str> temporary,
                                    const ProviderAccount* account, ref<str> password,
                                    const rstd::json::Map& values, u64 revision)
    -> Result<ProviderAdminRequest, String> {
    const bool authenticate = temporary->is_empty() && account;
    if (authenticate && account->method && *account->method == ProviderAuthMethod::Qr)
        return Err("QR updates require an authenticated temporary provider"_Str);

    auto settings = rstd::json::encode(values);
    if (settings.is_err()) return Err("Could not encode provider settings"_Str);

    auto request                 = make_wire_box<wire::M_UpdateProviderReq>();
    request->f_provider_id       = provider_id(id);
    request->f_name              = wire_text(name);
    request->f_tmp_provider      = wire_text(temporary);
    request->f_settings_json     = wire_text(settings->as_str());
    request->f_settings_revision = revision;
    if (authenticate) request->f_auth_info = Some(auth_info(*account, password));
    return Ok(ProviderAdminRequest { Message::v_UPDATE_PROVIDER_REQ,
                                     Payload::make_update_provider_req(rstd::move(request)) });
}

export auto delete_provider_request(i64 id) -> ProviderAdminRequest {
    auto request           = make_wire_box<wire::M_DeleteProviderReq>();
    request->f_provider_id = provider_id(id);
    return { Message::v_DELETE_PROVIDER_REQ,
             Payload::make_delete_provider_req(rstd::move(request)) };
}

export auto project_provider_metas(const wire::M_QcmMessage& message)
    -> Result<Vec<ProviderKind>, String> {
    const auto& payload = message.o_payload;
    if (! payload || ! payload->is_get_provider_metas_rsp())
        return Err(unexpected_response(message, "GetProviderMetasRsp"_str));

    const auto&       metas = payload->as_get_provider_metas_rsp()->f_metas;
    Vec<ProviderKind> kinds;
    kinds.reserve(metas.len());
    for (const auto& meta : metas.as_slice()) kinds.push(provider_kind(*meta));
    return Ok(rstd::move(kinds));
}

export auto project_provider_settings(const wire::M_QcmMessage& message)
    -> Result<ProviderSettingsData, String> {
    const auto& payload = message.o_payload;
    if (! payload || ! payload->is_get_provider_settings_rsp())
        return Err(unexpected_response(message, "GetProviderSettingsRsp"_str));

    const auto& response = *payload->as_get_provider_settings_rsp();
    auto        fields =
        rstd::json::decode<Vec<ProviderSettingField>>(response.f_definition_json.as_str());
    if (fields.is_err()) return Err("Invalid provider settings definition"_Str);
    auto values = rstd::json::decode<rstd::json::Map>(response.f_values_json.as_str());
    if (values.is_err()) return Err("Invalid provider settings values"_Str);
    return Ok(ProviderSettingsData {
        response.f_revision, rstd::move(fields).unwrap(), rstd::move(values).unwrap() });
}

export auto project_tmp_provider(const wire::M_QcmMessage& message) -> Result<String, String> {
    const auto& payload = message.o_payload;
    if (! payload || ! payload->is_create_tmp_provider_rsp())
        return Err(unexpected_response(message, "CreateTmpProviderRsp"_str));
    return Ok(String::make(payload->as_create_tmp_provider_rsp()->f_key.as_str()));
}

export auto project_provider_qr(const wire::M_QcmMessage& message) -> Result<ProviderQr, String> {
    const auto& payload = message.o_payload;
    if (! payload || ! payload->is_qr_auth_url_rsp())
        return Err(unexpected_response(message, "QrAuthUrlRsp"_str));

    const auto& response = *payload->as_qr_auth_url_rsp();
    if (response.f_key.is_empty() || response.f_url.is_empty())
        return Err("Provider returned an incomplete QR challenge"_Str);
    return Ok(ProviderQr { String::make(response.f_key.as_str()),
                           String::make(response.f_url.as_str()) });
}

export auto project_provider_auth(const wire::M_QcmMessage& message)
    -> Result<ProviderAuthResult, String> {
    const auto& payload = message.o_payload;
    if (payload && payload->is_auth_provider_rsp()) {
        const auto& response = *payload->as_auth_provider_rsp();
        auto        result   = auth_result(response.f_code, response.f_message.as_str());
        result.name          = String::make(response.f_qr_name.as_str());
        result.avatar_url    = String::make(response.f_qr_avatar_url.as_str());
        return Ok(rstd::move(result));
    }
    if (payload && payload->is_update_provider_rsp()) {
        const auto& response = *payload->as_update_provider_rsp();
        auto        result   = auth_result(response.f_code, response.f_message.as_str());
        for (auto field : response.f_field_errors.iter())
            result.field_errors.insert(String::make(rstd::get<0>(field)->as_str()),
                                       store_text(rstd::get<1>(field)->as_str()));
        return Ok(rstd::move(result));
    }
    return Err(unexpected_response(message, "AuthProviderRsp or UpdateProviderRsp"_str));
}

export auto project_provider_write(const wire::M_QcmMessage& message) -> Result<empty, String> {
    const auto& payload = message.o_payload;
    if (! payload || ! payload->is_rsp()) return Err("Expected Rsp payload"_Str);
    const auto& response = *payload->as_rsp();
    if (! response_ok(response)) return Err(response_error(response));
    return Ok(empty {});
}
} // namespace qcm::vui_ui
