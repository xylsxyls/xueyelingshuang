#pragma once
#include <deque>
#include <map>
#include <string>

/** 由封面执行者独占，按写入顺序和 JPEG 总字节数淘汰。 */
class CookVideoPosterCache
{
public:
    /** 初始化空缓存。 */
    CookVideoPosterCache();
    /** 按版本键读取图片和类型；未命中时不修改输出。 */
    bool get(const std::string& key, std::string& body, std::string& type) const;
    /** 更新图片，过大的图片跳过缓存。maxItems 与 maxBytes 是本实例的配置。 */
    void put(const std::string& key, const std::string& body, const std::string& type, size_t maxItems, size_t maxBytes);
private:
    struct Entry
    {
        std::string body;
        std::string type;
    };
    // 顺序队列保存唯一版本键，所有变更由同一个执行者串行完成。
    std::map<std::string, Entry> m_entries;
    std::deque<std::string> m_order;
    size_t m_bytes;
};
