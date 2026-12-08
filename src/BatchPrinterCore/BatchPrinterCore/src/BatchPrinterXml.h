#pragma once
#include "BatchPrinterResult.h"
#include <atomic>
#include <map>
#include <memory>
#include <vector>
#include <stdint.h>

/** 保留字符内容和文档顺序的XML节点 */
struct BatchPrinterXmlNode
{
    std::string name;
    std::string text;
    std::map<std::string, std::string> attributes;
    std::vector<std::shared_ptr<BatchPrinterXmlNode> > children;
    /** 查询直接子元素，前缀不参与本地名称比较
    @param [in] local 元素本地名
    @return 借用节点，缺失为空
    */
    const BatchPrinterXmlNode* child(const std::string& local) const;
    /** 读取属性
    @param [in] local 属性本地名
    @param [in] fallback 属性不存在时的值
    @return 属性字符串
    */
    std::string attr(const std::string& local, const std::string& fallback = "") const;
    /** 获取递归文本，不合并或删除空白
    @return 按原顺序的文本
    */
    std::string content() const;
};

/** 独立XML读取器；禁止DTD和外部实体，限制树深度及节点数量 */
class BatchPrinterXml
{
public:
    /** 读取UTF-8 XML
    @param [in] input 文本，最大64MiB
    @param [in] exitFlag 协作取消
    @param [out] root 非空根节点输出
    @param [out] detail 非空错误详情
    @return 解析结果
    */
    static BatchPrinterResult parse(const std::string& input, const std::atomic<bool>& exitFlag,
        std::shared_ptr<BatchPrinterXmlNode>* root, std::string* detail);
    /** 取得限定名的本地部分
    @param [in] name XML限定名
    @return 冒号后名称或原名称
    */
    static std::string localName(const std::string& name);
};