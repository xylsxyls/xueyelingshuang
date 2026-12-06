#pragma once
#include <map>
#include <string>
#include <stdint.h>
#include <vector>
#include "HiRedisMacro.h"

struct redisReply;
class HiRedis;

/** Redis 回复节点的只读视图。所属 HiRedisResultSet 必须在视图和子视图使用期间保持存活。 */
class HiRedisAPI HiRedisReplyView
{
public:
    /** Redis 回复类别；Missing 表示没有节点，Nil 表示服务端返回空值。 */
    enum Type
    {
        Missing = 0, String = 1, Array = 2, Integer = 3, Nil = 4, Status = 5, Error = 6,
        Double = 7, Boolean = 8, Map = 9, Set = 10, Attribute = 11, Push = 12,
        BigNumber = 13, Verbatim = 14
    };

    /** @return 当前节点的回复类别。 */
    Type type() const;
    /** @return 字符串类回复的完整字节，保留内嵌 NUL；无文本时返回空串。 */
    std::string text() const;
    /** @return 整数或布尔回复的值，其他类型返回零。 */
    int64_t integer() const;
    /** @return 浮点回复的值，其他类型返回零。 */
    double real() const;
    /** @return Verbatim 回复的三字节格式标记，其他类型返回空串。 */
    std::string format() const;
    /** @return 聚合回复的直接子节点数，其他类型返回零。 */
    size_t size() const;
    /** @param [in] index 从零开始的子节点下标。
    @return 对应子视图；越界或没有子节点时返回 Missing 视图。
    */
    HiRedisReplyView at(size_t index) const;

private:
    friend class HiRedisResultSet;
    /** @param [in] node 由结果对象持有的节点，可以为空。 */
    explicit HiRedisReplyView(const redisReply* node);
    // 结果对象拥有的节点，视图不负责释放。
    const redisReply* m_node;
};

/** Redis命令执行结果封装，负责释放底层redisReply并提供常用类型转换
*/
class HiRedisAPI HiRedisResultSet
{
public:
    /** 构造函数，创建空结果集
    */
    HiRedisResultSet();

    /** 析构函数，释放底层redisReply对象
    */
    ~HiRedisResultSet();

public:
    /** 判断结果集是否可用且没有错误
    @return 返回结果集是否持有有效回复并且没有错误信息
    */
    bool isValid() const;

    /** 判断结果是否是错误状态
    @return 返回本地错误或Redis错误回复是否存在
    */
    bool isError() const;

    /** 检查数组中指定的直接子回复是否为服务端错误，例如 EXEC 中单条命令执行失败。
    @param [in] index 从零开始的子回复下标
    @return 对应子回复为错误时返回 true，非数组或越界时返回 false；错误文本通过 at(index) 读取
    */
    bool isErrorAt(size_t index) const;

    /** 获取错误信息
    @return 返回本地错误或Redis错误回复文本，没有错误返回空字符串
    */
    std::string error() const;

    /** 获取底层redisReply类型
    @return 返回 HiRedisReplyView::Type 对应的整数值，结果为空时返回 Missing
    */
    int32_t type() const;

    /** 获取结果元素数量
    @return 数组回复返回元素数量，普通回复返回1，空回复返回0
    */
    size_t size() const;

    /** 按下标读取结果元素
    @param [in] index 元素下标，普通回复只支持0
    @return 返回元素字符串表示，失败返回空字符串
    */
    std::string at(size_t index) const;

    /** 将回复转换为字符串
    @return 返回字符串、状态、错误或整数回复的字符串表示
    */
    std::string toString() const;

    /** 将回复转换为64位整数
    @return 整数回复直接返回，数字字符串尝试转换，失败返回0
    */
    int64_t toInt64() const;

    /** 判断回复是否为空值
    @return 没有底层回复或 Redis 返回 NIL 时为 true；判断键缺失前先排除 isError()
    */
    bool isNull() const;

    /** 将数组回复转换为字符串列表
    @return 返回数组每一项的字符串表示，非数组回复返回单元素列表
    */
    std::vector<std::string> toKeys() const;

    /** 将数组回复转换为键值表
    @return 有绑定键列表时按键列表映射，否则按Redis的key-value交替数组映射
    */
    std::map<std::string, std::string> toMap() const;

    /** 将哈希结果转换为键值表
    @return 返回哈希字段和值的映射
    */
    std::map<std::string, std::string> toHashMap() const;

    /** 将哈希表值转换为二维表
    @param [in] key 字段名插回到行中的列下标，小于0表示不插入
    @param [in] split 行内容的分隔符
    @return 返回二维表数据
    */
    std::vector<std::vector<std::string>> toTable(int32_t key = -1, const std::string& split = ",") const;

    /** 将集合结果转换为字符串列表
    @return 返回集合成员列表
    */
    std::vector<std::string> toGroup() const;

    /** 将回复转换为操作状态
    @return 状态OK或非负整数回复返回true，其余返回false
    */
    bool toStatus() const;

    /** 将回复转换为数量
    @return 数组回复返回元素数量，整数回复返回整数值；超出 int32_t 的值饱和到相应边界，其余返回0
    */
    int32_t toCount() const;

    /** @return 根节点的只读视图，生命周期受本结果对象约束。 */
    HiRedisReplyView reply() const;

private:
    friend class HiRedis;

    /** 设置底层回复对象，旧回复会被释放
    @param [in] reply hiredis返回的回复对象
    */
    void setReply(redisReply* reply);

    /** 设置MGET/HMGET等命令的键名列表，用于结果转map
    @param [in] vecKey 与数组回复顺序对应的键名列表
    */
    void setKeys(const std::vector<std::string>& vecKey);

    /** 设置本地错误信息
    @param [in] error 错误文本
    */
    void setError(const std::string& error);

    /** 禁止拷贝构造，避免多个对象同时释放同一个redisReply
    @param [in] other 另一个Redis结果对象
    */
    HiRedisResultSet(const HiRedisResultSet& other);

    /** 禁止赋值，避免多个对象同时释放同一个redisReply
    @param [in] other 另一个Redis结果对象
    @return 不会被调用
    */
    HiRedisResultSet& operator=(const HiRedisResultSet& other);

protected:
    /** 检查底层回复是否存在
    @return 返回底层回复是否非空
    */
    bool check() const;

private:
    /** 将单个redisReply转换为字符串
    @param [in] reply 要转换的Redis回复对象
    @return 返回回复的字符串表示
    */
    std::string replyToString(const redisReply* reply) const;

    // 底层hiredis回复对象，由本对象负责释放
    redisReply* m_reply;

protected:
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable:4251)
#endif
    // MGET/HMGET等结果转换时使用的键名列表
    std::vector<std::string> m_vecKey;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable:4251)
#endif
    // 本地记录的错误信息
    std::string m_error;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
};