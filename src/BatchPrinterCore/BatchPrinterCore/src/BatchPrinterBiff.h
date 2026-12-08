#pragma once
#include "BatchPrinterXml.h"

/** BIFF记录的有效数据区，借用工作簿字节串 */
struct BatchPrinterBiffRecord
{
    /** 初始化空记录，后续读取时填充已验证的范围 */
    BatchPrinterBiffRecord();
    uint16_t type;
    size_t offset;
    size_t length;
};

/** 跨CONTINUE的字符串游标；不把记录头或富文本描述当作正文 */
class BatchPrinterBiffString
{
public:
    /** 初始化读取区间
    @param [in] parts 数据区数组，生命周期覆盖本对象
    @param [in] offset 首个数据区中的起始字节
    */
    BatchPrinterBiffString(const std::vector<std::string>& parts, size_t offset);
    /** 读取小端整数，不自动消费字符续段编码标志
    @param [in] bytes 字节数，不超过4
    @param [out] value 非空整数目标
    @return 是否完整读取
    */
    bool number(size_t bytes, uint32_t* value);
    /** 跳过元数据
    @param [in] bytes 待跳过的字节数
    @return 是否存在完整数据
    */
    bool skip(size_t bytes);
    /** 读取BIFF8字符串，包括富文本及拼音尾部
    @param [out] value 非空UTF-8结果
    @param [in] shortCount 字体名称使用1字节字符数
    @return 编码与边界均正确时为true
    */
    bool text(std::string* value, bool shortCount = false);
private:
    const std::vector<std::string>& m_parts;
    size_t m_part;
    size_t m_offset;
};

/** 自研BIFF8读取器，输出共用工作表模型供XLS/XLSX统一分页 */
class BatchPrinterBiff
{
public:
    /** 读取可见工作表、字符串和样式；失败时不得使用部分输出
    @param [in] bytes Workbook流
    @param [in] exitFlag 协作取消
    @param [out] sheets 可见工作表，按标签顺序
    @param [out] styles 字符和数值样式
    @param [out] date1904 日期基准
    @param [out] detail 具体失败原因
    @return 读取结果
    */
    static BatchPrinterResult read(const std::string& bytes, const std::atomic<bool>& exitFlag,
        std::vector<std::shared_ptr<BatchPrinterXmlNode> >* sheets,
        std::shared_ptr<BatchPrinterXmlNode>* styles, bool* date1904, std::string* detail);
};