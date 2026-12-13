module;
#include <rstd/enum.hpp>
export module qcm.backend:protocol.provider;
export import :protocol.types;
export import :provider.registry;
export import :model.subtitle;
export import :model.radio;
export import rstd;
import qcm.protocol.wire;
using qcm::protocol::make_wire_box;
using qcm::protocol::make_wire_text;
using qcm::protocol::make_wire_values;
using qcm::protocol::WireBox;
using namespace rstd::prelude;

export namespace qcm::backend::protocol
{
using WireQueueConfiguration = decltype(p_qcm::p_msg::p_model::M_QueueSession::f_configuration);

auto encode_queue_configuration(const QueueConfiguration& value) -> WireQueueConfiguration {
    WireQueueConfiguration result;
    for (auto entry : value.iter())
        (void)result.insert(make_wire_text(entry.get<0>()->as_str()),
                            make_wire_text(entry.get<1>()->as_str()));
    return result;
}

auto decode_queue_configuration(const WireQueueConfiguration& value) -> QueueConfiguration {
    QueueConfiguration result;
    for (auto entry : value.iter())
        (void)result.insert(String::make(entry.get<0>()->as_str()),
                            String::make(entry.get<1>()->as_str()));
    return result;
}
} // namespace qcm::backend::protocol

namespace qcm::backend::protocol
{
auto auth_string(ref<str> value) -> String { return String::make(value); }

template<class T>
auto auth_method(T& method) -> AuthMethod {
    RSTD_MATCH(method) {
        RSTD_CASE_PAYLOAD(username, value) {
            return AuthMethod::Username(auth_string(value->f_username), auth_string(value->f_pw));
        }
        RSTD_CASE_PAYLOAD(phone, value) {
            return AuthMethod::Phone(auth_string(value->f_phone), auth_string(value->f_pw));
        }
        RSTD_CASE_PAYLOAD(email, value) {
            return AuthMethod::Email(auth_string(value->f_email), auth_string(value->f_pw));
        }
        RSTD_CASE_PAYLOAD(qr, value) { return AuthMethod::Qr(auth_string(value->f_key)); }
    }
}
} // namespace qcm::backend::protocol

export namespace rstd
{
template<>
struct Impl<convert::From<p_qcm::p_msg::p_model::M_AuthInfo::C_o_method>,
            qcm::backend::AuthMethod> {
    static auto from(p_qcm::p_msg::p_model::M_AuthInfo::C_o_method value)
        -> qcm::backend::AuthMethod {
        return qcm::backend::protocol::auth_method(value);
    }
};

template<>
struct Impl<convert::From<qcm::backend::AuthMethod>,
            p_qcm::p_msg::p_model::M_AuthInfo::C_o_method> {
    static auto from(qcm::backend::AuthMethod value)
        -> p_qcm::p_msg::p_model::M_AuthInfo::C_o_method {
        using Method = p_qcm::p_msg::p_model::M_AuthInfo::C_o_method;
        RSTD_MATCH(value) {
            RSTD_CASE(Username, username, pw) {
                auto auth        = make_wire_box<p_qcm::p_msg::p_model::M_UsernameAuth>();
                auth->f_username = make_wire_text(username);
                auth->f_pw       = make_wire_text(pw);
                return Method::make_username(rstd::move(auth));
            }
            RSTD_CASE(Phone, phone, pw) {
                auto auth     = make_wire_box<p_qcm::p_msg::p_model::M_PhoneAuth>();
                auth->f_phone = make_wire_text(phone);
                auth->f_pw    = make_wire_text(pw);
                return Method::make_phone(rstd::move(auth));
            }
            RSTD_CASE(Email, email, pw) {
                auto auth     = make_wire_box<p_qcm::p_msg::p_model::M_EmailAuth>();
                auth->f_email = make_wire_text(email);
                auth->f_pw    = make_wire_text(pw);
                return Method::make_email(rstd::move(auth));
            }
            RSTD_CASE(Qr, key) {
                auto auth   = make_wire_box<p_qcm::p_msg::p_model::M_QrAuth>();
                auth->f_key = make_wire_text(key);
                return Method::make_qr(rstd::move(auth));
            }
        }
    }
};

template<>
struct Impl<convert::From<WireBox<p_qcm::p_msg::p_model::M_AuthInfo>>, qcm::backend::AuthInput> {
    static auto from(WireBox<p_qcm::p_msg::p_model::M_AuthInfo> value) -> qcm::backend::AuthInput {
        qcm::backend::AuthInput result { String::make(value->f_server_url.as_str()), None() };
        if (value->o_method.is_some())
            result.method =
                Some(rstd::into<qcm::backend::AuthMethod>(rstd::move(*value->o_method)));
        return result;
    }
};

template<>
struct Impl<convert::From<ref<p_qcm::p_msg::p_model::M_AuthInfo>>, qcm::backend::AuthInput> {
    static auto from(ref<p_qcm::p_msg::p_model::M_AuthInfo> value) -> qcm::backend::AuthInput {
        qcm::backend::AuthInput result { String::make(value->f_server_url.as_str()), None() };
        if (value->o_method.is_some())
            result.method = Some(qcm::backend::protocol::auth_method(*value->o_method));
        return result;
    }
};

template<>
struct Impl<convert::From<qcm::backend::AuthInput>, WireBox<p_qcm::p_msg::p_model::M_AuthInfo>> {
    static auto from(qcm::backend::AuthInput value) -> WireBox<p_qcm::p_msg::p_model::M_AuthInfo> {
        auto result          = make_wire_box<p_qcm::p_msg::p_model::M_AuthInfo>();
        result->f_server_url = make_wire_text(value.server_url);
        if (value.method.is_some())
            result->o_method = Some(rstd::into<p_qcm::p_msg::p_model::M_AuthInfo::C_o_method>(
                rstd::move(*value.method)));
        return result;
    }
};

template<>
struct Impl<convert::From<qcm::backend::AuthOutcome>, p_qcm::p_msg::p_model::E_AuthResult> {
    static auto from(qcm::backend::AuthOutcome value) -> p_qcm::p_msg::p_model::E_AuthResult {
        using Code = p_qcm::p_msg::p_model::E_AuthResult;
        RSTD_MATCH(value) {
            RSTD_CASE(Ok) { return Code::v_Ok; }
            RSTD_CASE(Failed) { return Code::v_Failed; }
            RSTD_CASE(WrongPassword) { return Code::v_WrongPassword; }
            RSTD_CASE(NoSuchUsername) { return Code::v_NoSuchUsername; }
            RSTD_CASE(NoSuchEmail) { return Code::v_NoSuchEmail; }
            RSTD_CASE(NoSuchPhone) { return Code::v_NoSuchPhone; }
            RSTD_CASE(QrExpired) { return Code::v_QrExpired; }
            RSTD_CASE(QrWaitScan) { return Code::v_QrWaitScan; }
            RSTD_CASE(QrWaitComform) { return Code::v_QrWaitComform; }
        }
    }
};

template<>
struct Impl<convert::From<qcm::backend::AuthOutcome>, WireBox<p_qcm::p_msg::M_AuthProviderRsp>> {
    static auto from(qcm::backend::AuthOutcome value) -> WireBox<p_qcm::p_msg::M_AuthProviderRsp> {
        auto result = make_wire_box<p_qcm::p_msg::M_AuthProviderRsp>();
        RSTD_MATCH(value) {
            RSTD_CASE(Failed, message) { result->f_message = make_wire_text(message); }
            RSTD_CASE(QrWaitComform, name, avatar_url, message) {
                result->f_message       = make_wire_text(message);
                result->f_qr_name       = make_wire_text(name);
                result->f_qr_avatar_url = make_wire_text(avatar_url);
            }
            RSTD_CASE_DEFAULT { break; }
        }
        result->f_code = i32(
            static_cast<int>(rstd::into<p_qcm::p_msg::p_model::E_AuthResult>(rstd::move(value))));
        return result;
    }
};

template<>
struct Impl<convert::From<qcm::backend::AuthOutcome>, WireBox<p_qcm::p_msg::M_UpdateProviderRsp>> {
    static auto from(qcm::backend::AuthOutcome value)
        -> WireBox<p_qcm::p_msg::M_UpdateProviderRsp> {
        auto result = make_wire_box<p_qcm::p_msg::M_UpdateProviderRsp>();
        if (value.is_Failed()) result->f_message = make_wire_text(value.as_Failed().message);
        result->f_code = i32(
            static_cast<int>(rstd::into<p_qcm::p_msg::p_model::E_AuthResult>(rstd::move(value))));
        return result;
    }
};

template<>
struct Impl<convert::From<ref<qcm::backend::ProviderMetaInfo>>,
            WireBox<p_qcm::p_msg::p_model::M_ProviderMeta>> {
    static auto from(ref<qcm::backend::ProviderMetaInfo> value)
        -> WireBox<p_qcm::p_msg::p_model::M_ProviderMeta> {
        auto result              = make_wire_box<p_qcm::p_msg::p_model::M_ProviderMeta>();
        result->f_type_name      = make_wire_text(value->type_name);
        result->f_svg            = make_wire_text(value->svg);
        result->f_mutable        = value->is_mutable;
        result->f_is_script      = value->is_script;
        result->f_has_server_url = value->has_server_url;
        result->f_auth_types     = make_wire_values(value->auth_types.as_slice());
        return result;
    }
};

template<>
struct Impl<convert::From<qcm::backend::SubtitleData>, WireBox<p_qcm::p_msg::p_model::M_Subtitle>> {
    static auto from(qcm::backend::SubtitleData value)
        -> WireBox<p_qcm::p_msg::p_model::M_Subtitle> {
        auto result = make_wire_box<p_qcm::p_msg::p_model::M_Subtitle>();
        for (auto& item : value.items) {
            auto subtitle     = make_wire_box<p_qcm::p_msg::p_model::M_SubtitleItem>();
            subtitle->f_start = item.start.unwrap_or(i64(-1));
            subtitle->f_end   = item.end.unwrap_or(i64(-1));
            subtitle->f_text  = make_wire_text(item.text).unwrap_or(rstd::string::SmallStr {});
            result->f_items.push(rstd::move(subtitle));
        }
        return result;
    }
};

template<>
struct Impl<convert::From<qcm::backend::RadioConfigOption>,
            WireBox<p_qcm::p_msg::p_model::M_QueueConfigOption>> {
    static auto from(qcm::backend::RadioConfigOption value)
        -> WireBox<p_qcm::p_msg::p_model::M_QueueConfigOption> {
        auto result           = make_wire_box<p_qcm::p_msg::p_model::M_QueueConfigOption>();
        result->f_value       = make_wire_text(value.value);
        result->f_name        = make_wire_text(value.name);
        result->f_description = make_wire_text(value.description);
        return result;
    }
};

template<>
struct Impl<convert::From<qcm::backend::RadioConfigField>,
            WireBox<p_qcm::p_msg::p_model::M_QueueConfigField>> {
    static auto from(qcm::backend::RadioConfigField value)
        -> WireBox<p_qcm::p_msg::p_model::M_QueueConfigField> {
        auto result           = make_wire_box<p_qcm::p_msg::p_model::M_QueueConfigField>();
        result->f_key         = make_wire_text(value.key);
        result->f_name        = make_wire_text(value.name);
        result->f_description = make_wire_text(value.description);
        result->f_value       = make_wire_text(value.value);
        for (auto& option : value.options)
            result->f_options.push(rstd::into<WireBox<p_qcm::p_msg::p_model::M_QueueConfigOption>>(
                rstd::move(option)));
        return result;
    }
};
} // namespace rstd
