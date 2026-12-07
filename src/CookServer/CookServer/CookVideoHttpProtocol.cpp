#include "CookVideoHttpProtocol.h"
#include "Config.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "RapidJsonCpp/RapidJsonCppAPI.h"
#include <algorithm>
#include <limits>
#include <ctime>

CookVideoHttpStream::CookVideoHttpStream() : m_peer(0), m_lastProgress(0), m_sentBytes(0), m_writeBytes(0), m_cancelled(false), m_diskReady(false), m_prepared(false),
    m_queued(false), m_writing(false), m_abort(false), m_file(-1), m_offset(0), m_remaining(0) {}

CookVideoHttpStream::~CookVideoHttpStream()
{
    if (m_file != -1) CSystem::closeFileHandle(&m_file);
}

bool CookVideoHttpProtocol::number(const std::string& value, uint64_t& result)
{
    result = 0;
    if (value.empty() || value.size() > 20) return false;
    for (char c : value)
    {
        if (c < '0' || c > '9' || result > (UINT64_MAX - static_cast<uint64_t>(c - '0')) / 10) return false;
        result = result * 10 + c - '0';
    }
    return true;
}

bool CookVideoHttpProtocol::range(const std::string& value, uint64_t size, uint64_t& first, uint64_t& last)
{
    if (!size || value.compare(0, 6, "bytes=") != 0) return false;
    const std::string part = value.substr(6);
    const size_t dash = part.find('-');
    if (dash == std::string::npos) return false;
    const std::string a = part.substr(0, dash);
    const std::string b = part.substr(dash + 1);
    if (a.empty())
    {
        uint64_t suffix = 0;
        if (!number(b, suffix) || !suffix) return false;
        first = suffix >= size ? 0 : size - suffix;
        last = size - 1;
        return true;
    }
    if (!number(a, first) || first >= size) return false;
    last = size - 1;
    if (!b.empty())
    {
        uint64_t end = 0;
        if (!number(b, end) || end < first) return false;
        last = (std::min)(last, end);
    }
    return true;
}

void CookVideoHttpProtocol::error(CookVideoHttpStream& stream, int32_t code, const std::string& text)
{
    const std::string result = "HTTP/1.1 " + CStringManager::toStringInt64(code) + " " + text +
        "\r\nContent-Length: 0\r\nConnection: close\r\nCache-Control: no-store\r\n\r\n";
    stream.m_output.assign(result.begin(), result.end());
    stream.m_remaining = 0;
    stream.m_prepared = true;
}

void CookVideoHttpProtocol::prepare(CookVideoHttpStream& stream, const std::string& directory, const std::string& root,
    CookVideoHttpAuthority* authority)
{
    const size_t line = stream.m_request.find("\r\n");
    const std::string firstLine = stream.m_request.substr(0, line);
    const size_t space = firstLine.find(' ');
    const size_t end = firstLine.find(' ', space == std::string::npos ? 0 : space + 1);
    if (line == std::string::npos || space == std::string::npos || end == std::string::npos ||
        (firstLine.substr(end + 1) != "HTTP/1.1" && firstLine.substr(end + 1) != "HTTP/1.0"))
    {
        error(stream, 400, "Bad Request"); return;
    }
    const std::string method = firstLine.substr(0, space);
    if (method != "GET" && method != "HEAD") { error(stream, 405, "Method Not Allowed"); return; }
    const std::string uri = firstLine.substr(space + 1, end - space - 1);
    // Capabilities, never a caller-supplied filesystem path. No percent decoding.
    const bool audio = uri.compare(0, 7, "/audio/") == 0;
    const bool image = uri.compare(0, 7, "/image/") == 0;
    if (uri.size() != 75 || (!audio && !image && uri.compare(0, 7, "/video/") != 0) ||
        (audio ? (uri.substr(71) != ".wav" && uri.substr(71) != ".mp3") :
         image ? (uri.substr(71) != ".jpg" && uri.substr(71) != ".png") : uri.substr(71) != ".mp4") ||
        uri.substr(7, 64).find_first_not_of("0123456789abcdef") != std::string::npos)
    {
        error(stream, 404, "Not Found"); return;
    }
    std::map<std::string, std::string> headers;
    size_t begin = line + 2;
    while (begin < stream.m_request.size())
    {
        const size_t next = stream.m_request.find("\r\n", begin);
        if (next == begin) break;
        const size_t colon = stream.m_request.find(':', begin);
        if (next == std::string::npos || colon == std::string::npos || colon >= next || colon == begin)
        { error(stream, 400, "Bad Request"); return; }
        std::string name = stream.m_request.substr(begin, colon - begin);
        if (name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != std::string::npos)
        { error(stream, 400, "Bad Request"); return; }
        std::transform(name.begin(), name.end(), name.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; });
        std::string value = stream.m_request.substr(colon + 1, next - colon - 1);
        const size_t left = value.find_first_not_of(" \t");
        value = left == std::string::npos ? "" : value.substr(left, value.find_last_not_of(" \t") - left + 1);
        if (value.find_first_of("\r\n") != std::string::npos || !headers.insert(std::make_pair(name, value)).second)
        { error(stream, 400, "Bad Request"); return; }
        begin = next + 2;
    }
    if (headers.count("transfer-encoding") || (headers.count("content-length") && headers["content-length"] != "0"))
    { error(stream, 400, "Bad Request"); return; }
    std::vector<uint8_t> description;
    const std::string ticket = CSystem::joinPath(directory, uri.substr(7, 64) + ".json");
    RapidJsonDocument document;
    if (!CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(ticket), 8192, description) ||
        !document.parse(std::string(description.begin(), description.end())))
    { error(stream, 404, "Not Found"); return; }
    uint64_t expires = 0;
    const std::string contentType = document.getStringOrDefault("type", "video/mp4");
    if (contentType != (audio ? uri.substr(71) == ".wav" ? "audio/wav" : "audio/mpeg" :
        image ? uri.substr(71) == ".jpg" ? "image/jpeg" : "image/png" : "video/mp4"))
    { error(stream, 404, "Not Found"); return; }
    if (!number(document.getStringOrDefault("expires", ""), expires) || expires <= static_cast<uint64_t>(std::time(nullptr)))
    { error(stream, 403, "Forbidden"); return; }
    const std::string path = CSystem::canonicalPathUtf8(document.getStringOrDefault("path", ""), true);
    const std::string canonicalRoot = CSystem::canonicalPathUtf8(root, true);
    if (path.empty() || canonicalRoot.empty() ||
        (path.compare(0, canonicalRoot.size() + 1, canonicalRoot + "/") != 0 &&
         path.compare(0, canonicalRoot.size() + 1, canonicalRoot + "\\") != 0) || !CSystem::plainFileUtf8(path))
    { error(stream, 404, "Not Found"); return; }
    const std::string version = document.getStringOrDefault("version", "");
    if (version.empty() || version.find_first_not_of(audio ? "0123456789abcdefghijklmnopqrstuvwxyz_-." : "0123456789abcdef_-") != std::string::npos)
    { error(stream, 404, "Not Found"); return; }
    CookVideoHttpAdmission admission = COOK_VIDEO_HTTP_UNAVAILABLE;
    if (authority != nullptr && !stream.m_cancelled.load())
    {
        try
        {
            admission = authority->authorize(uri.substr(7, 64), method,
                std::string(description.begin(), description.end()), path, version);
        }
        catch (...)
        {
            admission = COOK_VIDEO_HTTP_UNAVAILABLE;
        }
    }
    if (stream.m_cancelled.load())
    {
        stream.m_abort = true;
        return;
    }
    if (admission != COOK_VIDEO_HTTP_ADMITTED)
    {
        error(stream, admission == COOK_VIDEO_HTTP_DENIED ? 403 : 503,
            admission == COOK_VIDEO_HTTP_DENIED ? "Forbidden" : "Service Unavailable");
        return;
    }
    stream.m_file = CSystem::openFileHandle(path.c_str(), 1);
    uint64_t size = 0;
    if (stream.m_file == -1 || !CSystem::fileHandleSize(stream.m_file, &size) || !size)
    { error(stream, 404, "Not Found"); return; }
    const std::string etag = "\"" + version + "-" + CStringManager::toStringInt64(static_cast<int64_t>(size)) + "\"";
    uint64_t start = 0, last = size - 1;
    bool partial = false;
    const bool unchanged = headers.count("if-none-match") && (headers["if-none-match"] == etag || headers["if-none-match"] == "*");
    if (!unchanged && method == "GET" && headers.count("range") && (!headers.count("if-range") || headers["if-range"] == etag))
    {
        if (!range(headers["range"], size, start, last))
        {
            error(stream, 416, "Range Not Satisfiable");
            const std::string response = "HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */" +
                CStringManager::toStringInt64(static_cast<int64_t>(size)) + "\r\nContent-Length: 0\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n";
            stream.m_output.assign(response.begin(), response.end()); return;
        }
        partial = true;
    }
    std::string response = unchanged ? "HTTP/1.1 304 Not Modified\r\n" :
        partial ? "HTTP/1.1 206 Partial Content\r\n" : "HTTP/1.1 200 OK\r\n";
    if (!unchanged) response += "Content-Length: " + CStringManager::toStringInt64(static_cast<int64_t>(last - start + 1)) + "\r\n";
    response += "Content-Type: " + contentType + "\r\nAccept-Ranges: bytes\r\nETag: " + etag +
        "\r\nCache-Control: no-store\r\nAccess-Control-Allow-Origin: *\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n";
    if (partial) response += "Content-Range: bytes " + CStringManager::toStringInt64(static_cast<int64_t>(start)) + "-" +
        CStringManager::toStringInt64(static_cast<int64_t>(last)) + "/" + CStringManager::toStringInt64(static_cast<int64_t>(size)) + "\r\n";
    response += "\r\n";
    stream.m_output.assign(response.begin(), response.end());
    stream.m_offset = start;
    stream.m_remaining = method == "HEAD" || unchanged ? 0 : last - start + 1;
    stream.m_prepared = true;
    stream.m_request.clear();
}

void CookVideoHttpProtocol::read(CookVideoHttpStream& stream, bool append)
{
    const size_t prefix = append ? stream.m_output.size() : 0;
    if (prefix >= static_cast<size_t>(g_config.m_videoHttpChunkBytes))
    { stream.m_output.clear(); stream.m_abort = true; return; }
    const uint32_t amount = static_cast<uint32_t>((std::min<uint64_t>)(stream.m_remaining,
        static_cast<uint64_t>(g_config.m_videoHttpChunkBytes) - prefix));
    stream.m_output.resize(prefix + amount);
    uint32_t received = 0;
    if (!amount || !CSystem::readFileHandle(stream.m_file, stream.m_offset, stream.m_output.data() + prefix, amount, &received) || received != amount)
    { stream.m_output.clear(); stream.m_abort = true; return; }
    stream.m_offset += received;
    stream.m_remaining -= received;
}

#if 0 // HTTP_ADMISSION_UNIT_TEST_BEGIN
#include "CookVideoHttpProtocolTest.h"
#include "CookMediaTickets.h"
#include "Config.h"
#include "CSystem/CSystemAPI.h"
#include "RapidJsonCpp/RapidJsonCppAPI.h"
#include <cstdio>

CookVideoHttpTestAuthority::CookVideoHttpTestAuthority() :
m_result(COOK_VIDEO_HTTP_DENIED),
m_throw(false),
m_calls(0),
m_cancel(nullptr)
{

}

CookVideoHttpAdmission CookVideoHttpTestAuthority::authorize(const std::string& capability, const std::string& method,
    const std::string& descriptor, const std::string& path, const std::string& version)
{
    ++m_calls;
    m_capability = capability;
    m_method = method;
    m_descriptor = descriptor;
    m_path = path;
    m_version = version;
    if (m_cancel != nullptr)
    {
        m_cancel->store(true);
    }
    if (m_throw)
    {
        throw 1;
    }
    return m_result;
}

/** 生成有限请求头，响应判定不调用产品解析器
@param [in] method 方法
@param [in] headers 可空额外头，调用者带CRLF
@return 测试请求
*/
static std::string HttpAdmissionRequest(const std::string& method, const std::string& headers = std::string())
{
    return method + " /video/" + std::string(64, 'a') + ".mp4 HTTP/1.1\r\nHost: fixture.invalid\r\n" + headers + "\r\n";
}

/** 只观察实际响应状态和no-store，不使用被测状态判断
@param [in] stream 实际准备结果
@param [in] status 预期HTTP状态行
@return 状态及缓存控制匹配
*/
static bool HttpAdmissionStatus(const CookVideoHttpStream& stream, const char* status)
{
    const std::string bytes(stream.m_output.begin(), stream.m_output.end());
    return stream.m_prepared && bytes.compare(0, std::char_traits<char>::length(status), status) == 0 &&
        bytes.find("\r\nCache-Control: no-store\r\n") != std::string::npos;
}

/** 真实本地文件上的HTTP接纳边界；可控核验器不冒充Account端到端验证
@param [in] argc 必须为2
@param [in] argv 独占夹具根，包含body.mp4及tickets/能力.json
@return 0通过，1失败
*/
int main(int argc, char** argv)
{
    uint32_t assertions = 0;
#define HTTP_CHECK(condition) { ++assertions; if (!(condition)) { std::printf("FAIL line %u: %s\n", static_cast<uint32_t>(__LINE__), #condition); return 1; } }
    HTTP_CHECK(argc == 2 && argv != nullptr && argv[1] != nullptr);
    const std::string root = CSystem::canonicalPathUtf8(argv[1], true);
    const std::string directory = CSystem::joinPath(root, "tickets");
    const std::string expectedBody = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    g_config.m_videoHttpChunkBytes = 8;
    CookVideoHttpTestAuthority authority;
    for (uint32_t mode = 0; mode < 4; ++mode)
    {
        CookVideoHttpStream stream;
        stream.m_request = HttpAdmissionRequest(mode == 1 ? "HEAD" : "GET", mode == 2 ? "Range: bytes=1-3\r\n" :
            mode == 3 ? "If-None-Match: *\r\n" : "");
        CookVideoHttpProtocol::prepare(stream, directory, root);
        HTTP_CHECK(HttpAdmissionStatus(stream, "HTTP/1.1 503 ") && stream.m_file == -1 && stream.m_remaining == 0);
        HTTP_CHECK(std::string(stream.m_output.begin(), stream.m_output.end()).find("ETag:") == std::string::npos);
    }
    CookVideoHttpStream admitted;
    admitted.m_request = HttpAdmissionRequest("GET");
    authority.m_result = COOK_VIDEO_HTTP_ADMITTED;
    CookVideoHttpProtocol::prepare(admitted, directory, root, &authority);
    HTTP_CHECK(HttpAdmissionStatus(admitted, "HTTP/1.1 200 ") && admitted.m_remaining == expectedBody.size());
    HTTP_CHECK(authority.m_calls == 1 && authority.m_capability == std::string(64, 'a') && authority.m_method == "GET");
    HTTP_CHECK(authority.m_path == CSystem::canonicalPathUtf8(CSystem::joinPath(root, "body.mp4"), true) &&
        authority.m_version == "ab12" && authority.m_descriptor.find("ab12") != std::string::npos);
    CookVideoHttpProtocol::read(admitted);
    std::string received(admitted.m_output.begin(), admitted.m_output.end());
    HTTP_CHECK(received == expectedBody.substr(0, 8));
    authority.m_result = COOK_VIDEO_HTTP_DENIED;
    for (uint32_t mode = 0; mode < 4; ++mode)
    {
        CookVideoHttpStream stream;
        stream.m_request = HttpAdmissionRequest(mode == 1 ? "HEAD" : "GET", mode == 2 ? "Range: bytes=1-3\r\n" :
            mode == 3 ? "If-None-Match: *\r\n" : "");
        CookVideoHttpProtocol::prepare(stream, directory, root, &authority);
        HTTP_CHECK(HttpAdmissionStatus(stream, "HTTP/1.1 403 ") && stream.m_file == -1 && stream.m_remaining == 0);
        HTTP_CHECK(authority.m_calls == mode + 2);
    }
    // 撤权只影响后续请求；已接纳响应不在每块重新核验
    while (admitted.m_remaining != 0)
    {
        CookVideoHttpProtocol::read(admitted);
        received.append(admitted.m_output.begin(), admitted.m_output.end());
        HTTP_CHECK(!admitted.m_abort);
    }
    HTTP_CHECK(received == expectedBody && authority.m_calls == 5);
    for (uint32_t mode = 0; mode < 3; ++mode)
    {
        CookVideoHttpStream stream;
        stream.m_request = HttpAdmissionRequest("GET", "If-None-Match: *\r\n");
        authority.m_throw = mode == 0;
        authority.m_result = mode == 1 ? COOK_VIDEO_HTTP_UNAVAILABLE : static_cast<CookVideoHttpAdmission>(99);
        CookVideoHttpProtocol::prepare(stream, directory, root, &authority);
        HTTP_CHECK(HttpAdmissionStatus(stream, "HTTP/1.1 503 ") && stream.m_file == -1);
    }
    authority.m_throw = false;
    authority.m_result = COOK_VIDEO_HTTP_ADMITTED;
    for (uint32_t mode = 0; mode < 4; ++mode)
    {
        CookVideoHttpStream stream;
        stream.m_request = HttpAdmissionRequest(mode == 0 ? "HEAD" : "GET", mode == 1 ? "If-None-Match: *\r\n" :
            mode == 2 ? "Range: bytes=1-3\r\n" : mode == 3 ? "Range: bytes=100-200\r\n" : "");
        const uint32_t before = authority.m_calls;
        CookVideoHttpProtocol::prepare(stream, directory, root, &authority);
        HTTP_CHECK(HttpAdmissionStatus(stream, mode == 1 ? "HTTP/1.1 304 " : mode == 2 ? "HTTP/1.1 206 " :
            mode == 3 ? "HTTP/1.1 416 " : "HTTP/1.1 200 ") && authority.m_calls == before + 1);
        HTTP_CHECK(stream.m_remaining == (mode == 2 ? 3U : 0U));
        if (mode == 2)
        {
            CookVideoHttpProtocol::read(stream);
            HTTP_CHECK(std::string(stream.m_output.begin(), stream.m_output.end()) == "123");
        }
    }
    CookVideoHttpStream cancelled;
    cancelled.m_request = HttpAdmissionRequest("GET");
    authority.m_cancel = &cancelled.m_cancelled;
    CookVideoHttpProtocol::prepare(cancelled, directory, root, &authority);
    HTTP_CHECK(cancelled.m_abort && !cancelled.m_prepared && cancelled.m_file == -1 && cancelled.m_output.empty());
    authority.m_cancel = nullptr;
    CookVideoHttpStream invalid;
    invalid.m_request = HttpAdmissionRequest("POST");
    const uint32_t before = authority.m_calls;
    CookVideoHttpProtocol::prepare(invalid, directory, root, &authority);
    HTTP_CHECK(HttpAdmissionStatus(invalid, "HTTP/1.1 405 ") && authority.m_calls == before);
    // 子进程未安装当前权威时，签发端不能返回一个必被HTTP拒绝的URL
    CookMediaTickets::init(directory);
    std::string url = "old-url";
    std::string message = "old-message";
    int32_t expiresIn = 777;
    HTTP_CHECK(!CookMediaTickets::issue("unopened-path", "ab12", "viewer", url, message, &expiresIn));
    HTTP_CHECK(url.empty() && !message.empty() && message != "old-message" && expiresIn == 0);
    HTTP_CHECK(CookMediaTickets::audioUrl("unopened-path", "key", "wav").empty());
    CookMediaTickets::uninit();
    url = "old-url";
    HTTP_CHECK(!CookMediaTickets::issue("unopened-path", "ab12", "viewer", url, message) && url.empty());
    std::printf("Cook HTTP admission boundary assertions=%u PASS\n", assertions);
    return 0;
#undef HTTP_CHECK
}
#endif // HTTP_ADMISSION_UNIT_TEST_END