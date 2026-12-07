#include "CookGatewayWire.h"
#include "CookGatewayMessage.h"
#include "CookHelper.h"
#include "RapidJsonCpp/RapidJsonCppAPI.h"
#include <limits.h>
#include <algorithm>

int32_t CookGatewayWire::authentication(const CookGatewayCall& call, uint32_t operation, uint32_t product, std::vector<uint8_t>& output)
{
    CookGatewayMessage source;
    CookGatewayMessage target;
    const uint8_t* bytes = call.m_body.empty() ? nullptr : call.m_body.data();
    uint32_t size = static_cast<uint32_t>(call.m_body.size());
    NetInterfaceFileControl control = {};
    if (NetInterfaceFile::isControl(call.m_type))
    {
        if (NetInterfaceFile::parseControl(call.m_type, bytes, size, control) != NI_OK)
        {
            return NI_PROTOCOL_ERROR;
        }
        bytes = control.authorization;
        size = control.authorizationSize;
    }
    if (!source.parse(bytes, size))
    {
        return NI_PROTOCOL_ERROR;
    }
    // Only credential fields are relayed. A 512KiB media chunk must never become an Account request.
    const uint32_t fields[] = {ACCOUNT_FIELD_LOGIN,      ACCOUNT_FIELD_PASSWORD, ACCOUNT_FIELD_TOKEN,        ACCOUNT_FIELD_PHONE,
                               ACCOUNT_FIELD_GENERATION, ACCOUNT_FIELD_ORDER_ID, ACCOUNT_FIELD_QUESTION_ID,  ACCOUNT_FIELD_IDEMPOTENCY_KEY,
                               ACCOUNT_FIELD_CHALLENGE,  ACCOUNT_FIELD_CODE,     ACCOUNT_FIELD_AUTHORIZATION,
                               ACCOUNT_FIELD_VERIFICATION, ACCOUNT_FIELD_NEW_PASSWORD};
    for (uint32_t field : fields)
    {
        std::vector<uint8_t> value;
        if (!source.get(field, 4, field == ACCOUNT_FIELD_PASSWORD ? 1024 : 2048, value, true))
        {
            return NI_PROTOCOL_ERROR;
        }
        if (!value.empty() && !target.set(field, 4, value.data(), static_cast<uint32_t>(value.size())))
        {
            return NI_PROTOCOL_ERROR;
        }
        NetInterface::wipe(value.empty() ? nullptr : value.data(), static_cast<uint32_t>(value.size()));
    }
    if (operation == ACCOUNT_ANSWER_QUESTION || operation == ACCOUNT_SEND_SMS)
    {
        const uint32_t field = operation == ACCOUNT_SEND_SMS ? ACCOUNT_FIELD_PURPOSE : ACCOUNT_FIELD_ANSWER;
        int32_t value = 0;
        if (!source.integer(field, value) || !target.setInteger(field, value))
        {
            return NI_PROTOCOL_ERROR;
        }
    }
    if (!target.setInteger(ACCOUNT_FIELD_PRODUCT, static_cast<int32_t>(product)) || !target.encode(output) || output.size() > 8192)
    {
        return NI_PROTOCOL_ERROR;
    }
    return NI_OK;
}

int32_t CookGatewayWire::identity(const uint8_t* bytes, uint32_t size, uint32_t product, CookGatewayIdentity& identity)
{
    identity = CookGatewayIdentity();
    CookGatewayMessage message;
    int32_t result = ACCOUNT_INVALID;
    int32_t responseProduct = 0;
    int64_t expires = 0;
    if (!message.parse(bytes, size) || !message.integer(ACCOUNT_FIELD_RESULT, result) || message.code() != result)
    {
        return ACCOUNT_INVALID;
    }
    if (result != ACCOUNT_OK)
    {
        return result;
    }
    if (!message.integer(ACCOUNT_FIELD_PRODUCT, responseProduct) || static_cast<uint32_t>(responseProduct) != product ||
        !message.string(ACCOUNT_FIELD_USER_ID, identity.m_userId, 128) || identity.m_userId.empty() ||
        !message.string(ACCOUNT_FIELD_LOGIN, identity.m_login, 64) || identity.m_login.empty() ||
        !message.string(ACCOUNT_FIELD_GENERATION, identity.m_generation, 32) || identity.m_generation.size() != 32 ||
        identity.m_generation.find_first_not_of("0123456789abcdef") != std::string::npos ||
        !message.time(ACCOUNT_FIELD_SERVER_UTC, identity.m_serverUtc) || identity.m_serverUtc <= 0 ||
        !message.time(ACCOUNT_FIELD_SESSION_EXPIRES, expires) || expires <= identity.m_serverUtc ||
        !message.time(ACCOUNT_FIELD_VIP_UNTIL, identity.m_vipUntil) || !message.integer(ACCOUNT_FIELD_VIP_LEVEL, identity.m_vipLevel) ||
        identity.m_vipLevel < 0 || identity.m_vipLevel > 100)
    {
        identity = CookGatewayIdentity();
        return ACCOUNT_INVALID;
    }
    identity.m_category = identity.m_vipUntil > identity.m_serverUtc && identity.m_vipLevel > 0 ? COOK_USER_VIP : COOK_USER_NORMAL;
    if (identity.m_category == COOK_USER_NORMAL)
    {
        identity.m_vipLevel = 0;
    }
    identity.m_product = product;
    identity.m_sessionExpires = expires;
    return ACCOUNT_OK;
}

int32_t CookGatewayWire::request(const CookGatewayCall& call, HttpRequest& request)
{
    CookGatewayMessage message;
    std::string uri;
    std::string headers;
    std::vector<uint8_t> body;
    if (call.m_type == NI_FILE_OPEN_DOWNLOAD)
    {
        NetInterfaceFileControl control = {};
        if (NetInterfaceFile::parseControl(call.m_type, call.m_body.data(), static_cast<uint32_t>(call.m_body.size()), control) != NI_OK ||
            !message.setString(COOK_GATEWAY_METHOD, "GET") ||
            !message.setString(COOK_GATEWAY_URI, std::string(reinterpret_cast<const char*>(control.key), control.keySize)))
        {
            return NI_PROTOCOL_ERROR;
        }
    }
    else if (!message.parse(call.m_body.data(), static_cast<uint32_t>(call.m_body.size())))
    {
        return NI_PROTOCOL_ERROR;
    }
    if (!message.string(COOK_GATEWAY_METHOD, request.m_method, 8) || (request.m_method != "GET" && request.m_method != "POST") ||
        !message.string(COOK_GATEWAY_URI, uri, 4096) || uri.compare(0, 5, "/api/") != 0 ||
        uri.find_first_of("\r\n#\\") != std::string::npos || !message.string(COOK_GATEWAY_HEADERS, headers, 8192, true) ||
        !message.get(COOK_GATEWAY_BODY, 5, 786432, body, true))
    {
        return NI_PROTOCOL_ERROR;
    }
    const size_t query = uri.find('?');
    request.m_uri = uri.substr(0, query);
    if (request.m_uri.find("..") != std::string::npos || request.m_uri.find('%') != std::string::npos)
    {
        return NI_PROTOCOL_ERROR;
    }
    request.m_queryString = query == std::string::npos ? "" : uri.substr(query + 1);
    size_t begin = 0;
    while (begin < request.m_queryString.size())
    {
        const size_t end = request.m_queryString.find('&', begin);
        const std::string item = request.m_queryString.substr(begin, end == std::string::npos ? end : end - begin);
        const size_t equals = item.find('=');
        std::string name;
        std::string value;
        if (!decodeQuery(item.substr(0, equals), name) || !decodeQuery(equals == std::string::npos ? "" : item.substr(equals + 1), value) ||
            name.empty() || request.m_query.size() >= 64 || !request.m_query.insert(std::make_pair(name, value)).second)
        {
            return NI_PROTOCOL_ERROR;
        }
        if (end == std::string::npos)
        {
            break;
        }
        begin = end + 1;
    }
    if (!body.empty())
    {
        request.m_body.assign(reinterpret_cast<const char*>(body.data()), body.size());
    }
    request.m_contentLength = body.size();
    request.m_isSsl = true;
    request.m_remoteIp = "authenticated-gateway";
    // Preserve only bounded business headers. Authorization is never adopted from JSON.
    if (!headers.empty())
    {
        RapidJsonDocument document;
        if (!document.parse(headers) || !document.isObject())
        {
            return NI_PROTOCOL_ERROR;
        }
        const char* names[] = {"content-type",  "Content-Type",      "Range",          "X-Cook-Trace-Id",         "X-Cook-Purpose",
                               "X-Cook-Run-Id", "X-Cook-Request-Id", "X-Cook-Attempt", "X-Cook-Request-Begin-Ms", "X-Cook-Queue-Wait-Ms"};
        for (const char* name : names)
        {
            const std::string value = document.getStringOrDefault(name, "");
            if (value.size() > 512 || value.find_first_of("\r\n") != std::string::npos)
            {
                return NI_PROTOCOL_ERROR;
            }
            if (!value.empty())
            {
                request.m_headers[name] = value;
            }
        }
    }
    return NI_OK;
}

int32_t CookGatewayWire::response(const HttpResponse& response, const std::vector<uint8_t>& proof, std::vector<uint8_t>& output)
{
    CookGatewayMessage message;
    RapidJsonDocument headers;
    headers.setObject();
    for (const auto& header : response.m_headers)
    {
        if (header.first.size() <= 128 && header.second.size() <= 2048)
        {
            headers.addString(header.first.c_str(), header.second);
        }
    }
    if (response.m_body.size() > 786432 || proof.size() > 8192 || !message.setInteger(COOK_GATEWAY_STATUS, response.m_statusCode) ||
        !message.setString(COOK_GATEWAY_CONTENT_TYPE, response.m_contentType) ||
        !message.setString(COOK_GATEWAY_HEADERS, headers.toString()) ||
        !message.set(COOK_GATEWAY_BODY, 5, reinterpret_cast<const uint8_t*>(response.m_body.data()),
                     static_cast<uint32_t>(response.m_body.size())) ||
        (!proof.empty() && !message.set(COOK_GATEWAY_ACCOUNT_PROOF, 5, proof.data(), static_cast<uint32_t>(proof.size()))) ||
        !message.encode(output))
    {
        return NI_LIMIT_EXCEEDED;
    }
    return NI_OK;
}

std::string CookGatewayWire::nickname(const CookGatewayCall& call)
{
    CookGatewayMessage message;
    std::string value;
    if (message.parse(call.m_body.data(), static_cast<uint32_t>(call.m_body.size())))
    {
        message.string(COOK_GATEWAY_NICKNAME, value, 128, true);
    }
    return value;
}

int32_t CookGatewayWire::rpc(NetInterfaceFrame& frame, uint32_t value, uint64_t parent, const std::vector<uint8_t>& data,
                             std::vector<uint8_t>& wire)
{
    if (data.size() > 1048560)
    {
        return NI_LIMIT_EXCEEDED;
    }
    wire.resize(data.size() + 16);
    uint32_t required = 0;
    const int32_t result =
        NetInterfaceRpc::encode(frame.m_kind, value, parent, data.empty() ? nullptr : data.data(), static_cast<uint32_t>(data.size()),
                                wire.data(), static_cast<uint32_t>(wire.size()), required);
    if (result == NI_OK)
    {
        frame.m_payload = wire.data();
        frame.m_payloadSize = required;
    }
    return result;
}

bool CookGatewayWire::decodeQuery(const std::string& input, std::string& output)
{
    output.clear();
    for (size_t index = 0; index < input.size(); ++index)
    {
        uint8_t value = static_cast<uint8_t>(input[index]);
        if (value == '+')
        {
            value = ' ';
        }
        else if (value == '%')
        {
            if (input.size() - index < 3)
            {
                return false;
            }
            uint32_t decoded = 0;
            for (uint32_t digit = 0; digit < 2; ++digit)
            {
                const char ch = input[++index];
                const int32_t hex = ch >= '0' && ch <= '9'   ? ch - '0'
                                    : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10
                                    : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10
                                                             : -1;
                if (hex < 0)
                {
                    return false;
                }
                decoded = decoded * 16 + hex;
            }
            value = static_cast<uint8_t>(decoded);
        }
        if (value == 0 || value == '\r' || value == '\n')
        {
            return false;
        }
        output.push_back(static_cast<char>(value));
    }
    return true;
}