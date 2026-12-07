#include "PdfDocument.h"

#include "../internal/PdfEngineHelper.h"
#include "../internal/PdfEngineInstance.h"

#include <CStringManager/CStringManagerAPI.h>

#include <memory>
#include <type_traits>
#include <limits>

#include <pdfium/fpdfview.h>

#ifdef _MSC_VER
#pragma comment(lib, "pdfium.lib")
#endif

PdfDocument::PdfDocument() :
m_document(nullptr),
m_pageCount(0)
{

}

PdfDocument::~PdfDocument()
{
    close();
}

bool PdfDocument::open(const std::wstring& filePath, const std::string& password, std::string* errorText)
{
    close();
    PdfEngineHelper::setErrorText(errorText, "");

    if (!PdfEngineInstance::instance().isPdfiumInitialized())
    {
        PdfEngineHelper::setErrorText(errorText, "PdfEngine is not initialized");
        return false;
    }

    if (filePath.empty())
    {
        PdfEngineHelper::setErrorText(errorText, "pdf file path is empty");
        return false;
    }

    std::string utf8Path = CStringManager::UnicodeToUtf8(filePath);
    if (utf8Path.empty())
    {
        PdfEngineHelper::setErrorText(errorText, "convert pdf file path to utf8 failed");
        return false;
    }

    // 路径先复制，避免取得原生句柄后字符串分配失败留下半初始化状态。
    std::wstring ownedPath(filePath);
    FPDF_DOCUMENT document = FPDF_LoadDocument(utf8Path.c_str(), password.empty() ? nullptr : password.c_str());
    if (document == nullptr)
    {
        PdfEngineHelper::setErrorText(errorText, PdfEngineHelper::pdfiumErrorText());
        return false;
    }

    m_document = document;
    m_filePath.swap(ownedPath);
    m_pageCount = FPDF_GetPageCount(document);
    return true;
}

bool PdfDocument::open(const std::wstring& filePath, std::string* errorText)
{
    return open(filePath, std::string(), errorText);
}

void PdfDocument::close()
{
    if (m_document != nullptr)
    {
        FPDF_CloseDocument(reinterpret_cast<FPDF_DOCUMENT>(m_document));
    }

    m_document = nullptr;
    m_pageCount = 0;
    m_filePath.clear();
}

bool PdfDocument::isOpen() const
{
    return m_document != nullptr;
}

std::wstring PdfDocument::filePath() const
{
    return m_filePath;
}

int32_t PdfDocument::pageCount() const
{
    return m_pageCount;
}

bool PdfDocument::getPageSize(int32_t pageIndex, PdfEnginePageSize* pageSize, std::string* errorText) const
{
    PdfEngineHelper::setErrorText(errorText, "");
    if (pageSize == nullptr)
    {
        PdfEngineHelper::setErrorText(errorText, "page size output is null");
        return false;
    }

    pageSize->width = 0.0;
    pageSize->height = 0.0;

    if (m_document == nullptr || pageIndex < 0 || pageIndex >= m_pageCount)
    {
        PdfEngineHelper::setErrorText(errorText, "page index is out of range");
        return false;
    }

    double width = 0.0;
    double height = 0.0;
    if (!FPDF_GetPageSizeByIndex(reinterpret_cast<FPDF_DOCUMENT>(m_document), pageIndex, &width, &height))
    {
        PdfEngineHelper::setErrorText(errorText, PdfEngineHelper::pdfiumErrorText());
        return false;
    }

    pageSize->width = width;
    pageSize->height = height;
    return true;
}

bool PdfDocument::renderPageToBgra(int32_t pageIndex,
                                   int32_t pixelWidth,
                                   int32_t pixelHeight,
                                   PdfEngineBitmap* bitmap,
                                   std::string* errorText) const
{
    PdfEngineHelper::setErrorText(errorText, "");
    if (bitmap == nullptr)
    {
        PdfEngineHelper::setErrorText(errorText, "bitmap output is null");
        return false;
    }

    bitmap->clear();
    if (m_document == nullptr || pageIndex < 0 || pageIndex >= m_pageCount || pixelWidth <= 0 || pixelHeight <= 0)
    {
        PdfEngineHelper::setErrorText(errorText, "render page arguments are invalid");
        return false;
    }

    if (pixelWidth > (std::numeric_limits<int32_t>::max)() / 4 ||
        static_cast<size_t>(pixelHeight) > (std::numeric_limits<size_t>::max)() /
            (static_cast<size_t>(pixelWidth) * 4))
    {
        PdfEngineHelper::setErrorText(errorText, "render bitmap size is out of range");
        return false;
    }
    const int32_t stride = pixelWidth * 4;
    FPDF_PAGE page = FPDF_LoadPage(reinterpret_cast<FPDF_DOCUMENT>(m_document), pageIndex);
    if (page == nullptr)
    {
        PdfEngineHelper::setErrorText(errorText, PdfEngineHelper::pdfiumErrorText());
        return false;
    }

    // 在申请下一个资源之前接管页面，后续分配及错误文本异常也能释放。
    std::unique_ptr<std::remove_pointer<FPDF_PAGE>::type, decltype(&FPDF_ClosePage)> pageOwner(page, &FPDF_ClosePage);
    // PDFium直接借用调用方的BGRA输出，去掉原生像素缓冲及一次整页复制。
    bitmap->pixels.resize(static_cast<size_t>(stride) * static_cast<size_t>(pixelHeight));
    FPDF_BITMAP nativeBitmap = FPDFBitmap_CreateEx(pixelWidth, pixelHeight, FPDFBitmap_BGRA,
        bitmap->pixels.data(), stride);
    if (nativeBitmap == nullptr)
    {
        bitmap->clear();
        PdfEngineHelper::setErrorText(errorText, "create pdf bitmap failed");
        return false;
    }

    std::unique_ptr<std::remove_pointer<FPDF_BITMAP>::type, decltype(&FPDFBitmap_Destroy)> bitmapOwner(nativeBitmap, &FPDFBitmap_Destroy);
    FPDFBitmap_FillRect(nativeBitmap, 0, 0, pixelWidth, pixelHeight, 0xFFFFFFFF);
    FPDF_RenderPageBitmap(nativeBitmap,
                          page,
                          0,
                          0,
                          pixelWidth,
                          pixelHeight,
                          0,
                          FPDF_ANNOT | FPDF_LCD_TEXT);

    bitmap->width = pixelWidth;
    bitmap->height = pixelHeight;
    bitmap->stride = stride;

    return true;
}

void* PdfDocument::nativeDocumentForPdfEngine() const
{
    return nativeDocument();
}

void* PdfDocument::nativeDocument() const
{
    return m_document;
}