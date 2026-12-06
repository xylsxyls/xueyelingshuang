#include "AccountTest.h"
#include "AccountTestMessage.h"
#include "Account/AccountAPI.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <cstring>

int RunAccountClientRegression()
{
    Account client;
    uint8_t request[8192] = {};
    uint8_t response[8192] = {};
    uint32_t size = 0;
    if (client.init(PROJECT_LUMA_PLAYER) != ACCOUNT_OK || client.setConnection(1) != ACCOUNT_OK)
    {
        return 1;
    }
    const uint64_t id = UINT64_C(0x12345678ffffffff);
    if (client.buildRequest(ACCOUNT_QUERY_CHANNELS, id, nullptr, 0, nullptr, 0, &size) != NI_BUFFER_TOO_SMALL || size == 0 ||
        size > sizeof(request))
    {
        return 2;
    }
    if (client.buildRequest(ACCOUNT_QUERY_CHANNELS, id, nullptr, 0, request, sizeof(request), &size) != NI_OK)
    {
        return 3;
    }
    if (client.cancel(id) != ACCOUNT_OK || client.cancel(id) != ACCOUNT_NOT_FOUND)
    {
        return 4;
    }
    if (client.setConnection(0) != ACCOUNT_OK ||
        client.buildRequest(ACCOUNT_QUERY_CHANNELS, id + 1, nullptr, 0, request, sizeof(request), &size) != NI_INVALID_STATE)
    {
        return 5;
    }
    if (client.setConnection(2) != ACCOUNT_OK || client.setConnection(1) != ACCOUNT_INVALID)
    {
        return 6;
    }
    for (uint64_t next = 1; next <= 16; ++next)
    {
        if (client.buildRequest(ACCOUNT_QUERY_CHANNELS, next, nullptr, 0, request, sizeof(request), &size) != NI_OK)
        {
            return 7;
        }
    }
    if (client.buildRequest(ACCOUNT_QUERY_CHANNELS, 17, nullptr, 0, request, sizeof(request), &size) != NI_LIMIT_EXCEEDED)
    {
        return 8;
    }
    for (uint64_t next = 1; next <= 16; ++next)
    {
        if (client.cancel(next) != ACCOUNT_OK)
        {
            return 9;
        }
    }
    if (client.buildRequest(ACCOUNT_QUERY_CHANNELS, 17, nullptr, 0, request, sizeof(request), &size) != NI_OK)
    {
        return 10;
    }
    NetInterfaceMessageHandle message = nullptr;
    if (NetInterface::messageCreate(&message) != NI_OK)
    {
        return 11;
    }
    const uint8_t ok[4] = {};
    const uint8_t product[4] = {101, 0, 0, 0};
    const bool encoded = NetInterface::messageSetValue(message, 0, ACCOUNT_FIELD_RESULT, 1, ok, 4) == NI_OK &&
                         NetInterface::messageSetValue(message, 0, ACCOUNT_FIELD_PRODUCT, 1, product, 4) == NI_OK &&
                         NetInterface::messageSetCode(message, 0, 0, 0) == NI_OK &&
                         NetInterface::messageEncode(message, response, sizeof(response), &size) == NI_OK;
    NetInterface::messageDestroy(message);
    if (!encoded)
    {
        return 12;
    }
    if (client.applyResponse(1, 17, ACCOUNT_QUERY_CHANNELS, true, response, size) != ACCOUNT_INVALID ||
        client.applyResponse(2, 17, ACCOUNT_QUERY_STATE, true, response, size) != ACCOUNT_INVALID)
    {
        return 13;
    }
    if (client.applyResponse(2, 17, ACCOUNT_QUERY_CHANNELS, true, response, size) != ACCOUNT_OK ||
        client.applyResponse(2, 17, ACCOUNT_QUERY_CHANNELS, true, response, size) != ACCOUNT_INVALID)
    {
        return 14;
    }
    if (client.setConnection(0) != ACCOUNT_OK || client.copyState(response, sizeof(response), &size) != NI_OK)
    {
        return 15;
    }
    if (NetInterface::messageCreate(&message) != NI_OK)
    {
        return 16;
    }
    int32_t type = 0;
    uint32_t required = 0;
    uint8_t value[8] = {};
    const bool offline =
        NetInterface::messageParse(message, response, size) == NI_OK &&
        NetInterface::messageGetValue(message, 0, ACCOUNT_FIELD_TOKEN, &type, value, sizeof(value), &required) == NI_NOT_FOUND &&
        NetInterface::messageGetValue(message, 0, ACCOUNT_FIELD_CONNECTED, &type, value, sizeof(value), &required) == NI_OK && type == 1 &&
        required == 4 && value[0] == 0;
    NetInterface::messageDestroy(message);
    if (!offline)
    {
        return 17;
    }
    client.uninit();
    if (client.init(PROJECT_LUMA_PLAYER) != ACCOUNT_OK)
    {
        return 18;
    }
    client.uninit();
    if (client.init(200) != ACCOUNT_OK || client.setConnection(3) != ACCOUNT_OK ||
        client.buildAuthorization(nullptr, 0, request, sizeof(request), &size) != NI_INVALID_STATE)
    {
        return 19;
    }
    AccountTestMessage login;
    const std::string user = "u_" + std::string(32, '1');
    const std::string sessionGeneration(32, 'a');
    const std::string token(64, 'b');
    login.writeResult(ACCOUNT_OK);
    login.writeInt(ACCOUNT_FIELD_PRODUCT, 200);
    login.writeString(ACCOUNT_FIELD_USER_ID, user);
    login.writeString(ACCOUNT_FIELD_LOGIN, "fixture_account");
    login.writeString(ACCOUNT_FIELD_PHONE, "");
    login.writeString(ACCOUNT_FIELD_GENERATION, sessionGeneration);
    login.writeString(ACCOUNT_FIELD_TOKEN, token);
    login.writeTime(ACCOUNT_FIELD_SERVER_UTC, 1000);
    login.writeTime(ACCOUNT_FIELD_SESSION_EXPIRES, 2000);
    login.writeTime(ACCOUNT_FIELD_VIP_UNTIL, 1180);
    login.writeInt(ACCOUNT_FIELD_VIP_LEVEL, 1);
    std::vector<uint8_t> loginBytes;
    if (!login.encode(loginBytes) || client.buildRequest(ACCOUNT_LOGIN_PASSWORD, 1, nullptr, 0, request, sizeof(request), &size) != NI_OK ||
        client.applyResponse(3, 1, ACCOUNT_LOGIN_PASSWORD, true, loginBytes.data(), static_cast<uint32_t>(loginBytes.size())) != ACCOUNT_OK)
    {
        return 20;
    }
    if (client.buildAuthorization(nullptr, 0, request, sizeof(request), &size) != NI_OK)
    {
        return 21;
    }
    AccountTestMessage authorization;
    std::string secret;
    if (!authorization.parse(request, size) || !authorization.readString(ACCOUNT_FIELD_TOKEN, secret, 64) || secret != token)
    {
        return 22;
    }
    if (client.copyResponse(response, sizeof(response), &size) != NI_OK)
    {
        return 23;
    }
    AccountTestMessage sanitized;
    if (!sanitized.parse(response, size) || !sanitized.readString(ACCOUNT_FIELD_TOKEN, secret, 64) || !secret.empty())
    {
        return 24;
    }
    AccountTestMessage replaced;
    replaced.writeResult(ACCOUNT_UNAUTHORIZED);
    replaced.writeInt(ACCOUNT_FIELD_PRODUCT, 200);
    replaced.writeString(ACCOUNT_FIELD_USER_ID, user);
    replaced.writeString(ACCOUNT_FIELD_GENERATION, sessionGeneration);
    std::vector<uint8_t> notification;
    if (!replaced.encode(notification) ||
        client.applyEvent(3, notification.data(), static_cast<uint32_t>(notification.size())) != ACCOUNT_OK ||
        client.applyEvent(3, notification.data(), static_cast<uint32_t>(notification.size())) != ACCOUNT_NOT_FOUND ||
        client.buildAuthorization(nullptr, 0, request, sizeof(request), &size) != NI_INVALID_STATE)
    {
        return 25;
    }
    // 账户提示和改密状态由C++核心统一管理，Wasm运行完全相同的用例。
    if (client.copyState(response, sizeof(response), &size) != NI_OK) return 26;
    AccountTestMessage initialState;
    std::string display;
    int32_t authenticated = 1;
    if (!initialState.parse(response, size) || !initialState.readString(ACCOUNT_FIELD_PHONE_DISPLAY, display, 32) ||
        display != "\xe6\x9c\xaa\xe7\xbb\x91\xe5\xae\x9a" || !initialState.readInt(ACCOUNT_FIELD_AUTHENTICATED, authenticated) || authenticated != 0) return 27;
    if (client.buildRequest(ACCOUNT_RESET_PASSWORD, 2, nullptr, 0, request, sizeof(request), &size) != NI_INVALID_STATE) return 28;
    if (client.buildRequest(ACCOUNT_EVENT_SESSION_REPLACED, 2, nullptr, 0, request, sizeof(request), &size) != NI_INVALID_ARGUMENT) return 29;
    AccountTestMessage verified;
    verified.writeResult(ACCOUNT_OK);
    verified.writeInt(ACCOUNT_FIELD_PRODUCT, 200);
    verified.writeTime(ACCOUNT_FIELD_SERVER_UTC, 1000);
    verified.writeTime(ACCOUNT_FIELD_VERIFICATION_EXPIRES, 1300);
    const std::string proof(64, 'c');
    verified.writeString(ACCOUNT_FIELD_VERIFICATION, proof);
    std::vector<uint8_t> verifiedBytes;
    if (!verified.encode(verifiedBytes) || client.buildRequest(ACCOUNT_VERIFY_PASSWORD_SMS, 2, nullptr, 0, request, sizeof(request), &size) != NI_OK ||
        client.applyResponse(3, 2, ACCOUNT_VERIFY_PASSWORD_SMS, true, verifiedBytes.data(), static_cast<uint32_t>(verifiedBytes.size())) != ACCOUNT_OK)
        return 30;
    if (client.copyResponse(response, sizeof(response), &size) != NI_OK) return 31;
    AccountTestMessage safeVerification;
    if (!safeVerification.parse(response, size) || !safeVerification.readString(ACCOUNT_FIELD_VERIFICATION, secret, 64) || !secret.empty()) return 32;
    AccountTestMessage forged;
    forged.writeString(ACCOUNT_FIELD_VERIFICATION, std::string(64, 'd'));
    forged.writeString(ACCOUNT_FIELD_NEW_PASSWORD, "new-sdk-password");
    std::vector<uint8_t> forgedBytes;
    if (!forged.encode(forgedBytes) || client.buildRequest(ACCOUNT_RESET_PASSWORD, 3, forgedBytes.data(), static_cast<uint32_t>(forgedBytes.size()),
        request, sizeof(request), &size) != NI_OK) return 33;
    AccountTestMessage actual;
    if (!actual.parse(request, size) || !actual.readString(ACCOUNT_FIELD_VERIFICATION, secret, 64) || secret != proof) return 34;
    if (client.cancel(3) != ACCOUNT_OK || client.buildRequest(ACCOUNT_RESET_PASSWORD, 4, nullptr, 0, request, sizeof(request), &size) != NI_INVALID_STATE)
        return 35;
    if (client.buildRequest(ACCOUNT_VERIFY_PASSWORD_SMS, 4, nullptr, 0, request, sizeof(request), &size) != NI_OK ||
        client.applyResponse(3, 4, ACCOUNT_VERIFY_PASSWORD_SMS, true, verifiedBytes.data(), static_cast<uint32_t>(verifiedBytes.size())) != ACCOUNT_OK ||
        client.setConnection(0) != ACCOUNT_OK || client.setConnection(4) != ACCOUNT_OK ||
        client.buildRequest(ACCOUNT_RESET_PASSWORD, 1, nullptr, 0, request, sizeof(request), &size) != NI_INVALID_STATE) return 36;

    NetInterface::wipe(request, sizeof(request));
    NetInterface::wipe(response, sizeof(response));
    return 0;
}