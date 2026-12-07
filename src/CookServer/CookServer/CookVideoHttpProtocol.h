#pragma once
#include <stdint.h>
#include <string>
#include <vector>
#include <map>
#include <atomic>

/** 单个HTTP读取上下文，网络执行者和磁盘执行者交替拥有，不并发读写普通字段 */
struct CookVideoHttpStream
{
    /** 初始化无文件状态 */
    CookVideoHttpStream();
    /** 最后一个有界工作引用释放时关闭文件 */
    ~CookVideoHttpStream();
    uint64_t m_peer;
    uint64_t m_lastProgress;
    // 网络执行者独占：已完成及当前在途写入字节
    uint64_t m_sentBytes;
    uint32_t m_writeBytes;
    std::atomic<bool> m_cancelled;
    std::atomic<bool> m_diskReady;
    bool m_prepared;
    bool m_queued;
    bool m_writing;
    bool m_abort;
    intptr_t m_file;
    uint64_t m_offset;
    uint64_t m_remaining;
    std::string m_request;
    std::vector<uint8_t> m_output;
};

/** 当前请求的本地播放租约接纳结果，不代表即时账号撤权查询 */
enum CookVideoHttpAdmission : int32_t
{
    // 播放记录及产品/会话/资源/版本/期限合法，接纳本次单个响应
    COOK_VIDEO_HTTP_ADMITTED = 0,
    // 记录无效、到期或不符合资源绑定
    COOK_VIDEO_HTTP_DENIED = 1,
    // 校验能力缺失或读取失败，不猜测放行
    COOK_VIDEO_HTTP_UNAVAILABLE = 2
};

/** HTTP宿主的播放租约核验边界；不逐请求访问Account。
业务在活父RPC内在线核验后签发受控记录，宿主逐请求本地检查；不承诺期限内即时撤权。
*/
class CookVideoHttpAuthority
{
public:
    /** 所有HTTP磁盘工作结束后才允许销毁核验器
    */
    virtual ~CookVideoHttpAuthority() {}

    /** 工作执行者为每个新请求核验一次，最长5秒返回并支持并发调用
    @param [in] capability 本次私有能力标识，不是用户身份
    @param [in] method GET或HEAD，Range/条件头仍是一次新请求
    @param [in] descriptor 受限本地描述，借用至返回；核验产品/用户/会话及资源期限绑定
    @param [in] path 已标准化并限制在资源根内的路径
    @param [in] version 描述中的不可变资源版本，需与当前业务资源核对
    @return 仅ADMITTED接纳；DENIED拒绝，UNAVAILABLE或其他值均不可用
    */
    virtual CookVideoHttpAdmission authorize(const std::string& capability, const std::string& method,
        const std::string& descriptor, const std::string& path, const std::string& version) = 0;
};

/** 只处理GET/HEAD媒体读取；当前授权先于打开正文、ETag及条件响应 */
class CookVideoHttpProtocol
{
public:
    /** 解析单一bytes范围，支持开放结尾及后缀；拒绝多范围和溢出 */
    static bool range(const std::string& value, uint64_t size, uint64_t& first, uint64_t& last);
    /** 在磁盘执行者读取描述并核验当前授权，成功才打开文件；每stream只能调用一次
    @param [in,out] stream 新请求及响应；取消时不产生可发送响应
    @param [in] directory 当前父子代次的独占票据目录
    @param [in] root 资源根
    @param [in] authority 借用至全部工作收敛；空或无法核实返回503，禁止旧票据放行
    */
    static void prepare(CookVideoHttpStream& stream, const std::string& directory, const std::string& root,
        CookVideoHttpAuthority* authority = nullptr);
    /** 在磁盘工作执行者读取至多一个发送块
    @param [in,out] stream 已核验并打开的文件及发送缓冲
    @param [in] append 首块附加到本次响应头，后续块替换已发送缓冲
    */
    static void read(CookVideoHttpStream& stream, bool append = false);
    /** 构造无响应体的错误，调用方仍等待写完成才关闭连接 */
    static void error(CookVideoHttpStream& stream, int32_t code, const std::string& text);
private:
    /** 严格十进制无符号整数，禁止符号及溢出 */
    static bool number(const std::string& value, uint64_t& result);
};