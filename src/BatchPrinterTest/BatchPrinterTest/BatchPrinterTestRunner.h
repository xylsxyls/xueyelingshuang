#ifndef BATCH_PRINTER_TEST_RUNNER_H
#define BATCH_PRINTER_TEST_RUNNER_H

#include <QString>
#include <functional>
#include <stdint.h>
#include <string>
#include <vector>

enum BatchPrinterTestId
{
    BatchPrinterTestCreate = 1,
    BatchPrinterTestInvalidCommand = 2,
    BatchPrinterTestImportDedup = 3,
    BatchPrinterTestDirectoryReject = 4,
    BatchPrinterTestChecked = 5,
    BatchPrinterTestOptions = 6,
    BatchPrinterTestSort = 7,
    BatchPrinterTestScanDedup = 8,
    BatchPrinterTestPreview = 9,
    BatchPrinterTestInvalidPreview = 10,
    BatchPrinterTestOpenInvalid = 11,
    BatchPrinterTestPrinters = 12,
    BatchPrinterTestShutdown = 13,
    BatchPrinterTestMalformed = 14,
    BatchPrinterTestStressCreate = 15,
    BatchPrinterTestStressImport = 16,
    BatchPrinterTestStressPreview = 17,
    BatchPrinterTestInvalidPrinterUtf8 = 18,
    BatchPrinterTestUiEventCopy = 19,
    BatchPrinterTestUiSmoke = 20,
    BatchPrinterTestPdfPreview = 21,
    BatchPrinterTestLegacyDocPieces = 22,
    BatchPrinterTestWpsOfficeAliases = 23,
    BatchPrinterTestPlainTextCsv = 24,
    BatchPrinterTestMarkupText = 25,
    BatchPrinterTestDbfPreview = 26,
    BatchPrinterTestTextContainers = 27,
    BatchPrinterTestGbkText = 28,
    BatchPrinterTestBlankLegacyDoc = 29,
    BatchPrinterTestLegacyWordWrap = 30,
    BatchPrinterTestLegacyPageBreak = 31,
    BatchPrinterTestPreviewEscape = 32,
    BatchPrinterTestExcelWrap = 33,
    BatchPrinterTestUiTableUpdates = 34,
    BatchPrinterTestTextLayoutStress = 35,
    // 日期格式中的文字、转义字符和时间上下文保持正确
    BatchPrinterTestExcelDateLiterals = 36,
    // 数字占位符的补零、可选小数和指数宽度符合保存格式
    BatchPrinterTestExcelDigitPlaceholders = 37,
    // 页码输入完整提交前不开始加载，也不触发默认按钮
    BatchPrinterTestPreviewPageInput = 38,
    // 主窗口任务期间预览页码与当前图像保持一致
    BatchPrinterTestPreviewBusyNavigation = 39,
    // 主窗口取消预览与预览窗口取消采用同一清理关闭流程
    BatchPrinterTestPreviewMainCancel = 40,
    // CP936 双字节尾字节属于 ASCII 范围时仍按完整字符解码
    BatchPrinterTestRtfGbkTrail = 41,
    // 明确标记 UTF-8 的文本损坏时不得回退成另一编码
    BatchPrinterTestUtf8BomValidation = 42,
    // CSV 闭合引号后只允许分隔符、换行或文件结束
    BatchPrinterTestCsvQuotedBoundary = 43,
    // 半透明图片的横纵向、缩放、彩色及灰度合成保持正确
    BatchPrinterTestImageComposition = 44,
    // 重复合成放大小图时输出像素和耗时可核对
    BatchPrinterTestCompositeStress = 45,
    // ZIP 备注中的伪结束标记不能遮住真正的中央目录
    BatchPrinterTestOfficeZipComment = 46,
    // 带多节、首页/奇偶页眉页脚及页码字段的 DOCX 应逐页绘制
    BatchPrinterTestWordHeadersFooters = 47,
    BatchPrinterTestOfflineBatch = 48,
    BatchPrinterTestShutdownRace = 49,
    BatchPrinterTestLifetime = 50,
    BatchPrinterTestAccountPanel = 51,
    BatchPrinterTestDeflate = 52,
    BatchPrinterTestPreviewPaper = 53,
    BatchPrinterTestCancelBetweenFiles = 54,
    BatchPrinterTestLocalRuntime = 55
};

/** 数字格式渲染与独立文本参照的输入数据 */
struct BatchPrinterTestNumberFormatSample
{
    // 工作簿保存的原始数值
    QString value;
    // 自定义显示格式
    QString format;
    // 独立给定的预期文字，不由待测格式化器生成
    QString expected;
};

struct TestCaseInfo
{
    int id;
    const char* name;
    const char* kind;
};

struct TestProgress
{
    uint32_t completed;
    uint32_t total;
    std::string line;
};

struct TestSummary
{
    int passed;
    int failed;
    int cancelled;
    std::string message;
};

class BatchPrinterTestRunner
{
public:
    typedef std::function<void(const TestProgress&)> ProgressFn;

    void setProgress(const ProgressFn& callback);
    TestSummary run(const std::string& mode, const std::string& releaseDir,
        const std::string& reportRoot, const std::string& selection = std::string());
    static const std::vector<TestCaseInfo>& cases();

private:
    ProgressFn m_progress;
};

#endif
