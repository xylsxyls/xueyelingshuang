#pragma once
#include "BatchPrinterOfficeModel.h"
#include "BatchPrinterPackage.h"
#include "BatchPrinterXml.h"
#include "BatchPrinterCompoundFile.h"
#include <map>

/** 自研Office读取和分页；不调用办公软件或文档SDK */
class BatchPrinterOffice
{
public:
    /** 解析文件并绘制指定页
    @param [in] file 文件设置
    @param [in] pageIndex 0基页码
    @param [in] available 页面像素预算
    @param [in] config 资源边界
    @param [in] exitFlag 协作取消
    @param [out] page 非空页面
    @param [out] detail 非空动态错误
    @return 真实解析、排版及绘制结果
    */
    static BatchPrinterResult render(const BatchPrinterFileEntry& file, uint32_t pageIndex,
        const BatchPrinterPixelRect& available, const BatchPrinterCoreConfig& config,
        const std::atomic<bool>& exitFlag, BatchPrinterRenderedPage* page, std::string* detail);
};

/** 一个具有独立字符样式的正文片段 */
struct BatchPrinterOfficeRun
{
    std::string text;
    BatchPrinterTextStyle style;
};

/** Word 一个节的纸张、页边距、页码和已解析的页眉页脚部件 */
struct BatchPrinterWordSection
{
    /** 初始化 A4 与常用页边距 */
    BatchPrinterWordSection();
    size_t firstPage;
    size_t lastPage;
    uint32_t startNumber;
    BatchPrinterOfficePage paper;
    double left;
    double right;
    double top;
    double bottom;
    double headerDistance;
    double footerDistance;
    bool differentFirst;
    bool oddEven;
    std::string numberFormat;
    std::map<std::string, std::shared_ptr<BatchPrinterXmlNode> > headers;
    std::map<std::string, std::shared_ptr<BatchPrinterXmlNode> > footers;
};

/** Word分页过程，尺寸全为点，与预览DPI无关 */
class BatchPrinterWordLayout
{
public:
    /** 初始化排版状态
    @param [in] package 只读包，借用至run返回
    @param [in] exitFlag 协作取消
    */
    BatchPrinterWordLayout(const BatchPrinterPackage& package, const std::atomic<bool>& exitFlag);
    /** 解析Word部件并分页
    @param [out] pages 非空分页结果
    @param [out] detail 非空详情
    @return 排版结果
    */
    BatchPrinterResult run(std::vector<BatchPrinterOfficePage>* pages, std::string* detail);
private:
    /** 解析一个段落并排版
    @param [in] node 段落节点
    @param [in] left 段落起点
    @param [in] width 段落可用宽度
    @return 排版结果
    */
    BatchPrinterResult paragraph(const BatchPrinterXmlNode& node, double left, double width);
    /** 按表格网格排版单元格及边框
    @param [in] node 表格节点
    @return 表格排版结果
    */
    BatchPrinterResult table(const BatchPrinterXmlNode& node);
    /** 递归读取段落中的有样式文字，拒绝未实现的可见内容
    @param [in] node 当前节点
    @param [in] style 继承样式
    @param [out] runs 非空文字片段
    @return 读取结果
    */
    BatchPrinterResult readRuns(const BatchPrinterXmlNode& node, const BatchPrinterTextStyle& style,
        std::vector<BatchPrinterOfficeRun>* runs);
    /** 应用继承样式
    @param [in] id 样式身份
    @param [in,out] style 非空字符样式
    @param [in] depth 防止循环继承
    */
    void applyStyle(const std::string& id, BatchPrinterTextStyle* style, uint32_t depth) const;
    /** 在剩余空间不足时换页
    @param [in] height 将要绘制的高度
    @return 页数/页面约束结果
    */
    BatchPrinterResult ensureSpace(double height);
    /** 从节属性及文档关系读取页眉页脚，不读取外部部件
    @param [in] properties 节属性，可空
    @param [in] previous 上一节，可空
    @param [in] relations 关系 ID 到类型/目标的映射
    @param [in] oddEven 文档是否启用奇偶不同页眉页脚
    @param [out] section 非空的当前节
    @return 读取结果
    */
    BatchPrinterResult loadSection(const BatchPrinterXmlNode* properties,
        const BatchPrinterWordSection* previous,
        const std::map<std::string, std::pair<std::string, std::string> >& relations,
        bool oddEven, BatchPrinterWordSection* section);
    /** 使用已解析的页眉页脚文字为正文预留空间
    @param [in,out] section 非空的当前节
    @return 排版结果
    */
    BatchPrinterResult prepareSection(BatchPrinterWordSection* section);
    /** 将单个页眉或页脚的段落、表格和页码绘制为页面标记
    @param [in] part 已解析的部件根节点
    @param [in] section 当前节的纸张及边距
    @param [in] footer 是否在页脚位置绘制
    @param [in] number 当前显示页码
    @param [in] totalPages 全文页数
    @param [in] sectionPages 本节页数
    @param [out] marks 非空的定位标记
    @param [out] used 非空的内容高度，点
    @return 排版结果
    */
    BatchPrinterResult renderPagePart(const BatchPrinterXmlNode& part,
        const BatchPrinterWordSection& section, bool footer,
        uint32_t number, uint32_t totalPages, uint32_t sectionPages,
        std::vector<BatchPrinterOfficeMark>* marks, double* used);
    /** 解析页眉页脚内支持的动态页码字段
    @param [in] instruction 字段指令
    @param [out] text 非空的当前显示内容
    @return 支持且有效时成功
    */
    BatchPrinterResult pageField(const std::string& instruction, std::string* text) const;
    const BatchPrinterPackage& m_package;
    const std::atomic<bool>& m_exit;
    std::vector<BatchPrinterOfficePage>* m_pages;
    std::string* m_detail;
    BatchPrinterOfficePage m_paper;
    BatchPrinterTextStyle m_defaultStyle;
    double m_left;
    double m_right;
    double m_top;
    double m_bottom;
    double m_y;
    std::shared_ptr<BatchPrinterXmlNode> m_styles;
    bool m_pagePartMode;
    int m_fieldStage;
    std::string m_fieldCode;
    uint32_t m_fieldNumber;
    uint32_t m_fieldTotalPages;
    uint32_t m_fieldSectionPages;
    std::string m_fieldNumberFormat;
};

/** 工作簿按工作表、行列尺寸和打印区域分页 */
class BatchPrinterExcelLayout
{
public:
    /** 初始化工作簿排版
    @param [in] package 只读包
    @param [in] exitFlag 协作取消
    */
    BatchPrinterExcelLayout(const BatchPrinterPackage& package, const std::atomic<bool>& exitFlag);
    /** 读取可见工作表并分页
    @param [out] pages 非空输出
    @param [out] detail 非空动态详情
    @return 排版结果
    */
    BatchPrinterResult run(std::vector<BatchPrinterOfficePage>* pages, std::string* detail);
    /** 读取BIFF8并复用工作表分页；参数与run相同，workbook为复合文档流 */
    BatchPrinterResult runLegacy(const std::string& workbook,
        std::vector<BatchPrinterOfficePage>* pages, std::string* detail);
private:
    /** 按工作表的打印设置生成页面
    @param [in] sheet 工作表根节点
    @param [in] area 工作簿打印区域，可空
    @param [out] pages 非空追加页面
    @param [out] detail 非空详情
    @return 排版结果
    */
    BatchPrinterResult sheet(const BatchPrinterXmlNode& sheet, const std::string& area,
        std::vector<BatchPrinterOfficePage>* pages, std::string* detail);
    const BatchPrinterPackage& m_package;
    const std::atomic<bool>& m_exit;
    std::vector<std::string> m_strings;
    std::shared_ptr<BatchPrinterXmlNode> m_styles;
    bool m_date1904;
};

/** 旧版DOC/XLS二进制文档的基础读取和打印分页 */
class BatchPrinterLegacyOffice
{
public:
    /** 读取旧版文档并生成页面
    @param [in] file 文件条目
    @param [in] available 目标内容区域
    @param [in] config 资源预算
    @param [in] exitFlag 协作取消
    @param [out] page 页输出
    @param [out] detail 详情输出
    @return 读取或排版结果
    */
    static BatchPrinterResult render(const BatchPrinterFileEntry& file, uint32_t pageIndex,
        const BatchPrinterPixelRect& available, const BatchPrinterCoreConfig& config,
        const std::atomic<bool>& exitFlag, BatchPrinterRenderedPage* page, std::string* detail);
};