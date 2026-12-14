#include "BatchPrinterTestRunner.h"
#include "../../BatchPrinter/BatchPrinter/BatchPrinterAccountBridge.h"
#include "../../BatchPrinter/BatchPrinter/Config.h"
#include <QDirIterator>
#include <QProcess>
#include <atomic>
#include "BatchPrinterCore/BatchPrinterCoreAPI.h"
#include "../../BatchPrinter/BatchPrinter/BatchPrinterUiEvent.h"
#include "../../BatchPrinter/BatchPrinter/BatchPrinter.h"
#include <QtCore/QCoreApplication>
#include <QtCore/QCryptographicHash>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QTextStream>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QtCore/QStringConverter>
#endif
#include <QtCore/QThread>
#include <QtCore/QTimer>
#include <QtWidgets/QApplication>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStyleOptionButton>
#include <QtWidgets/QTableWidget>
#include <QtWidgets/QSpinBox>
#include <QtGui/QKeyEvent>
#include <QtGui/QWindow>
#include <QtGui/QPdfWriter>
#include <QtGui/QPainter>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string.h>
#include <thread>
#if defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#pragma comment(lib,"psapi.lib")
#pragma comment(lib,"gdi32.lib")
#endif

#if defined(_MSC_VER) && _MSC_VER <= 1800
#pragma execution_character_set("utf-8")
#endif

namespace
{
struct FileState
{
    uint64_t id;
    std::string name;
    int checked;
    uint32_t copies;
    int orientation;
    int status;
    int result;
};

struct Reply
{
    Reply() : result(-1), requestId(0), width(0), height(0), pages(0),
        pixelBytes(0), pixelHash(0), nonWhite(0), topNonWhite(0), bottomNonWhite(0),
        maxInkY(-1), inkBands(0), printerCount(0)
    {

    }
    int result;
    uint64_t requestId;
    std::string message;
    std::vector<FileState> files;
    int width;
    int height;
    uint32_t pages;
    size_t pixelBytes;
    uint64_t pixelHash;
    size_t nonWhite;
    size_t topNonWhite;
    size_t bottomNonWhite;
    int32_t maxInkY;
    size_t inkBands;
    uint32_t printerCount;
    std::vector<std::string> printers;
    std::vector<int> printStates;
};

class Probe
{
public:
    Probe() : m_handle(nullptr), m_shutdown(false), m_cancelAfterFirst(false)
    {

    }

    ~Probe()
    {
        close();
    }

    bool create()
    {
        BpcConfig config;
        if (BpcDefaultConfig(&config) != 0)
        {
            return false;
        }
        config.maxPagePixels = 16000000;
        return BpcCreate(&config, &Probe::callback, this, &m_handle) == 0 && m_handle != nullptr;
    }

    void cancelAfterFirstPrint()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_cancelAfterFirst = true;
    }

    bool submit(const BpcCommand& command, Reply* reply)
    {
        if (m_handle == nullptr || reply == nullptr)
        {
            return false;
        }
        uint64_t id = 0;
        if (BpcSubmit(m_handle, &command, &id) != 0 || id == 0)
        {
            return false;
        }
        std::unique_lock<std::mutex> lock(m_mutex);
        const bool completed = m_changed.wait_for(lock, std::chrono::seconds(20), [this, id]()
        {
            return m_replies.find(id) != m_replies.end();
        });
        if (!completed)
        {
            BpcCancel(m_handle, id);
            return false;
        }
        *reply = m_replies[id];
        m_replies.erase(id);
        return true;
    }

    bool close()
    {
        if (m_handle == nullptr)
        {
            return true;
        }
        const int requested = BpcRequestShutdown(m_handle);
        std::unique_lock<std::mutex> lock(m_mutex);
        const bool completed = m_changed.wait_for(lock, std::chrono::seconds(10), [this]()
        {
            return m_shutdown;
        });
        lock.unlock();
        BpcDestroy(m_handle);
        m_handle = nullptr;
        return requested == 0 && completed;
    }

    BpcHandle handle() const
    {
        return m_handle;
    }

private:
    static void callback(void* context, const BpcEvent* event)
    {
        Probe* probe = static_cast<Probe*>(context);
        if (probe == nullptr || event == nullptr)
        {
            return;
        }
        std::lock_guard<std::mutex> lock(probe->m_mutex);
        if (event->type == BpcShutdownCompleted)
        {
            probe->m_shutdown = true;
            probe->m_changed.notify_all();
            return;
        }
        if (event->type != BpcCompleted)
        {
            if (event->command == BpcPrint && event->type == BpcProgress)
            {
                for (uint32_t i = 0; i < event->fileCount; ++i)
                    probe->m_printStates.push_back(event->files[i].status);
                if (probe->m_cancelAfterFirst && event->completed == 1)
                {
                    probe->m_cancelAfterFirst = false;
                    BpcCancel(probe->m_handle, event->requestId);
                }
            }
            return;
        }
        Reply reply;
        if (event->command == BpcPrint) reply.printStates.swap(probe->m_printStates);
        reply.result = event->result;
        reply.requestId = event->requestId;
        reply.message = event->message == nullptr ? "" : event->message;
        reply.width = event->width;
        reply.height = event->height;
        reply.pages = event->pageCount;
        reply.printerCount = event->printerCount;
        for (uint32_t i = 0; i < event->printerCount; ++i) reply.printers.push_back(event->printers[i].id);
        for (uint32_t index = 0; index < event->fileCount; ++index)
        {
            FileState file;
            file.id = event->files[index].id;
            file.name = event->files[index].name == nullptr ? "" : event->files[index].name;
            file.checked = event->files[index].checked;
            file.copies = event->files[index].copies;
            file.orientation = event->files[index].orientation;
            file.status = event->files[index].status;
            file.result = event->files[index].result;
            reply.files.push_back(file);
        }
        if (event->pixels != nullptr && event->width > 0 && event->height > 0 &&
            event->stride > 0 && event->width <= event->stride / 4)
        {
            reply.pixelBytes = static_cast<size_t>(event->stride) * static_cast<size_t>(event->height);
            reply.pixelHash = 1469598103934665603ull;
            bool previousInk = false;
            for (int32_t y = 0; y < event->height; ++y)
            {
                bool rowInk = false;
                const unsigned char* row = event->pixels + static_cast<size_t>(y) * event->stride;
                for (int32_t byte = 0; byte < event->stride; ++byte)
                {
                    reply.pixelHash ^= row[byte];
                    reply.pixelHash *= 1099511628211ull;
                }
                for (int32_t x = 0; x < event->width; ++x)
                {
                    const size_t pixel = static_cast<size_t>(x) * 4;
                    if (row[pixel] < 240 || row[pixel + 1] < 240 || row[pixel + 2] < 240)
                    {
                        ++reply.nonWhite;
                        if (y < event->height / 2) ++reply.topNonWhite;
                        else ++reply.bottomNonWhite;
                        reply.maxInkY = y;
                        rowInk = true;
                    }
                }
                if (rowInk && !previousInk)
                {
                    ++reply.inkBands;
                }
                previousInk = rowInk;
            }
        }
        probe->m_replies[event->requestId] = reply;
        probe->m_changed.notify_all();
    }

    BpcHandle m_handle;
    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::map<uint64_t, Reply> m_replies;
    std::vector<int> m_printStates;
    bool m_shutdown;
    bool m_cancelAfterFirst;
};

void append16(QByteArray* bytes, uint32_t value)
{
    bytes->append(static_cast<char>(value));
    bytes->append(static_cast<char>(value >> 8));
}

void append32(QByteArray* bytes, uint32_t value)
{
    for (int index = 0; index < 4; ++index)
    {
        bytes->append(static_cast<char>(value >> (8 * index)));
    }
}

void put16(QByteArray* bytes, size_t offset, uint16_t value)
{
    (*bytes)[static_cast<int>(offset)] = static_cast<char>(value);
    (*bytes)[static_cast<int>(offset + 1)] = static_cast<char>(value >> 8);
}

void put32(QByteArray* bytes, size_t offset, uint32_t value)
{
    put16(bytes, offset, static_cast<uint16_t>(value));
    put16(bytes, offset + 2, static_cast<uint16_t>(value >> 16));
}

void putDirectoryEntry(QByteArray* bytes, size_t offset, const char* name,
    unsigned char type, uint32_t start, uint32_t size)
{
    const size_t length = strlen(name);
    for (size_t index = 0; index < length; ++index)
        put16(bytes, offset + index * 2, static_cast<unsigned char>(name[index]));
    put16(bytes, offset + 64, static_cast<uint16_t>((length + 1) * 2));
    (*bytes)[static_cast<int>(offset + 66)] = static_cast<char>(type);
    (*bytes)[static_cast<int>(offset + 67)] = 1;
    put32(bytes, offset + 68, 0xffffffffu);
    put32(bytes, offset + 72, 0xffffffffu);
    put32(bytes, offset + 76, type == 5 ? 1 : 0xffffffffu);
    put32(bytes, offset + 116, start);
    put32(bytes, offset + 120, size);
}

/** 自造 DOC：正文仅位于 Piece Table 指定范围，其余流含大量伪文字。 */
bool makeLegacyDocWithContent(const QString& path, const QString& content)
{
    const size_t sectorSize = 512;
    QByteArray bytes(static_cast<int>(sectorSize * 22), '\0');
    memcpy(bytes.data(), "\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1", 8);
    put16(&bytes, 26, 3);
    put16(&bytes, 28, 0xfffe);
    put16(&bytes, 30, 9);
    put16(&bytes, 32, 6);
    put32(&bytes, 44, 1);
    put32(&bytes, 48, 19);
    put32(&bytes, 56, 4096);
    put32(&bytes, 60, 0xfffffffeu);
    put32(&bytes, 68, 0xfffffffeu);
    for (size_t index = 0; index < 109; ++index) put32(&bytes, 76 + index * 4, 0xffffffffu);
    put32(&bytes, 76, 20);
    const size_t word = sectorSize;
    put16(&bytes, word, 0xa5ec);
    put16(&bytes, word + 2, 0x00c1);
    put16(&bytes, word + 10, 0x1200);
    put16(&bytes, word + 32, 14);
    put16(&bytes, word + 62, 22);
    put32(&bytes, word + 76, static_cast<uint32_t>(content.size()));
    put16(&bytes, word + 152, 93);
    put32(&bytes, word + 0x1a2, 0);
    put32(&bytes, word + 0x1a6, 21);
    for (int index = 0; index < content.size(); ++index)
        put16(&bytes, word + 0x300 + static_cast<size_t>(index) * 2, content[index].unicode());
    for (size_t index = word + 0x400; index < word + 5120; ++index) bytes[static_cast<int>(index)] = 'Q';
    const size_t table = sectorSize * 11;
    bytes[static_cast<int>(table)] = 2;
    put32(&bytes, table + 1, 16);
    put32(&bytes, table + 5, 0);
    put32(&bytes, table + 9, static_cast<uint32_t>(content.size()));
    put32(&bytes, table + 15, 0x300);
    const size_t directory = sectorSize * 20;
    putDirectoryEntry(&bytes, directory, "Root Entry", 5, 0xfffffffeu, 0);
    putDirectoryEntry(&bytes, directory + 128, "WordDocument", 2, 0, 5120);
    putDirectoryEntry(&bytes, directory + 256, "1Table", 2, 10, 4608);
    const size_t fat = sectorSize * 21;
    for (size_t index = 0; index < 128; ++index) put32(&bytes, fat + index * 4, 0xffffffffu);
    for (uint32_t index = 0; index < 9; ++index) put32(&bytes, fat + index * 4, index + 1);
    put32(&bytes, fat + 9 * 4, 0xfffffffeu);
    for (uint32_t index = 10; index < 18; ++index) put32(&bytes, fat + index * 4, index + 1);
    put32(&bytes, fat + 18 * 4, 0xfffffffeu);
    put32(&bytes, fat + 19 * 4, 0xfffffffeu);
    put32(&bytes, fat + 20 * 4, 0xfffffffdu);
    QFile output(path);
    return output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size();
}

bool makeLegacyDoc(const QString& path)
{
    return makeLegacyDocWithContent(path, QStringLiteral("中文正文第一段\r第二段也正常\r"));
}

uint32_t officeZipCrc(const QByteArray& bytes)
{
    uint32_t crc = 0xffffffffu;
    for (int index = 0; index < bytes.size(); ++index)
    {
        crc ^= static_cast<unsigned char>(bytes[index]);
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
    return crc ^ 0xffffffffu;
}

enum OfficeZipFormat { OfficeStored, OfficeDeflated, OfficeDeflatedBadCrc };

bool makeOfficeZip(const QString& path, const std::vector<std::pair<QByteArray, QByteArray> >& entries,
    OfficeZipFormat format = OfficeStored)
{
    QByteArray bytes, directory;
    if (entries.size() > 65535) return false;
    for (size_t index = 0; index < entries.size(); ++index)
    {
        const QByteArray& name = entries[index].first;
        const QByteArray& data = entries[index].second;
        if (name.isEmpty() || name.size() > 65535) return false;
        const uint32_t offset = static_cast<uint32_t>(bytes.size());
        uint32_t crc = officeZipCrc(data);
        const uint16_t method = format == OfficeStored ? 0 : 8;
        QByteArray encoded = data;
        if (method == 8)
        {
            const QByteArray wrapped = qCompress(data);
            if (wrapped.size() < 10) return false;
            // qCompress adds a four-byte size followed by a zlib header, raw stream and Adler-32.
            encoded = wrapped.mid(6, wrapped.size() - 10);
        }
        if (format == OfficeDeflatedBadCrc) crc ^= 1;
        append32(&bytes, 0x04034b50u); append16(&bytes, 20); append16(&bytes, 0);
        append16(&bytes, method); append16(&bytes, 0); append16(&bytes, 0);
        append32(&bytes, crc); append32(&bytes, encoded.size()); append32(&bytes, data.size());
        append16(&bytes, name.size()); append16(&bytes, 0);
        bytes.append(name); bytes.append(encoded);
        append32(&directory, 0x02014b50u); append16(&directory, 20); append16(&directory, 20);
        append16(&directory, 0); append16(&directory, method); append16(&directory, 0); append16(&directory, 0);
        append32(&directory, crc); append32(&directory, encoded.size()); append32(&directory, data.size());
        append16(&directory, name.size()); append16(&directory, 0); append16(&directory, 0);
        append16(&directory, 0); append16(&directory, 0); append32(&directory, 0); append32(&directory, offset);
        directory.append(name);
    }
    const uint32_t directoryOffset = static_cast<uint32_t>(bytes.size());
    bytes.append(directory);
    append32(&bytes, 0x06054b50u); append16(&bytes, 0); append16(&bytes, 0);
    append16(&bytes, static_cast<uint32_t>(entries.size()));
    append16(&bytes, static_cast<uint32_t>(entries.size()));
    append32(&bytes, directory.size()); append32(&bytes, directoryOffset); append16(&bytes, 0);
    QFile output(path);
    return output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size();
}

/** 构造独立给定页码文字与动态字段对照的双节 DOCX
@param [in] path 测试文件目标路径
@param [in] variant 0 动态字段，1 固定参照，2 空页眉页脚，3 缺失部件，4 不支持的字段
@return 文件已完整写入时为 true
*/
static bool MakeWordHeaderFooterFixture(const QString& path, int variant)
{
    const QByteArray relationBase("http://schemas.openxmlformats.org/officeDocument/2006/relationships/");
    const QByteArray document(
        "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\" "
        "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><w:body>"
        "<w:p><w:r><w:t>Same body</w:t></w:r><w:r><w:br w:type=\"page\"/></w:r>"
        "<w:r><w:t>Same body</w:t></w:r></w:p>"
        "<w:p><w:pPr><w:sectPr><w:headerReference w:type=\"default\" r:id=\"rIdH\"/>"
        "<w:footerReference w:type=\"default\" r:id=\"rIdF1\"/>"
        "<w:footerReference w:type=\"even\" r:id=\"rIdF2\"/>"
        "<w:pgMar w:top=\"1200\" w:bottom=\"1200\" w:left=\"1440\" w:right=\"1440\" "
        "w:header=\"600\" w:footer=\"600\"/></w:sectPr></w:pPr></w:p>"
        "<w:p><w:r><w:t>Same body</w:t></w:r></w:p>"
        "<w:sectPr><w:footerReference w:type=\"first\" r:id=\"rIdF3\"/>"
        "<w:pgMar w:top=\"1200\" w:bottom=\"1200\" w:left=\"1440\" w:right=\"1440\" "
        "w:header=\"600\" w:footer=\"600\"/>"
        "<w:pgNumType w:fmt=\"numberInDash\" w:start=\"1\"/><w:titlePg/></w:sectPr>"
        "</w:body></w:document>");
    const QByteArray relations = QByteArray("<Relationships>") +
        "<Relationship Id=\"rIdH\" Type=\"" + relationBase + "header\" Target=\"header1.xml\"/>" +
        "<Relationship Id=\"rIdF1\" Type=\"" + relationBase + "footer\" Target=\"footer1.xml\"/>" +
        "<Relationship Id=\"rIdF2\" Type=\"" + relationBase + "footer\" Target=\"footer2.xml\"/>" +
        "<Relationship Id=\"rIdF3\" Type=\"" + relationBase + "footer\" Target=\"" +
        (variant == 3 ? "missing.xml\"/>" : "footer3.xml\"/>") + "</Relationships>";
    const QByteArray header = variant == 2 ? "<w:hdr><w:p/></w:hdr>" :
        "<w:hdr><w:p><w:r><w:t>HEADER A</w:t></w:r></w:p></w:hdr>";
    const QByteArray footer1 = variant == 2 ? "<w:ftr><w:p/></w:ftr>" :
        (variant == 1 ? "<w:ftr><w:p><w:r><w:t>1</w:t></w:r></w:p></w:ftr>" :
        "<w:ftr><w:p><w:r><w:fldChar w:fldCharType=\"begin\"/></w:r>"
        "<w:r><w:instrText>PAGE</w:instrText></w:r>"
        "<w:r><w:fldChar w:fldCharType=\"end\"/></w:r></w:p></w:ftr>");
    const QByteArray footer2 = variant == 2 ? "<w:ftr><w:p/></w:ftr>" :
        (variant == 1 ? "<w:ftr><w:p><w:r><w:t>2</w:t></w:r></w:p></w:ftr>" :
        "<w:ftr><w:p><w:fldSimple w:instr=\"PAGE\"/></w:p></w:ftr>");
    const QByteArray footer3 = variant == 2 ? "<w:ftr><w:p/></w:ftr>" :
        (variant == 1 ? "<w:ftr><w:p><w:r><w:t>FIRST </w:t></w:r>"
        "<w:r><w:t>- 1 -</w:t></w:r><w:r><w:t> of </w:t></w:r>"
        "<w:r><w:t>3</w:t></w:r><w:r><w:t> in </w:t></w:r>"
        "<w:r><w:t>1</w:t></w:r></w:p></w:ftr>" :
        QByteArray("<w:ftr><w:p><w:r><w:t>FIRST </w:t></w:r>") +
        "<w:fldSimple w:instr=\"" + (variant == 4 ? "AUTHOR" : "PAGE") +
        "\"/><w:r><w:t> of </w:t></w:r><w:fldSimple w:instr=\"NUMPAGES\"/>"
        "<w:r><w:t> in </w:t></w:r><w:fldSimple w:instr=\"SECTIONPAGES\"/>"
        "</w:p></w:ftr>");
    std::vector<std::pair<QByteArray, QByteArray> > entries;
    entries.push_back(std::make_pair(QByteArray("word/document.xml"), document));
    entries.push_back(std::make_pair(QByteArray("word/_rels/document.xml.rels"), relations));
    entries.push_back(std::make_pair(QByteArray("word/settings.xml"),
        QByteArray("<w:settings xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
            "<w:evenAndOddHeaders/></w:settings>")));
    entries.push_back(std::make_pair(QByteArray("word/header1.xml"), header));
    entries.push_back(std::make_pair(QByteArray("word/footer1.xml"), footer1));
    entries.push_back(std::make_pair(QByteArray("word/footer2.xml"), footer2));
    entries.push_back(std::make_pair(QByteArray("word/footer3.xml"), footer3));
    return makeOfficeZip(path, entries);
}

/** 生成数值格式及其独立文本参照所用的单格工作簿
@param [in] path 工作簿输出路径
@param [in] value 数值或参照文字
@param [in] format 保存到样式表的自定义数字格式
@param [in] textCell 是否生成不经过数字格式化的文本单元格
@return 文件是否完整写入
*/
static bool MakeFormattedWorkbook(const QString& path, const QString& value,
    const QString& format, bool textCell)
{
    std::vector<std::pair<QByteArray, QByteArray>> entries;
    entries.push_back(std::make_pair(QByteArray("xl/workbook.xml"),
        QByteArray("<workbook><sheets><sheet name=\"Sheet1\" id=\"rId1\"/></sheets></workbook>")));
    entries.push_back(std::make_pair(QByteArray("xl/_rels/workbook.xml.rels"),
        QByteArray("<Relationships><Relationship Id=\"rId1\" Target=\"worksheets/sheet1.xml\"/></Relationships>")));
    entries.push_back(std::make_pair(QByteArray("xl/styles.xml"),
        QByteArray("<styleSheet><numFmts><numFmt numFmtId=\"164\" formatCode=\"") +
        format.toHtmlEscaped().toUtf8() + "\"/></numFmts><cellXfs><xf numFmtId=\"164\">"
        "<alignment horizontal=\"right\" vertical=\"top\"/></xf></cellXfs></styleSheet>"));
    const QByteArray cell = textCell ? QByteArray(" t=\"inlineStr\"><is><t>") +
        value.toHtmlEscaped().toUtf8() + "</t></is>" :
        QByteArray("><v>") + value.toHtmlEscaped().toUtf8() + "</v>";
    entries.push_back(std::make_pair(QByteArray("xl/worksheets/sheet1.xml"),
        QByteArray("<worksheet><cols><col min=\"1\" max=\"1\" width=\"50\"/></cols>"
            "<sheetData><row r=\"1\" ht=\"30\"><c r=\"A1\"") + cell +
        "</c></row></sheetData></worksheet>"));
    return makeOfficeZip(path, entries);
}

bool makeBmp(const QString& path)
{
    const int width = 32;
    const int height = 24;
    const int rowBytes = width * 3;
    QByteArray bytes;
    bytes.append("BM", 2);
    append32(&bytes, 54 + rowBytes * height);
    append16(&bytes, 0);
    append16(&bytes, 0);
    append32(&bytes, 54);
    append32(&bytes, 40);
    append32(&bytes, width);
    append32(&bytes, height);
    append16(&bytes, 1);
    append16(&bytes, 24);
    append32(&bytes, 0);
    append32(&bytes, rowBytes * height);
    append32(&bytes, 2835);
    append32(&bytes, 2835);
    append32(&bytes, 0);
    append32(&bytes, 0);
    for (int y = 0; y < height; ++y)
    {
        for (int x = 0; x < width; ++x)
        {
            const unsigned char channel = y >= 16 ? 0 : 255;
            bytes.append(static_cast<char>(channel));
            bytes.append(static_cast<char>(channel));
            bytes.append(static_cast<char>(channel));
        }
    }
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QString sha256(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return QStringLiteral("unavailable");
    }
    return QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex();
}

BpcCommand command(BpcCommandType type)
{
    BpcCommand value;
    BpcDefaultCommand(&value);
    value.type = type;
    return value;
}

bool importPaths(Probe* probe, const std::vector<std::string>& paths, Reply* reply)
{
    std::vector<const char*> pointers;
    for (size_t index = 0; index < paths.size(); ++index)
    {
        pointers.push_back(paths[index].c_str());
    }
    BpcCommand value = command(BpcImportFiles);
    value.paths = pointers.empty() ? nullptr : pointers.data();
    value.pathCount = static_cast<uint32_t>(pointers.size());
    return probe->submit(value, reply);
}

bool addOne(Probe* probe, const std::string& path, Reply* reply)
{
    std::vector<std::string> paths(1, path);
    return importPaths(probe, paths, reply) && reply->result == 0 &&
        reply->files.size() == 1 && reply->files[0].id != 0;
}

bool parseIds(const std::string& expression, std::vector<int>* ids, std::string* detail)
{
    const QString value = QString::fromUtf8(expression.c_str()).trimmed();
    if (value.isEmpty())
    {
        *detail = "Selected test IDs are empty";
        return false;
    }
    std::set<int> chosen;
    const QStringList groups = value.split(',');
    for (int index = 0; index < groups.size(); ++index)
    {
        const QString group = groups[index].trimmed();
        const int dash = group.indexOf('-');
        bool firstValid = false;
        bool lastValid = false;
        const int first = (dash < 0 ? group : group.left(dash)).toInt(&firstValid);
        const int last = dash < 0 ? first : group.mid(dash + 1).toInt(&lastValid);
        if (dash < 0)
        {
            lastValid = firstValid;
        }
        if (!firstValid || !lastValid || first <= 0 || last < first || last > 100000)
        {
            *detail = "Invalid selected test ID expression";
            return false;
        }
        for (int id = first; id <= last; ++id)
        {
            bool found = false;
            const std::vector<TestCaseInfo>& known = BatchPrinterTestRunner::cases();
            for (size_t item = 0; item < known.size(); ++item)
            {
                found = found || known[item].id == id;
            }
            if (!found)
            {
                *detail = "Unknown selected test ID: " + std::to_string(id);
                return false;
            }
            chosen.insert(id);
        }
    }
    ids->assign(chosen.begin(), chosen.end());
    return !ids->empty();
}

struct CaseResult
{
    CaseResult() : passed(false)
    {

    }
    bool passed;
    std::string detail;
};

CaseResult runUiSmokeOnGuiThread()
{
    CaseResult result;
    BatchPrinter window;
    window.show();
    QApplication::processEvents();
    const QTableWidget* files = window.findChild<QTableWidget*>();
    const QLineEdit* directory = window.findChild<QLineEdit*>(QStringLiteral("directoryEdit"));
    const QPushButton* start = window.findChild<QPushButton*>(QStringLiteral("primary"));
    result.passed = files != nullptr && directory != nullptr && start != nullptr &&
        files->columnCount() == 10 && files->rowCount() == 0 && window.acceptDrops();
    window.close();
    QElapsedTimer elapsed;
    elapsed.start();
    while (window.isVisible() && elapsed.elapsed() < 10000)
    {
        QApplication::processEvents();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    result.passed = result.passed && !window.isVisible();
    result.detail = "App sources compiled into Test; initial controls and async close checked";
    return result;
}

struct UiRunState
{
    UiRunState() : finished(false)
    {

    }
    std::mutex mutex;
    std::condition_variable changed;
    bool finished;
    CaseResult result;
};

CaseResult runUiSmoke(const std::function<CaseResult()>& action = &runUiSmokeOnGuiThread)
{
    QCoreApplication* application = QCoreApplication::instance();
    if (application == nullptr)
    {
        CaseResult missing;
        missing.detail = "QApplication is not initialized";
        return missing;
    }
    if (QThread::currentThread() == application->thread())
    {
        return action();
    }
    const std::shared_ptr<UiRunState> state(new UiRunState);
    QTimer::singleShot(0, application, [state, action]()
    {
        try
        {
            state->result = action();
        }
        catch (...)
        {
            state->result.detail = "Unhandled GUI test exception";
        }
        std::lock_guard<std::mutex> lock(state->mutex);
        state->finished = true;
        state->changed.notify_all();
    });
    std::unique_lock<std::mutex> lock(state->mutex);
    if (!state->changed.wait_for(lock, std::chrono::seconds(15), [state]()
        { return state->finished; }))
    {
        CaseResult timeout;
        timeout.detail = "GUI thread did not finish smoke test";
        return timeout;
    }
    return state->result;
}

/** 验证 Esc 与关闭按钮使用相同的异步取消协议
@return 窗口必须等清理完成后再销毁
*/
CaseResult RunPreviewEscapeOnGuiThread()
{
    CaseResult result;
    int canceled = 0;
    QPointer<BatchPrinterPreviewDialog> dialog = new BatchPrinterPreviewDialog;
    BatchPrinterPreviewParam param;
    param.loading = true;
    param.cancel = [&canceled]() { ++canceled; };
    dialog->updatePreview(param);
    dialog->show();
    QApplication::processEvents();
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(dialog, &escape);
    result.passed = canceled == 1 && dialog && dialog->isVisible();
    if (dialog)
    {
        dialog->finishAndClose();
    }
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    result.passed = result.passed && dialog.isNull();
    result.detail = "Esc requests cancellation and keeps the preview alive until cleanup completes";
    return result;
}

/** 验证多位页码完整提交前不发起加载
@return 输入第 20 页只提交一次，Enter 不误触工具按钮
*/
static CaseResult RunPreviewPageInputOnGuiThread()
{
    CaseResult result;
    int requests = 0;
    int buttonClicks = 0;
    uint requestedPage = 0;
    QPointer<BatchPrinterPreviewDialog> dialog = new BatchPrinterPreviewDialog;
    BatchPrinterPreviewParam param;
    param.pageCount = 30;
    /** 接收一次翻页请求并模拟立即进入加载状态
    @param [in] page 0 基页号
    */
    param.changePage = [&](uint page)
    {
        ++requests;
        requestedPage = page;
        param.pageIndex = page;
        param.loading = true;
        dialog->updatePreview(param);
    };
    dialog->updatePreview(param);
    dialog->show();
    QApplication::processEvents();
    const QList<QPushButton*> buttons = dialog->findChildren<QPushButton*>();
    for (int index = 0; index < buttons.size(); ++index)
    {
        QObject::connect(buttons[index], &QPushButton::clicked, dialog.data(), [&buttonClicks]() { ++buttonClicks; });
    }
    QSpinBox* page = dialog->findChild<QSpinBox*>();
    QLineEdit* editor = page == nullptr ? nullptr : page->findChild<QLineEdit*>();
    result.passed = page && editor;
    if (result.passed)
    {
        page->setFocus();
        editor->selectAll();
        QKeyEvent first(QEvent::KeyPress, Qt::Key_2, Qt::NoModifier, QStringLiteral("2"));
        QApplication::sendEvent(editor, &first);
        result.passed = requests == 0 && page->isEnabled();
        if (result.passed)
        {
            QKeyEvent second(QEvent::KeyPress, Qt::Key_0, Qt::NoModifier, QStringLiteral("0"));
            QApplication::sendEvent(editor, &second);
            result.passed = requests == 0 && page->isEnabled();
            QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
            QApplication::sendEvent(editor, &enter);
            result.passed = result.passed && requests == 1 && requestedPage == 19 &&
                !page->isEnabled() && dialog && dialog->isVisible() && buttonClicks == 0;
        }
    }
    if (dialog)
    {
        dialog->finishAndClose();
    }
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    result.passed = result.passed && dialog.isNull();
    result.detail = "Typing page 20 submits only page index 19 on Enter; no toolbar action or premature load";
    return result;
}

/** 在 GUI 线程处理异步结果，直到条件满足或超时
@param [in] ready 完成条件
@return 十秒内满足条件返回 true
*/
bool WaitForUi(const std::function<bool()>& ready)
{
    QElapsedTimer timer;
    timer.start();
    while (!ready() && timer.elapsed() < 10000)
    {
        QApplication::processEvents();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return ready();
}

/** 验证预览和修改份数时保留列表控件，完整数字提交前不发命令
@param [in] folder 已准备 200 个图片的测试目录
@return 实际窗口和 Core 协作的验证结果
*/
CaseResult RunTableUpdatesOnGuiThread(const QString& folder)
{
    CaseResult result;
    BatchPrinter window;
    window.show();
    int completed = 0;
    int lastResult = -1;
    QObject::connect(&window, &BatchPrinter::coreEvent, &window,
        [&completed, &lastResult](const BatchPrinterUiEventPtr& event)
    {
        if (event->type == BpcCompleted)
        {
            completed = event->command;
            lastResult = event->result;
        }
    }, Qt::QueuedConnection);
    QTableWidget* table = window.findChild<QTableWidget*>();
    QLineEdit* directory = window.findChild<QLineEdit*>(QStringLiteral("directoryEdit"));
    QPushButton* scan = nullptr;
    const QList<QPushButton*> buttons = window.findChildren<QPushButton*>();
    for (int index = 0; index < buttons.size(); ++index)
    {
        if (buttons[index]->text() == QStringLiteral("扫描"))
        {
            scan = buttons[index];
        }
    }
    result.passed = table && directory && scan && WaitForUi([&completed]()
        { return completed == BpcRefreshPrinters; });
    if (result.passed)
    {
        directory->setText(folder);
        scan->click();
        result.passed = WaitForUi([&completed]() { return completed == BpcScanDirectory; }) &&
            lastResult == 0 && table->rowCount() == 200;
    }
    if (result.passed)
    {
        QPointer<QSpinBox> copies = qobject_cast<QSpinBox*>(table->cellWidget(0, 4));
        QPushButton* preview = qobject_cast<QPushButton*>(table->cellWidget(0, 1));
        result.passed = copies && preview;
        if (result.passed)
        {
            preview->click();
            result.passed = WaitForUi([&completed]() { return completed == BpcPreview; }) &&
                lastResult == 0 && copies && table->cellWidget(0, 4) == copies;
        }
        if (result.passed)
        {
            const QList<QDialog*> dialogs = window.findChildren<QDialog*>();
            bool showsSettings = false;
            for (int index = 0; index < dialogs.size(); ++index)
            {
                if (dialogs[index]->windowTitle().contains(table->item(0, 2)->text()))
                    for (auto label : dialogs[index]->findChildren<QLabel*>())
                        if (label->text().contains(QStringLiteral("1 份")) && label->text().contains(QStringLiteral("纵向")))
                            showsSettings = true;
                dialogs[index]->close();
            }
            if (!showsSettings) { result.passed = false; result.detail = "Missing preview file or settings"; return result; }
            completed = 0;
            QLineEdit* editor = copies->findChild<QLineEdit*>();
            copies->setFocus();
            editor->selectAll();
            QKeyEvent first(QEvent::KeyPress, Qt::Key_2, Qt::NoModifier, QStringLiteral("2"));
            QApplication::sendEvent(editor, &first);
            QApplication::processEvents();
            result.passed = completed == 0 && table->isEnabled() && copies;
            if (result.passed)
            {
                QKeyEvent second(QEvent::KeyPress, Qt::Key_5, Qt::NoModifier, QStringLiteral("5"));
                QApplication::sendEvent(editor, &second);
                QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                QApplication::sendEvent(editor, &enter);
                result.passed = WaitForUi([&completed]() { return completed == BpcApplyOptions; }) &&
                    lastResult == 0 && copies && copies->value() == 25 && table->cellWidget(0, 4) == copies;
            }
        }
    }
    window.close();
    result.passed = WaitForUi([&window]() { return !window.isVisible(); }) && result.passed;
    result.detail = "200 rows keep their editors after preview; two-digit copies commit only after Enter";
    return result;
}

/** 验证实际产品忙碌时的页码锁定或主窗口取消协议
@param [in] folder 包含 pages.pdf 和两个图片的测试目录
@param [in] cancelFromMain 是否测试主窗口取消按钮
@return 界面、文件勾选及 Core 完成状态的核对结果
*/
static CaseResult RunPreviewStateOnGuiThread(const QString& folder, bool cancelFromMain)
{
    CaseResult result;
    int completed = 0;
    int lastResult = -1;
    QImage lastImage;
    BatchPrinter window;
    window.show();
    /** 保存最近完成的命令与图像，用于独立核对界面显示
    @param [in] event 已复制的 Core 事件
    */
    QObject::connect(&window, &BatchPrinter::coreEvent, &window,
        [&completed, &lastResult, &lastImage](const BatchPrinterUiEventPtr& event)
    {
        if (event->type == BpcCompleted)
        {
            completed = event->command;
            lastResult = event->result;
            if (event->command == BpcPreview)
            {
                lastImage = event->image;
            }
        }
    }, Qt::QueuedConnection);
    QTableWidget* table = window.findChild<QTableWidget*>();
    QLineEdit* directory = window.findChild<QLineEdit*>(QStringLiteral("directoryEdit"));
    QPushButton* scan = nullptr;
    QPushButton* stop = nullptr;
    const QList<QPushButton*> buttons = window.findChildren<QPushButton*>();
    for (int index = 0; index < buttons.size(); ++index)
    {
        if (buttons[index]->text() == QStringLiteral("扫描"))
        {
            scan = buttons[index];
        }
        if (buttons[index]->text() == QStringLiteral("停止本批") || buttons[index]->text() == QStringLiteral("取消操作"))
        {
            stop = buttons[index];
        }
    }
    result.passed = table && directory && scan && stop && WaitForUi([&completed]() { return completed == BpcRefreshPrinters; });
    if (result.passed)
    {
        directory->setText(folder);
        scan->click();
        result.passed = WaitForUi([&completed]() { return completed == BpcScanDirectory; }) &&
            lastResult == 0 && table->rowCount() == 3;
    }
    int pdfRow = -1;
    if (result.passed)
    {
        for (int row = 0; row < table->rowCount(); ++row)
        {
            if (table->item(row, 2)->text() == QStringLiteral("pages.pdf"))
            {
                pdfRow = row;
            }
        }
        result.passed = pdfRow >= 0;
    }
    if (result.passed)
    {
        QPushButton* preview = qobject_cast<QPushButton*>(table->cellWidget(pdfRow, 1));
        result.passed = preview != nullptr;
        if (result.passed)
        {
            completed = 0;
            preview->click();
            QPointer<QDialog> dialog = window.findChild<QDialog*>();
            result.passed = dialog && dialog->isVisible();
            if (result.passed && cancelFromMain)
            {
                stop->click();
                result.passed = WaitForUi([&completed]() { return completed == BpcPreview; }) &&
                    (!dialog || !dialog->isVisible()) && table->isEnabled();
            }
            else if (result.passed)
            {
                result.passed = WaitForUi([&completed]() { return completed == BpcPreview; }) && lastResult == 0;
                QSpinBox* page = dialog ? dialog->findChild<QSpinBox*>() : nullptr;
                result.passed = result.passed && page && page->maximum() == 2 && page->value() == 1;
                if (result.passed)
                {
                    const QImage firstImage = lastImage;
                    completed = 0;
                    scan->click();
                    result.passed = !page->isEnabled() && !table->isEnabled();
                    QKeyEvent next(QEvent::KeyPress, Qt::Key_Up, Qt::NoModifier);
                    QApplication::sendEvent(page, &next);
                    result.passed = result.passed && page->value() == 1 &&
                        WaitForUi([&completed]() { return completed == BpcScanDirectory; }) &&
                        page->isEnabled() && lastImage == firstImage;
                    if (result.passed)
                    {
                        completed = 0;
                        page->stepUp();
                        result.passed = WaitForUi([&completed]() { return completed == BpcPreview; }) &&
                            lastResult == 0 && page->value() == 2 && !lastImage.isNull() && lastImage != firstImage;
                    }
                }
            }
        }
        result.passed = result.passed && table->rowCount() == 3 &&
            table->item(pdfRow, 0)->checkState() == Qt::Checked;
    }
    window.close();
    const bool closed = WaitForUi([&window]() { return !window.isVisible(); });
    result.passed = result.passed && closed;
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    result.detail = cancelFromMain ? "Main Cancel closes preview after completion; imported files and checks remain" :
        "Busy scan locks preview page; idle navigation resumes and renders the distinct second page";
    return result;
}

// 用相同底色比较两个实际控件的图标、透明边缘和状态色，排除父窗口背景差异。
QImage renderTitleButton(QPushButton* button, QStyle::State state)
{
    QStyleOptionButton option;
    option.initFrom(button);
    option.state = QStyle::State_Enabled | state;
    option.text = button->text();
    option.icon = button->icon();
    option.iconSize = button->iconSize();
    QImage image(button->size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    button->style()->drawControl(QStyle::CE_PushButton, &option, &painter, button);
    return image;
}

CaseResult runCase(int id, const QString& root)
{
    CaseResult result;
    if (id == BatchPrinterTestUiSmoke)
    {
        return runUiSmoke();
    }
    if (id == BatchPrinterTestAccountPanel)
    {
        return runUiSmoke([]() -> CaseResult
        {
            BatchPrinterCoreAccountConfig config;
            BatchPrinterAccountBridge account(config, false);
            BatchPrinter window(nullptr, &account);
            window.show();
            QWidget* bar = window.menuWidget();
            QPushButton* entry = window.findChild<QPushButton*>("accountEntry");
            QPushButton* minimize = window.findChild<QPushButton*>("windowMinimize");
            QTableWidget* list = window.findChild<QTableWidget*>();
            const auto popup = []() -> QWidget*
            {
                for (QWidget* widget : QApplication::topLevelWidgets())
                    if (widget->isVisible() && widget->findChild<QWidget*>("batchPrinterAccountView")) return widget;
                return nullptr;
            };
            CaseResult checked;
            checked.detail = "Account button in the right title bar, before minimize";
            checked.passed = bar && entry && minimize && list && bar->isAncestorOf(entry) &&
                WaitForUi([&]() { return entry->isVisible() && list->isEnabled(); }) &&
                entry->mapTo(bar, QPoint()).x() >= bar->width() / 2 &&
                entry->mapTo(bar, QPoint(entry->width(), 0)).x() <= minimize->mapTo(bar, QPoint()).x();
            const QRect listRect = list ? list->geometry() : QRect();
            if (checked.passed)
            {
                checked.detail = "Opens one owned modeless account window; guest print list stays available";
                entry->click();
                checked.passed = WaitForUi([&]() { return popup() != nullptr; }) &&
                    popup()->windowModality() == Qt::NonModal && popup()->windowHandle() &&
                    popup()->windowHandle()->transientParent() == window.windowHandle() &&
                    list->isEnabled() && list->geometry() == listRect && !account.snapshot().m_authenticated;
            }
            if (checked.passed)
            {
                QWidget* dialog = popup();
                QLineEdit* login = dialog->findChild<QLineEdit*>("accountLogin");
                QLineEdit* password = dialog->findChild<QLineEdit*>("accountPassword");
                QPushButton* close = dialog->findChild<QPushButton*>("accountClose");
                QPushButton* mainClose = bar->findChild<QPushButton*>("windowClose");
                QLabel* title = dialog->findChild<QLabel*>("dialogTitle");
                QPushButton* registerButton = dialog->findChild<QPushButton*>("accountRegister");
                QPushButton* signIn = dialog->findChild<QPushButton*>("accountSignIn");
                checked.detail = "Visible login, masked password, title close and form actions";
                checked.passed = login && login->isVisible() && password && password->isVisible() &&
                    password->echoMode() == QLineEdit::Password && close && close->isVisible() && mainClose && title &&
                    registerButton && registerButton->isVisible() && signIn && signIn->isVisible();
                if (checked.passed)
                {
                    checked.detail = "Dialog close matches the main window in normal, hover and pressed states";
                    checked.passed = close->size() == mainClose->size() && close->iconSize() == mainClose->iconSize() &&
                        !close->icon().isNull() && close->text().isEmpty();
                    for (QStyle::State state : {QStyle::State(QStyle::State_Raised), QStyle::State_MouseOver | QStyle::State_Raised,
                        QStyle::State_MouseOver | QStyle::State_Sunken})
                    {
                        checked.passed = checked.passed && renderTitleButton(mainClose, state) == renderTitleButton(close, state);
                    }
                }
                if (checked.passed)
                {
                    const QPoint closeCenter = close->mapTo(dialog, close->rect().center());
                    const QPoint left = registerButton->mapTo(dialog, QPoint());
                    const QPoint right = signIn->mapTo(dialog, QPoint());
                    const int fieldBottom = password->mapTo(dialog, QPoint(0, password->height())).y();
                    const int bottomSpace = dialog->height() - right.y() - signIn->height();
                    checked.detail = "Title close click target, register left, login right, input gap and compact footer";
                    const int above = close->geometry().top() - title->geometry().top();
                    const int below = title->geometry().bottom() - close->geometry().bottom();
                    checked.passed = above >= 0 && qAbs(above - below) <= 1 && closeCenter.x() > dialog->width() - 48 &&
                        closeCenter.y() < login->mapTo(dialog, QPoint()).y() && dialog->childAt(closeCenter) == close &&
                        left.y() == right.y() && left.x() + registerButton->width() < right.x() &&
                        right.y() - fieldBottom >= 16 && bottomSpace >= 12 && bottomSpace <= 32;
                }
                if (checked.passed)
                {
                    checked.passed = password->toolTip().isEmpty();
                    checked.detail = "Repeated title click preserves draft; closing discards credentials";
                    login->setText("guest");
                    password->setText("draft");
                    entry->click();
                    checked.passed = checked.passed && popup() == dialog && password->text() == "draft" &&
                        password->toolTip().isEmpty() && login->text() == "guest";
                    close->click();
                    checked.passed = checked.passed && WaitForUi([&]() { return !popup(); });
                }
            }
            if (checked.passed)
            {
                checked.detail = "Reopen with empty fields and dismiss with Escape";
                entry->click();
                checked.passed = WaitForUi([&]() { return popup() != nullptr; });
                QLineEdit* password = checked.passed ? popup()->findChild<QLineEdit*>("accountPassword") : nullptr;
                QLineEdit* login = checked.passed ? popup()->findChild<QLineEdit*>("accountLogin") : nullptr;
                checked.passed = login && login->text().isEmpty() && password && password->text().isEmpty();
                if (checked.passed)
                {
                    popup()->activateWindow();
                    login->setFocus();
                    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
                    QApplication::sendEvent(login, &escape);
                    checked.passed = WaitForUi([&]() { return !popup(); });
                }
            }
            if (checked.passed)
            {
                checked.detail = "Closing the owner dismisses its open dialog";
                entry->click();
                checked.passed = WaitForUi([&]() { return popup() != nullptr; });
            }
            window.close();
            const bool closed = WaitForUi([&]() { return !window.isVisible() && !popup(); });
            checked.passed = checked.passed && closed;
            if (checked.passed) checked.detail = "Title entry, corner close, compact form geometry, guest printing, modeless reuse, masked credentials, Escape and owner cleanup";
            return checked;
        });
    }
    if (id == BatchPrinterTestPreviewEscape)
    {
        return runUiSmoke(&RunPreviewEscapeOnGuiThread);
    }
    if (id == BatchPrinterTestPreviewPageInput)
    {
        return runUiSmoke(&RunPreviewPageInputOnGuiThread);
    }
    if (id == BatchPrinterTestUiEventCopy)
    {
        char path[] = "C:/sample.pdf";
        char name[] = "sample.pdf";
        char extension[] = "pdf";
        char message[] = "sample message";
        char printerName[] = "sample printer";
        unsigned char pixels[16] = { 10, 20, 30, 255, 40, 50, 60, 255,
            70, 80, 90, 255, 100, 110, 120, 255 };
        BpcFile file;
        memset(&file, 0, sizeof(file));
        file.id = 7;
        file.path = path;
        file.name = name;
        file.extension = extension;
        BpcPrinter printer;
        printer.id = printerName;
        printer.isDefault = 1;
        BpcEvent event;
        memset(&event, 0, sizeof(event));
        event.type = BpcCompleted;
        event.revision = 42;
        event.message = message;
        event.files = &file;
        event.fileCount = 1;
        event.printers = &printer;
        event.printerCount = 1;
        event.pixels = pixels;
        event.width = 2;
        event.height = 2;
        event.stride = 8;
        BatchPrinterUiEvent copied(event);
        path[0] = 'X';
        name[0] = 'X';
        extension[0] = 'X';
        message[0] = 'X';
        printerName[0] = 'X';
        pixels[0] = 200;
        result.passed = copied.revision == 42 && copied.files.size() == 1 && copied.files[0].value.id == 7 &&
            copied.files[0].path == QStringLiteral("C:/sample.pdf") &&
            copied.files[0].name == QStringLiteral("sample.pdf") &&
            copied.files[0].extension == QStringLiteral("pdf") &&
            copied.files[0].value.path == nullptr &&
            copied.message == QStringLiteral("sample message") &&
            copied.defaultPrinter == QStringLiteral("sample printer") &&
            copied.image.width() == 2 && copied.image.height() == 2 &&
            copied.image.constBits()[0] == 10;
        result.detail = "GUI event owns copied strings and pixels after callback ends";
        return result;
    }
    const QString folder = QDir(root).absoluteFilePath(QString::number(id));
    if (!QDir().mkpath(folder))
    {
        result.detail = "无法创建用例目录";
        return result;
    }
    if (id == BatchPrinterTestLocalRuntime)
    {
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
        result.detail = "Linux diagnostics and device settings must stay beside the executable";
        if (Config::instance().runtimeDirectory() != QCoreApplication::applicationDirPath()) return result;
#endif
        const QString runtime = QDir(folder).filePath(QStringLiteral("程序目录"));
        const QString cwd = QDir(folder).filePath(QStringLiteral("other-working-directory"));
        result.detail = "Cannot create storage fixtures";
        if (!QDir().mkpath(runtime) || !QDir().mkpath(cwd)) return result;
        QUuid first, second;
        std::thread peer([&]() { first = Config::loadDeviceId(runtime); });
        second = Config::loadDeviceId(runtime);
        peer.join();
        result.detail = "Device identity must be local, complete and stable after concurrent startup";
        if (first.isNull() || first != second || Config::loadDeviceId(runtime) != first ||
            !QFileInfo::exists(QDir(runtime).filePath("BatchPrinter.ini"))) return result;
        const QString badDir = QDir(folder).filePath("invalid-config");
        if (!QDir().mkpath(badDir)) return result;
        QFile invalid(QDir(badDir).filePath("BatchPrinter.ini"));
        if (!invalid.open(QIODevice::WriteOnly) || invalid.write("[account]\ndevice=invalid\n") < 0) return result;
        invalid.close();
        if (!Config::loadDeviceId(badDir).isNull() || !Config::loadDeviceId(QStringLiteral(".")).isNull()) return result;
        QProcess child;
        child.setWorkingDirectory(cwd);
        const QString quietDir = QDir(folder).filePath(QStringLiteral("quiet"));
        if (!QDir().mkpath(quietDir)) return result;
        result.detail = "Only an independent debug argument after the executable name enables logging";
        if (Config::debugLoggingEnabled(QStringList() << "debug" << "nodebug" << "debug.txt") ||
            !Config::debugLoggingEnabled(QStringList() << "BatchPrinter" << "DeBuG")) return result;
        child.start(QCoreApplication::applicationFilePath(), QStringList() << "--probe-local-diagnostics" << quietDir);
        result.detail = "Default startup must leave the runtime directory empty even when a component logs";
        if (!child.waitForStarted(10000) || !child.waitForFinished(15000) ||
            child.exitStatus() != QProcess::NormalExit || child.exitCode() != 0 ||
            !QDir(quietDir).entryList(QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden).isEmpty()) return result;
        child.start(QCoreApplication::applicationFilePath(), QStringList() << "--probe-local-diagnostics" << runtime << "DeBuG");
        result.detail = "Diagnostic subprocess must exit normally";
        if (!child.waitForStarted(10000) || !child.waitForFinished(15000) ||
            child.exitStatus() != QProcess::NormalExit || child.exitCode() != 0) return result;
        QDirIterator logs(runtime, QStringList() << "*.0.log", QDir::Files, QDirIterator::Subdirectories);
        QByteArray content;
        while (logs.hasNext())
        {
            QFile file(logs.next());
            if (file.open(QIODevice::ReadOnly)) content += file.readAll();
        }
        result.detail = "Local startup/shutdown, Qt warning and DialogManager diagnostics; unrelated working directory stays empty";
        result.passed = content.contains("BatchPrinter 1.1 started") && content.contains("BatchPrinter 1.1 stopped") &&
            content.contains("BatchPrinter application diagnostic probe") &&
            content.contains("BatchPrinter Qt diagnostic probe") && content.contains("DialogManager:") &&
            content.contains("28955") && QDir(cwd).entryList(QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden).isEmpty();
        return result;
    }
    const QString aPath = QDir(folder).absoluteFilePath("a.bmp");
    const QString zPath = QDir(folder).absoluteFilePath("z.bmp");
    if (!makeBmp(aPath) || !makeBmp(zPath))
    {
        result.detail = "无法生成 BMP 素材";
        return result;
    }
    const std::string a = aPath.toUtf8().constData();
    const std::string z = zPath.toUtf8().constData();
    const std::string directory = folder.toUtf8().constData();
    if (id == BatchPrinterTestUiTableUpdates)
    {
        for (int index = 0; index < 198; ++index)
        {
            if (!makeBmp(QDir(folder).absoluteFilePath("item" + QString::number(index) + ".bmp")))
            {
                result.detail = "Cannot create UI batch fixtures";
                return result;
            }
        }
        return runUiSmoke([folder]() { return RunTableUpdatesOnGuiThread(folder); });
    }
    if (id == BatchPrinterTestPreviewBusyNavigation || id == BatchPrinterTestPreviewMainCancel)
    {
        {
            QPdfWriter writer(QDir(folder).absoluteFilePath(QStringLiteral("pages.pdf")));
            writer.setResolution(72);
            QPainter painter(&writer);
            if (!painter.isActive())
            {
                result.detail = "Cannot create preview state PDF";
                return result;
            }
            painter.fillRect(QRect(72, 72, 180, 140), Qt::black);
            if (!writer.newPage())
            {
                result.detail = "Cannot create preview state second page";
                return result;
            }
            painter.fillRect(QRect(250, 600, 150, 100), Qt::black);
        }
        return runUiSmoke([folder, id]() { return RunPreviewStateOnGuiThread(folder, id == BatchPrinterTestPreviewMainCancel); });
    }
    Probe probe;
    Reply reply;
    if (id == BatchPrinterTestStressCreate)
    {
        result.passed = true;
        for (int repeat = 0; repeat < 20 && result.passed; ++repeat)
        {
            Probe instance;
            result.passed = instance.create() && instance.close();
        }
        result.detail = "20 次独立创建和关闭";
        return result;
    }
    if (id == BatchPrinterTestStressImport)
    {
        result.passed = true;
        for (int repeat = 0; repeat < 10 && result.passed; ++repeat)
        {
            Probe instance;
            result.passed = instance.create() && addOne(&instance, a, &reply) && instance.close();
        }
        result.detail = "10 次独立导入和关闭";
        return result;
    }
    if (!probe.create())
    {
        result.detail = "BpcCreate 失败";
        return result;
    }
    switch (id)
    {
    case BatchPrinterTestOfflineBatch:
    {
        BpcCommand batch = command(BpcPrint);
        batch.printer = "BatchPrinter test missing device 0bb2a4e3-7288-4ca4-86af-45e9c53bb390";
        result.passed = addOne(&probe, a, &reply) && reply.files.size() == 1 &&
            probe.submit(batch, &reply) && reply.result == 12 && reply.files.size() == 1 &&
            reply.files[0].result == 12 && reply.printStates == std::vector<int>({1, 2, 4});
        result.detail = "Without any account instance a batch reaches the printer backend and records the device error";
        break;
    }
    case BatchPrinterTestCancelBetweenFiles:
    {
        BpcCommand batch = command(BpcPrint);
        batch.printer = "BatchPrinter missing 0bb2a4e3-7288-4ca4-86af-45e9c53bb390";
        batch.intervalMs = 120000;
        const std::vector<std::string> paths = {a, z};
        result.passed = importPaths(&probe, paths, &reply);
        probe.cancelAfterFirstPrint();
        QElapsedTimer elapsed;
        elapsed.start();
        result.passed = result.passed && probe.submit(batch, &reply) && reply.result == 9 &&
            reply.files.size() == 2 && reply.files[0].status == 4 && reply.files[1].status == 5 &&
            reply.printStates == std::vector<int>({1, 1, 2, 4}) && elapsed.elapsed() < 10000;
        result.detail = "Cancellation during a 120-second interval preserves the first failure and stops the queued file";
        break;
    }
    case BatchPrinterTestShutdownRace:
    {
        std::atomic<bool> begin(false);
        std::atomic<bool> valid(true);
        auto produce = [&]()
        {
            while (!begin.load()) std::this_thread::yield();
            BpcCommand request = command(BpcSnapshot);
            for (int i = 0; i < 64; ++i)
            {
                uint64_t sequence = 0;
                const int code = BpcSubmit(probe.handle(), &request, &sequence);
                if ((code != 0 && code != 1 && code != 3) || ((code == 0) != (sequence != 0)))
                    valid.store(false);
            }
        };
        std::thread first(produce), second(produce);
        begin.store(true);
        const bool stopped = BpcRequestShutdown(probe.handle()) == 0;
        first.join();
        second.join();
        result.passed = valid.load() && stopped && probe.close();
        result.detail = "Two submitters race shutdown, rejected requests own no ID and the instance drains";
        break;
    }
    case BatchPrinterTestLifetime:
    {
        result.passed = true;
#if defined(_WIN32)
        DWORD handles = 0, finalHandles = 0;
        PROCESS_MEMORY_COUNTERS_EX before = {}, after = {};
#endif
        for (int i = 0; i < 55 && result.passed; ++i)
        {
#if defined(_WIN32)
            if (i == 5) result.passed = GetProcessHandleCount(GetCurrentProcess(), &handles) &&
                GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&before), sizeof(before));
#endif
            Probe temporary;
            result.passed = result.passed && temporary.create() && addOne(&temporary, a, &reply) && temporary.close();
        }
#if defined(_WIN32)
        result.passed = result.passed && GetProcessHandleCount(GetCurrentProcess(), &finalHandles) &&
            GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&after), sizeof(after)) &&
            finalHandles <= handles + 2 && after.PrivateUsage <= before.PrivateUsage + 12 * 1024 * 1024;
        result.detail = "50 warmed lifetimes, handles " + std::to_string(handles) + "/" + std::to_string(finalHandles) +
            ", private bytes " + std::to_string(before.PrivateUsage) + "/" + std::to_string(after.PrivateUsage);
#else
        result.detail = "55 independent create/import/shutdown cycles";
#endif
        break;
    }
    case BatchPrinterTestCreate:
    case BatchPrinterTestShutdown:
        result.passed = probe.close();
        result.detail = "创建、关闭通知和销毁";
        break;
    case BatchPrinterTestInvalidCommand:
    {
        BpcCommand value = command(BpcSnapshot);
        value.size = 1;
        uint64_t request = 123;
        result.passed = BpcSubmit(probe.handle(), &value, &request) == 2 && request == 0;
        result.detail = "错误结构尺寸须立即拒绝且请求 ID 为 0";
        break;
    }
    case BatchPrinterTestImportDedup:
    {
        std::vector<std::string> paths(2, a);
        result.passed = importPaths(&probe, paths, &reply) && reply.result == 0 &&
            reply.files.size() == 1 && reply.files[0].id != 0;
        const uint64_t existingId = result.passed ? reply.files[0].id : 0;
        result.passed = result.passed && addOne(&probe, a, &reply) &&
            reply.files[0].id == existingId;
        result.detail = "Repeated path has one stable file ID";
        break;
    }
    case BatchPrinterTestDirectoryReject:
    {
        std::vector<std::string> paths(1, directory);
        result.passed = importPaths(&probe, paths, &reply) && reply.result == 0 &&
            reply.files.empty() && reply.message.find(directory) != std::string::npos &&
            reply.message.find(BpcResultText(6)) != std::string::npos;
        result.detail = "Directory rejected; list remains empty";
        break;
    }
    case BatchPrinterTestChecked:
    {
        result.passed = addOne(&probe, a, &reply);
        if (result.passed)
        {
            const uint64_t fileId = reply.files[0].id;
            BpcCommand value = command(BpcSetChecked);
            value.fileIds = &fileId;
            value.fileIdCount = 1;
            value.flag = 0;
            result.passed = probe.submit(value, &reply) && reply.result == 0 &&
                reply.files.size() == 1 && reply.files[0].checked == 0;
            value.flag = 1;
            result.passed = result.passed && probe.submit(value, &reply) && reply.result == 0 &&
                reply.files.size() == 1 && reply.files[0].checked == 1;
        }
        result.detail = "勾选关/开后的快照必须匹配";
        break;
    }
    case BatchPrinterTestOptions:
    {
        std::vector<std::string> paths;
        paths.push_back(a);
        paths.push_back(z);
        result.passed = importPaths(&probe, paths, &reply) && reply.result == 0 && reply.files.size() == 2;
        if (result.passed)
        {
            const uint64_t first = reply.files[0].id;
            BpcCommand value = command(BpcApplyOptions);
            value.fileIds = &first;
            value.fileIdCount = 1;
            value.copies = 2;
            value.orientation = 1;
            result.passed = probe.submit(value, &reply) && reply.result == 0 &&
                reply.files.size() == 2 && reply.files[0].copies == 2 &&
                reply.files[0].orientation == 1 && reply.files[1].copies == 1 &&
                reply.files[1].orientation == 0;
        }
        result.detail = "目标行改变，未选行保持默认";
        break;
    }
    case BatchPrinterTestSort:
    {
        std::vector<std::string> paths;
        paths.push_back(z);
        paths.push_back(a);
        result.passed = importPaths(&probe, paths, &reply) && reply.result == 0 &&
            reply.files.size() == 2 && reply.files[0].name == "z.bmp";
        if (result.passed)
        {
            const uint64_t firstId = reply.files[0].id;
            BpcCommand value = command(BpcSort);
            value.sortMode = 0;
            result.passed = probe.submit(value, &reply) && reply.result == 0 &&
                reply.files.size() == 2 && reply.files[0].name == "a.bmp" &&
                reply.files[1].id == firstId;
        }
        result.detail = "按名称排序且稳定 ID 不变";
        break;
    }
    case BatchPrinterTestScanDedup:
    {
        result.passed = addOne(&probe, a, &reply);
        if (result.passed)
        {
            const uint64_t firstId = reply.files[0].id;
            BpcCommand value = command(BpcScanDirectory);
            value.directory = directory.c_str();
            result.passed = probe.submit(value, &reply) && reply.result == 0 &&
                reply.files.size() == 2 && reply.files[0].id == firstId;
            result.passed = result.passed && probe.submit(value, &reply) &&
                reply.result == 0 && reply.files.size() == 2 && reply.files[0].id == firstId;
        }
        result.detail = "扫描两次仅追加缺失文件";
        break;
    }
    case BatchPrinterTestPreview:
    case BatchPrinterTestStressPreview:
    {
        result.passed = addOne(&probe, a, &reply);
        if (result.passed)
        {
            BpcCommand value = command(BpcPreview);
            value.fileId = reply.files[0].id;
            value.dpi = 96;
            const int rounds = id == BatchPrinterTestStressPreview ? 10 : 1;
            for (int repeat = 0; repeat < rounds && result.passed; ++repeat)
            {
                result.passed = probe.submit(value, &reply) && reply.result == 0 &&
                    reply.pages == 1 && reply.width > 0 && reply.height > 0 &&
                    reply.pixelBytes >= static_cast<size_t>(reply.width) * 4 && reply.nonWhite > 0 &&
                    reply.topNonWhite > reply.bottomNonWhite * 4;
            }
        }
        result.detail = id == BatchPrinterTestStressPreview ? "10 次图片预览且方向正确" :
            "图片上半部内容保持在预览页上方";
        break;
    }
    case BatchPrinterTestPdfPreview:
    {
        const QString pdfPath = QDir(folder).absoluteFilePath("pages.pdf");
        {
            QPdfWriter writer(pdfPath);
            writer.setResolution(72);
            QPainter painter(&writer);
            if (!painter.isActive()) { result.detail = "Cannot create PDF fixture"; break; }
            painter.fillRect(QRect(72, 72, 180, 140), Qt::black);
            if (!writer.newPage()) { result.detail = "Cannot create PDF page 2"; break; }
            painter.fillRect(QRect(250, 600, 150, 100), Qt::black);
            painter.end();
        }
        result.passed = addOne(&probe, pdfPath.toUtf8().constData(), &reply);
        if (result.passed)
        {
            const uint64_t fileId = reply.files[0].id;
            for (uint32_t index = 0; index < 2 && result.passed; ++index)
            {
                BpcCommand value = command(BpcPreview);
                value.fileId = fileId;
                value.pageIndex = index;
                value.dpi = 96;
                result.passed = probe.submit(value, &reply) && reply.result == 0 &&
                    reply.pages == 2 && reply.width > 0 && reply.height > 0 && reply.nonWhite > 0 &&
                    (index == 0 ? reply.topNonWhite > reply.bottomNonWhite * 4 :
                        reply.bottomNonWhite > reply.topNonWhite * 4);
            }
            if (result.passed)
            {
                BpcCommand invalid = command(BpcPreview);
                invalid.fileId = fileId;
                invalid.pageIndex = 2;
                result.passed = probe.submit(invalid, &reply) && reply.result != 0 && reply.pixelBytes == 0;
            }
        }
        result.detail = "Two PDF pages render upright; out-of-range page fails";
        break;
    }
    case BatchPrinterTestLegacyDocPieces:
    {
        const QString docPath = QDir(folder).absoluteFilePath("piece-table.doc");
        const QString renamedPath = QDir(folder).absoluteFilePath("piece-table.docx");
        result.passed = makeLegacyDoc(docPath) && QFile::copy(docPath, renamedPath) &&
            addOne(&probe, docPath.toUtf8().constData(), &reply);
        if (result.passed)
        {
            const uint64_t docId = reply.files[0].id;
            BpcCommand preview = command(BpcPreview);
            preview.fileId = docId;
            preview.dpi = 96;
            result.passed = probe.submit(preview, &reply) && reply.result == 0 &&
                reply.pages == 1 && reply.nonWhite > 0;
        }
        if (result.passed)
        {
            const std::vector<std::string> paths(1, renamedPath.toUtf8().constData());
            result.passed = importPaths(&probe, paths, &reply) && reply.result == 0 &&
                reply.files.size() == 2;
            if (result.passed)
            {
                BpcCommand preview = command(BpcPreview);
                preview.fileId = reply.files[1].id;
                preview.dpi = 96;
                result.passed = probe.submit(preview, &reply) && reply.result == 0 &&
                    reply.pages == 1 && reply.nonWhite > 0;
            }
        }
        result.detail = "DOC piece table excludes decoy data; renamed DOCX uses actual content";
        break;
    }
    case BatchPrinterTestWpsOfficeAliases:
    {
        const QString wordZip = QDir(folder).absoluteFilePath("word.wps");
        const QString excelZip = QDir(folder).absoluteFilePath("sheet.et");
        const QString legacyDoc = QDir(folder).absoluteFilePath("old.wpt");
        const QString unsupported = QDir(folder).absoluteFilePath("unknown.wps");
        std::vector<std::pair<QByteArray, QByteArray> > wordParts;
        wordParts.push_back(std::make_pair(QByteArray("word/document.xml"),
            QByteArray("<document><body><p><r><t>WPS Writer content</t></r></p></body></document>")));
        std::vector<std::pair<QByteArray, QByteArray> > excelParts;
        excelParts.push_back(std::make_pair(QByteArray("xl/workbook.xml"),
            QByteArray("<workbook><sheets><sheet name=\"Sheet1\" id=\"rId1\"/></sheets></workbook>")));
        excelParts.push_back(std::make_pair(QByteArray("xl/_rels/workbook.xml.rels"),
            QByteArray("<Relationships><Relationship Id=\"rId1\" Target=\"worksheets/sheet1.xml\"/></Relationships>")));
        excelParts.push_back(std::make_pair(QByteArray("xl/worksheets/sheet1.xml"),
            QByteArray("<worksheet><sheetData><row r=\"1\"><c r=\"A1\" t=\"inlineStr\"><is><t>WPS table</t></is></c></row></sheetData></worksheet>")));
        result.passed = makeOfficeZip(wordZip, wordParts) && makeOfficeZip(excelZip, excelParts) &&
            makeLegacyDoc(legacyDoc) && makeLegacyDoc(unsupported);
        if (!result.passed) { result.detail = "Cannot create Office format fixtures"; break; }
        {
            QFile file(unsupported);
            if (!file.open(QIODevice::ReadWrite)) { result.passed = false; break; }
            if (!file.seek(512 * 20 + 128) || file.write("N", 1) != 1) { result.passed = false; break; }
        }
        const QStringList wordNames = QStringList() << "word.doc" << "word.docm" << "word.dotx" << "word.wps";
        const QStringList excelNames = QStringList() << "sheet.xlsx" << "sheet.xlsm" << "sheet.xltx" <<
            "sheet.et" << "sheet.ett" << "sheet.xla" << "sheet.xlam";
        const QStringList legacyNames = QStringList() << "old.doc" << "old.dot" << "old.wpt";
        std::vector<std::string> paths;
        const auto addCopies = [&](const QString& source, const QStringList& names) -> bool
        {
            for (int index = 0; index < names.size(); ++index)
            {
                const QString target = QDir(folder).absoluteFilePath(names[index]);
                if (target != source && !QFile::copy(source, target)) return false;
                paths.push_back(target.toUtf8().constData());
            }
            return true;
        };
        result.passed = addCopies(wordZip, wordNames) && addCopies(excelZip, excelNames) &&
            addCopies(legacyDoc, legacyNames) && importPaths(&probe, paths, &reply) &&
            reply.result == 0 && reply.files.size() == paths.size();
        for (size_t index = 0; result.passed && index < reply.files.size(); ++index)
        {
            BpcCommand preview = command(BpcPreview);
            preview.fileId = reply.files[index].id;
            preview.dpi = 96;
            result.passed = probe.submit(preview, &reply) && reply.result == 0 &&
                reply.pages == 1 && reply.nonWhite > 0;
        }
        if (result.passed)
        {
            const std::vector<std::string> invalidPaths(1, unsupported.toUtf8().constData());
            result.passed = importPaths(&probe, invalidPaths, &reply) && reply.result == 0 &&
                reply.files.size() == paths.size() + 1;
            if (result.passed)
            {
                BpcCommand preview = command(BpcPreview);
                preview.fileId = reply.files.back().id;
                result.passed = probe.submit(preview, &reply) && reply.result != 0 && reply.pixelBytes == 0;
            }
        }
        result.detail = "WPS/ET aliases use actual OOXML or OLE content; unknown native stream fails visibly";
        break;
    }
    case BatchPrinterTestWordHeadersFooters:
    {
        std::vector<std::string> paths;
        for (int variant = 0; variant < 5; ++variant)
        {
            const QString path = QDir(folder).absoluteFilePath(
                QString::fromStdString("headers-" + std::to_string(variant) + ".docx"));
            result.passed = MakeWordHeaderFooterFixture(path, variant);
            if (!result.passed) break;
            paths.push_back(path.toUtf8().constData());
        }
        result.passed = result.passed && importPaths(&probe, paths, &reply) &&
            reply.result == 0 && reply.files.size() == 5;
        uint64_t hashes[3][3] = {{0}};
        for (size_t variant = 0; variant < 3 && result.passed; ++variant)
        {
            for (uint32_t pageIndex = 0; pageIndex < 3 && result.passed; ++pageIndex)
            {
                BpcCommand preview = command(BpcPreview);
                preview.fileId = reply.files[variant].id;
                preview.pageIndex = pageIndex;
                preview.dpi = 24;
                result.passed = probe.submit(preview, &reply) && reply.result == 0 &&
                    reply.pages == 3 && reply.nonWhite > 0;
                if (result.passed) hashes[variant][pageIndex] = reply.pixelHash;
            }
        }
        if (result.passed)
        {
            for (size_t pageIndex = 0; pageIndex < 3; ++pageIndex)
            {
                result.passed = result.passed &&
                    hashes[0][pageIndex] == hashes[1][pageIndex] &&
                    hashes[0][pageIndex] != hashes[2][pageIndex];
            }
            result.passed = result.passed && hashes[2][0] == hashes[2][1] &&
                hashes[2][1] == hashes[2][2];
        }
        for (size_t variant = 3; variant < 5 && result.passed; ++variant)
        {
            BpcCommand preview = command(BpcPreview);
            preview.fileId = reply.files[variant].id;
            preview.dpi = 24;
            result.passed = probe.submit(preview, &reply) && reply.result != 0 &&
                reply.pixelBytes == 0;
        }
        result.detail = "Three pages and two sections: generated PAGE/NUMPAGES/SECTIONPAGES match independent literal page pixels; missing/unknown parts fail";
        break;
    }
    case BatchPrinterTestDeflate:
    {
        const QByteArray xml = QByteArray("<document><body>") + QByteArray(150000, ' ') +
            "<p><r><t>BatchPrinter ZIP regression</t></r></p></body></document>";
        std::vector<std::pair<QByteArray, QByteArray>> entries(1, std::make_pair(QByteArray("word/document.xml"), xml));
        const OfficeZipFormat formats[] = { OfficeStored, OfficeDeflated, OfficeDeflatedBadCrc };
        std::vector<std::string> paths;
        result.passed = true;
        for (int index = 0; index < 3 && result.passed; ++index)
        {
            const QString path = QDir(folder).filePath(QStringLiteral("part%1.docx").arg(index));
            result.passed = makeOfficeZip(path, entries, formats[index]);
            paths.push_back(path.toUtf8().constData());
        }
        result.passed = result.passed && importPaths(&probe, paths, &reply) && reply.result == 0 && reply.files.size() == 3;
        const auto files = reply.files;
        uint64_t referenceHash = 0;
        for (int index = 0; index < 3 && result.passed; ++index)
        {
            BpcCommand preview = command(BpcPreview);
            preview.fileId = files[index].id;
            preview.dpi = 24;
            result.passed = probe.submit(preview, &reply);
            if (index == 2) result.passed = result.passed && reply.result != 0 && reply.pixelBytes == 0;
            else
            {
                result.passed = result.passed && reply.result == 0 && reply.pixelBytes != 0;
                if (index == 0) referenceHash = reply.pixelHash;
                else result.passed = result.passed && referenceHash == reply.pixelHash;
            }
        }
        result.detail = "Stored and multi-chunk deflated Office members match; invalid CRC yields no page";
        break;
    }
    case BatchPrinterTestOfficeZipComment:
    {
        const QString reference = QDir(folder).absoluteFilePath(QStringLiteral("reference.docx"));
        const QByteArray name("word/document.xml");
        const QByteArray xml("<document><body><p><r><t>Office ZIP comment sample</t></r></p></body></document>");
        std::vector<std::pair<QByteArray, QByteArray>> entries;
        entries.push_back(std::make_pair(name, xml));
        result.passed = makeOfficeZip(reference, entries);
        QFile input(reference);
        result.passed = result.passed && input.open(QIODevice::ReadOnly);
        const QByteArray original = result.passed ? input.readAll() : QByteArray();
        input.close();
        std::vector<std::string> paths(1, reference.toUtf8().constData());
        for (int variant = 0; variant < 4 && result.passed; ++variant)
        {
            QByteArray bytes = original;
            const size_t realEnd = static_cast<size_t>(original.size() - 22);
            if (variant < 2)
            {
                const QByteArray prefix("Legal archive comment containing an end marker: ");
                QByteArray fake(22, '\0');
                put32(&fake, 0, 0x06054b50);
                if (variant == 1)
                {
                    const uint32_t directoryOffset = 30 + name.size() + xml.size();
                    put16(&fake, 8, 1);
                    put16(&fake, 10, 1);
                    put32(&fake, 12, original.size() + prefix.size() - directoryOffset);
                    put32(&fake, 16, directoryOffset);
                }
                const QByteArray comment = prefix + fake;
                put16(&bytes, realEnd + 20, static_cast<uint16_t>(comment.size()));
                bytes += comment;
            }
            else if (variant == 2)
            {
                put16(&bytes, realEnd + 20, 1);
            }
            else
            {
                const int offset = 30 + name.size() + 40;
                bytes[offset] = static_cast<char>(bytes.at(offset) ^ 1);
            }
            const QString path = QDir(folder).absoluteFilePath(QString::fromStdString("comment-" + std::to_string(variant) + ".docx"));
            QFile output(path);
            result.passed = output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size();
            paths.push_back(path.toUtf8().constData());
        }
        result.passed = result.passed && importPaths(&probe, paths, &reply) && reply.result == 0 && reply.files.size() == 5;
        uint64_t referenceHash = 0;
        for (size_t index = 0; index < paths.size() && result.passed; ++index)
        {
            result.detail = "ZIP comment fixture=" + std::to_string(index);
            BpcCommand preview = command(BpcPreview);
            preview.fileId = reply.files[index].id;
            result.passed = probe.submit(preview, &reply);
            if (index < 3)
            {
                result.passed = result.passed && reply.result == 0 && reply.pages == 1 && reply.nonWhite > 0;
                if (index == 0)
                {
                    referenceHash = reply.pixelHash;
                }
                else
                {
                    result.passed = result.passed && reply.pixelHash == referenceHash;
                }
            }
            else
            {
                result.passed = result.passed && reply.result != 0 && reply.pixelBytes == 0;
            }
        }
        if (result.passed)
        {
            result.detail = "Two fake end markers in valid comments preserve document pixels; broken comment/CRC fail";
        }
        break;
    }
    case BatchPrinterTestRtfGbkTrail:
    case BatchPrinterTestUtf8BomValidation:
    case BatchPrinterTestCsvQuotedBoundary:
    {
        QStringList names;
        std::vector<QByteArray> values;
        std::vector<int> references;
        if (id == BatchPrinterTestRtfGbkTrail)
        {
            names << "reference.txt" << "escaped.rtf" << "ascii.txt" << "ascii.rtf" << "invalid.rtf";
            values.push_back(QStringLiteral("丂A中文").toUtf8());
            values.push_back("{\\rtf1\\ansi\\ansicpg936 \\'81\\'40\\'41\\'d6\\'d0\\'ce\\'c4}");
            values.push_back("ABC");
            values.push_back("{\\rtf1\\ansi \\'41\\'42\\'43}");
            values.push_back("{\\rtf1\\ansi\\ansicpg936 \\'81}");
            const int expected[] = { 0, 0, 2, 2, -1 };
            references.assign(expected, expected + 5);
        }
        else if (id == BatchPrinterTestUtf8BomValidation)
        {
            names << "reference.txt" << "gbk.txt" << "marked-valid.txt" << "marked-invalid.txt";
            values.push_back(QStringLiteral("丂").toUtf8());
            values.push_back(QByteArray::fromHex("8140"));
            values.push_back(QByteArray::fromHex("efbbbf") + values[0]);
            values.push_back(QByteArray::fromHex("efbbbf8140"));
            const int expected[] = { 0, 0, 0, -1 };
            references.assign(expected, expected + 4);
        }
        else
        {
            names << "reference.txt" << "valid.csv" << "junk.csv" << "space.csv" << "tab.csv" << "unclosed.csv";
            values.push_back("a\"b  |  c,d\nline1 line2  |  ");
            values.push_back("\"a\"\"b\",\"c,d\"\r\n\"line1\r\nline2\",\"\"");
            values.push_back("\"alpha\"junk,b");
            values.push_back("\"alpha\" ,b");
            values.push_back("\"alpha\"\t,b");
            values.push_back("\"alpha\"\"");
            const int expected[] = { 0, 0, -1, -1, -1, -1 };
            references.assign(expected, expected + 6);
        }
        result.passed = true;
        std::vector<std::string> paths;
        for (int index = 0; index < names.size() && result.passed; ++index)
        {
            const QString path = QDir(folder).absoluteFilePath(names[index]);
            QFile output(path);
            result.passed = output.open(QIODevice::WriteOnly) && output.write(values[index]) == values[index].size();
            paths.push_back(path.toUtf8().constData());
        }
        result.passed = result.passed && importPaths(&probe, paths, &reply) &&
            reply.result == 0 && reply.files.size() == paths.size();
        std::vector<uint64_t> hashes(paths.size(), 0);
        for (size_t index = 0; index < paths.size() && result.passed; ++index)
        {
            result.detail = "Text boundary fixture: " + names[static_cast<int>(index)].toStdString();
            BpcCommand preview = command(BpcPreview);
            preview.fileId = reply.files[index].id;
            preview.dpi = 96;
            result.passed = probe.submit(preview, &reply);
            if (references[index] < 0)
            {
                result.passed = result.passed && reply.result != 0 && reply.pixelBytes == 0;
            }
            else
            {
                result.passed = result.passed && reply.result == 0 && reply.pages == 1 && reply.nonWhite > 0;
                hashes[index] = reply.pixelHash;
                if (references[index] != static_cast<int>(index))
                {
                    result.passed = result.passed && hashes[index] == hashes[references[index]];
                }
            }
        }
        if (result.passed)
        {
            result.detail = "Valid text matches independent reference pixels; malformed text returns failure without pixels";
        }
        break;
    }
    case BatchPrinterTestImageComposition:
    {
        const QRgb sourceColors[] = { qRgba(255, 0, 0, 128), qRgba(0, 0, 255, 64),
            qRgba(0, 0, 0, 0), qRgba(0, 255, 0, 255) };
        const QRgb flatColors[] = { qRgb(255, 127, 127), qRgb(191, 191, 255),
            qRgb(255, 255, 255), qRgb(0, 255, 0) };
        const QRgb grayColors[] = { qRgb(165, 165, 165), qRgb(198, 198, 198),
            qRgb(255, 255, 255), qRgb(150, 150, 150) };
        const QRgb* colors[] = { sourceColors, flatColors, grayColors };
        std::vector<std::string> paths;
        result.passed = true;
        for (int fixture = 0; fixture < 3 && result.passed; ++fixture)
        {
            QImage image(973, 641, QImage::Format_ARGB32);
            for (int y = 0; y < image.height(); ++y)
            {
                QRgb* row = reinterpret_cast<QRgb*>(image.scanLine(y));
                for (int x = 0; x < image.width(); ++x)
                {
                    row[x] = colors[fixture][(x / 97 + y / 83) % 4];
                }
            }
            const QString path = QDir(folder).absoluteFilePath(QString::fromStdString("composition-" + std::to_string(fixture) + ".png"));
            result.passed = image.save(path, "PNG");
            paths.push_back(path.toUtf8().constData());
        }
        result.passed = result.passed && importPaths(&probe, paths, &reply) && reply.result == 0 && reply.files.size() == 3;
        const uint32_t dpis[] = { 24, 200 };
        for (int orientation = 0; orientation < 2 && result.passed; ++orientation)
        {
            BpcCommand options = command(BpcApplyOptions);
            options.orientation = orientation;
            result.passed = probe.submit(options, &reply) && reply.result == 0;
            for (size_t resolution = 0; resolution < 2 && result.passed; ++resolution)
            {
                for (int color = 0; color < 2 && result.passed; ++color)
                {
                    uint64_t actualHash = 0;
                    for (int pass = 0; pass < 2 && result.passed; ++pass)
                    {
                        BpcCommand preview = command(BpcPreview);
                        preview.fileId = reply.files[pass == 0 ? 0 : (color == 0 ? 2 : 1)].id;
                        preview.dpi = dpis[resolution];
                        preview.color = pass == 0 ? color : 1;
                        result.passed = probe.submit(preview, &reply) && reply.result == 0 &&
                            reply.pages == 1 && reply.nonWhite > 0 && (orientation == 0 ? reply.height > reply.width : reply.width > reply.height);
                        if (pass == 0)
                        {
                            actualHash = reply.pixelHash;
                        }
                        else
                        {
                            result.passed = result.passed && reply.pixelHash == actualHash;
                        }
                    }
                }
            }
        }
        result.detail = "Alpha blends and grayscale match opaque references at 24/200 DPI, portrait/landscape";
        break;
    }
    case BatchPrinterTestCompositeStress:
    {
        result.passed = addOne(&probe, a, &reply);
        uint64_t fileId = result.passed ? reply.files[0].id : 0;
        uint64_t firstHash = 0;
        QElapsedTimer timer;
        timer.start();
        for (int repeat = 0; repeat < 8 && result.passed; ++repeat)
        {
            BpcCommand preview = command(BpcPreview);
            preview.fileId = fileId;
            preview.dpi = 200;
            result.passed = probe.submit(preview, &reply) && reply.result == 0 && reply.pages == 1 &&
                reply.nonWhite > 0 && reply.topNonWhite > reply.bottomNonWhite * 4;
            if (repeat == 0)
            {
                firstHash = reply.pixelHash;
            }
            else
            {
                result.passed = result.passed && reply.pixelHash == firstHash;
            }
        }
        result.detail = "8 previews at 200 DPI; elapsed_ms=" + std::to_string(timer.elapsed()) +
            "; pixel_hash=" + std::to_string(firstHash);
        break;
    }
    case BatchPrinterTestPlainTextCsv:
    {
        const QString txtPath = QDir(folder).absoluteFilePath("utf8.txt");
        const QString csvPath = QDir(folder).absoluteFilePath("utf16.csv");
        const QString invalidPath = QDir(folder).absoluteFilePath("invalid.txt");
        const QString malformedPath = QDir(folder).absoluteFilePath("malformed.csv");
        const QString prnPath = QDir(folder).absoluteFilePath("fixed.prn");
        QByteArray txt("\xef\xbb\xbf", 3);
        txt += QStringLiteral("中文第一行\n第二行").toUtf8();
        QByteArray csv;
        csv.append(static_cast<char>(-1)); csv.append(static_cast<char>(-2));
        const QString csvText = QStringLiteral("名称,数量\r\n\"甲,乙\",2\r\n");
        for (int index = 0; index < csvText.size(); ++index) append16(&csv, csvText[index].unicode());
        const auto write = [](const QString& path, const QByteArray& data) -> bool
        {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
        };
        QByteArray invalid;
        invalid.append(static_cast<char>(-127)); invalid.append(static_cast<char>(-1));
        result.passed = write(txtPath, txt) && write(csvPath, csv) &&
            write(prnPath, QByteArray("Line one\nLine two\n")) &&
            write(invalidPath, invalid) && write(malformedPath, QByteArray("\"unclosed,field"));
        if (!result.passed) { result.detail = "Cannot create text fixtures"; break; }
        std::vector<std::string> paths;
        paths.push_back(txtPath.toUtf8().constData());
        paths.push_back(csvPath.toUtf8().constData());
        paths.push_back(prnPath.toUtf8().constData());
        paths.push_back(invalidPath.toUtf8().constData());
        paths.push_back(malformedPath.toUtf8().constData());
        result.passed = importPaths(&probe, paths, &reply) && reply.result == 0 && reply.files.size() == 5;
        for (size_t index = 0; result.passed && index < 5; ++index)
        {
            BpcCommand preview = command(BpcPreview);
            preview.fileId = reply.files[index].id;
            preview.dpi = 96;
            result.passed = probe.submit(preview, &reply) && (index < 3 ?
                (reply.result == 0 && reply.pages == 1 && reply.nonWhite > 0) :
                (reply.result != 0 && reply.pixelBytes == 0));
        }
        result.detail = "UTF-8 TXT/PRN and UTF-16 CSV render; invalid encoding or quotes fail visibly";
        break;
    }
    case BatchPrinterTestMarkupText:
    {
        const QString expected = QDir(folder).absoluteFilePath("reference.txt");
        const QString html = QDir(folder).absoluteFilePath("writer.html");
        const QString rtf = QDir(folder).absoluteFilePath("writer.rtf");
        const auto write = [](const QString& path, const QByteArray& data) -> bool
        {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
        };
        result.passed = write(expected, QStringLiteral("中文 & 测试").toUtf8()) &&
            write(html, QStringLiteral("<html><head><title>ignore</title></head><body>中文 &amp; 测试<script>ignore</script></body></html>").toUtf8()) &&
            write(rtf, QByteArray("{\\rtf1\\ansi\\uc1{\\fonttbl{\\f0 Hidden;}}\\u20013?\\u25991? & \\u27979?\\u35797?}"));
        if (!result.passed) { result.detail = "Cannot create markup fixtures"; break; }
        std::vector<std::string> paths;
        paths.push_back(expected.toUtf8().constData());
        paths.push_back(html.toUtf8().constData());
        paths.push_back(rtf.toUtf8().constData());
        result.passed = importPaths(&probe, paths, &reply) && reply.result == 0 && reply.files.size() == 3;
        uint64_t expectedHash = 0;
        for (size_t index = 0; result.passed && index < 3; ++index)
        {
            BpcCommand preview = command(BpcPreview);
            preview.fileId = reply.files[index].id;
            preview.dpi = 96;
            result.passed = probe.submit(preview, &reply) && reply.result == 0 &&
                reply.pages == 1 && reply.nonWhite > 0;
            if (index == 0) expectedHash = reply.pixelHash;
            else result.passed = result.passed && reply.pixelHash == expectedHash;
        }
        result.detail = "HTML entities and RTF Unicode match plain text pixels; hidden content omitted";
        break;
    }
    case BatchPrinterTestDbfPreview:
    {
        const QString dbfPath = QDir(folder).absoluteFilePath("table.dbf");
        const QString txtPath = QDir(folder).absoluteFilePath("table.txt");
        const QString invalidPath = QDir(folder).absoluteFilePath("invalid.dbf");
        QByteArray dbf(113, '\0');
        dbf[0] = 3;
        put32(&dbf, 4, 1); put16(&dbf, 8, 97); put16(&dbf, 10, 16);
        memcpy(dbf.data() + 32, "Name", 4); dbf[32 + 11] = 'C'; dbf[32 + 16] = 10;
        memcpy(dbf.data() + 64, "Qty", 3); dbf[64 + 11] = 'N'; dbf[64 + 16] = 5;
        dbf[96] = '\r'; dbf[97] = ' ';
        memcpy(dbf.data() + 98, "Alice     ", 10);
        memcpy(dbf.data() + 108, "   12", 5);
        const auto write = [](const QString& path, const QByteArray& data) -> bool
        {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
        };
        QByteArray invalid = dbf; invalid[96] = 0;
        result.passed = write(dbfPath, dbf) && write(txtPath, QByteArray("Name  |  Qty\nAlice  |  12")) &&
            write(invalidPath, invalid);
        if (!result.passed) { result.detail = "Cannot create DBF fixtures"; break; }
        std::vector<std::string> paths;
        paths.push_back(txtPath.toUtf8().constData());
        paths.push_back(dbfPath.toUtf8().constData());
        paths.push_back(invalidPath.toUtf8().constData());
        result.passed = importPaths(&probe, paths, &reply) && reply.result == 0 && reply.files.size() == 3;
        uint64_t expectedHash = 0;
        for (size_t index = 0; result.passed && index < 3; ++index)
        {
            BpcCommand preview = command(BpcPreview);
            preview.fileId = reply.files[index].id;
            preview.dpi = 96;
            result.passed = probe.submit(preview, &reply);
            if (index == 0) expectedHash = reply.pixelHash;
            else if (index == 1) result.passed = result.passed && reply.result == 0 &&
                reply.pages == 1 && reply.pixelHash == expectedHash;
            else result.passed = result.passed && reply.result != 0 && reply.pixelBytes == 0;
        }
        result.detail = "dBASE III table renders same text as reference; bad descriptor fails";
        break;
    }
    case BatchPrinterTestTextContainers:
    {
        const QStringList names = QStringList() << "xml-reference.txt" << "writer.xml" <<
            "mht-reference.txt" << "writer.mht" << "dif-reference.txt" << "table.dif";
        const QByteArray html("<html><body>MIME text</body></html>");
        const QByteArray mime = QByteArray("MIME-Version: 1.0\r\nContent-Type: multipart/related; boundary=part1\r\n\r\n") +
            "--part1\r\nContent-Type: text/html; charset=utf-8\r\nContent-Transfer-Encoding: base64\r\n\r\n" +
            html.toBase64() + "\r\n--part1--\r\n";
        const QByteArray values[] = {
            QByteArray("XML text\n"),
            QByteArray("<wordDocument><body><p><r><t>XML text</t></r></p></body></wordDocument>"),
            QByteArray("MIME text"), mime,
            QByteArray("Name  |  Qty\nAlice  |  12"),
            QByteArray("TABLE\n0,1\n\"Sample\"\nDATA\n0,0\n\"\"\n-1,0\nBOT\n1,0\n\"Name\"\n1,0\n\"Qty\"\n-1,0\nBOT\n1,0\n\"Alice\"\n0,12\nV\n-1,0\nEOD\n")
        };
        std::vector<std::string> paths;
        result.passed = true;
        for (int index = 0; index < names.size(); ++index)
        {
            const QString path = QDir(folder).absoluteFilePath(names[index]);
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(values[index]) != values[index].size())
            { result.passed = false; break; }
            paths.push_back(path.toUtf8().constData());
        }
        if (result.passed)
            result.passed = importPaths(&probe, paths, &reply) && reply.result == 0 && reply.files.size() == 6;
        uint64_t referenceHash = 0;
        for (size_t index = 0; result.passed && index < 6; ++index)
        {
            BpcCommand preview = command(BpcPreview);
            preview.fileId = reply.files[index].id;
            preview.dpi = 96;
            result.passed = probe.submit(preview, &reply) && reply.result == 0 &&
                reply.pages == 1 && reply.nonWhite > 0;
            if ((index & 1) == 0) referenceHash = reply.pixelHash;
            else result.passed = result.passed && reply.pixelHash == referenceHash;
        }
        result.detail = "Word XML, base64 MHTML and DIF table match text reference pixels";
        break;
    }
    case BatchPrinterTestGbkText:
    {
        const QByteArray gbk = QByteArray::fromHex("d6d0cec4");
        QByteArray dbf(74, '\0');
        dbf[0] = 3; dbf[29] = static_cast<char>(0x7a);
        put32(&dbf, 4, 1); put16(&dbf, 8, 65); put16(&dbf, 10, 9);
        memcpy(dbf.data() + 32, "Name", 4);
        dbf[43] = 'C'; dbf[48] = 8; dbf[64] = '\r'; dbf[65] = ' ';
        memcpy(dbf.data() + 66, gbk.constData(), 4);
        memset(dbf.data() + 70, ' ', 4);
        const QStringList names = QStringList() << "reference.txt" << "chinese.txt" <<
            "chinese.rtf" << "chinese.html" << "dbf-reference.txt" << "chinese.dbf" << "invalid.txt";
        const QByteArray values[] = {
            QStringLiteral("中文").toUtf8(),
            gbk,
            QByteArray("{\\rtf1\\ansi\\ansicpg936 \\'d6\\'d0\\'ce\\'c4}"),
            QByteArray("<html><body>") + gbk + QByteArray("</body></html>"),
            QStringLiteral("Name\n中文").toUtf8(),
            dbf,
            QByteArray::fromHex("d6")
        };
        std::vector<std::string> paths;
        result.passed = true;
        for (int index = 0; index < names.size(); ++index)
        {
            const QString path = QDir(folder).absoluteFilePath(names[index]);
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(values[index]) != values[index].size())
            { result.passed = false; break; }
            paths.push_back(path.toUtf8().constData());
        }
        if (result.passed)
            result.passed = importPaths(&probe, paths, &reply) && reply.result == 0 && reply.files.size() == 7;
        uint64_t expectedHash = 0, dbfHash = 0;
        for (size_t index = 0; result.passed && index < 7; ++index)
        {
            BpcCommand preview = command(BpcPreview);
            preview.fileId = reply.files[index].id;
            preview.dpi = 96;
            result.passed = probe.submit(preview, &reply);
            if (index == 0) expectedHash = reply.pixelHash;
            else if (index >= 1 && index <= 3)
                result.passed = result.passed && reply.result == 0 && reply.pixelHash == expectedHash;
            else if (index == 4) dbfHash = reply.pixelHash;
            else if (index == 5)
                result.passed = result.passed && reply.result == 0 && reply.pixelHash == dbfHash;
            else result.passed = result.passed && reply.result != 0 && reply.pixelBytes == 0;
        }
        result.detail = "System CP936 decoding matches UTF-8 pixels for TXT, RTF, HTML and tagged DBF";
        break;
    }
    case BatchPrinterTestBlankLegacyDoc:
    {
        const QString path = QDir(folder).absoluteFilePath("blank-legacy.wps");
        result.passed = makeLegacyDocWithContent(path, QStringLiteral("\r")) &&
            addOne(&probe, path.toUtf8().constData(), &reply);
        if (result.passed)
        {
            BpcCommand preview = command(BpcPreview);
            preview.fileId = reply.files[0].id;
            preview.dpi = 96;
            result.passed = probe.submit(preview, &reply) && reply.result != 0 &&
                reply.pages == 0 && reply.pixelBytes == 0 &&
                reply.message.find("no printable text") != std::string::npos;
        }
        result.detail = "Legacy Word/WPS with only paragraph breaks must not render a successful blank page";
        break;
    }
    case BatchPrinterTestLegacyWordWrap:
    {
        const QString path = QDir(folder).absoluteFilePath("wide-text.doc");
        result.passed = makeLegacyDocWithContent(path, QString(80, QLatin1Char('W'))) &&
            addOne(&probe, path.toUtf8().constData(), &reply);
        if (result.passed)
        {
            BpcCommand preview = command(BpcPreview);
            preview.fileId = reply.files[0].id;
            preview.dpi = 96;
            result.passed = probe.submit(preview, &reply) && reply.result == 0 &&
                reply.pages == 1 && reply.nonWhite > 0 && reply.maxInkY > 95;
        }
        result.detail = "Wide DOC text wraps within the printable width instead of clipping a 100-byte line";
        break;
    }
    case BatchPrinterTestLegacyPageBreak:
    {
        const QString path = QDir(folder).absoluteFilePath("page-break.wps");
        result.passed = makeLegacyDocWithContent(path, QStringLiteral("第一页\f第二页")) &&
            addOne(&probe, path.toUtf8().constData(), &reply);
        if (result.passed)
        {
            const uint64_t fileId = reply.files[0].id;
            uint64_t firstHash = 0;
            for (uint32_t index = 0; index < 2 && result.passed; ++index)
            {
                BpcCommand preview = command(BpcPreview);
                preview.fileId = fileId;
                preview.pageIndex = index;
                preview.dpi = 96;
                result.passed = probe.submit(preview, &reply) && reply.result == 0 &&
                    reply.pages == 2 && reply.nonWhite > 0;
                if (index == 0) firstHash = reply.pixelHash;
                else result.passed = result.passed && reply.pixelHash != firstHash;
            }
        }
        result.detail = "Legacy Word/WPS form-feed preserves two distinct print pages";
        break;
    }
    case BatchPrinterTestExcelWrap:
    {
        const QString path = QDir(folder).absoluteFilePath("wrapped.xlsx");
        std::vector<std::pair<QByteArray, QByteArray>> entries;
        entries.push_back(std::make_pair(QByteArray("xl/workbook.xml"),
            QByteArray("<workbook><sheets><sheet name=\"Sheet1\" id=\"rId1\"/></sheets></workbook>")));
        entries.push_back(std::make_pair(QByteArray("xl/_rels/workbook.xml.rels"),
            QByteArray("<Relationships><Relationship Id=\"rId1\" Target=\"worksheets/sheet1.xml\"/></Relationships>")));
        entries.push_back(std::make_pair(QByteArray("xl/styles.xml"),
            QByteArray("<styleSheet><cellXfs><xf><alignment wrapText=\"1\" vertical=\"top\"/></xf></cellXfs></styleSheet>")));
        entries.push_back(std::make_pair(QByteArray("xl/worksheets/sheet1.xml"),
            QByteArray("<worksheet><cols><col min=\"1\" max=\"1\" width=\"8\"/></cols><sheetData>"
                "<row r=\"1\" ht=\"90\"><c r=\"A1\" t=\"inlineStr\"><is><t>FIRST SECOND THIRD</t></is>"
                "</c></row></sheetData></worksheet>")));
        result.passed = makeOfficeZip(path, entries) && addOne(&probe, path.toUtf8().constData(), &reply);
        if (result.passed)
        {
            BpcCommand preview = command(BpcPreview);
            preview.fileId = reply.files[0].id;
            preview.dpi = 96;
            result.passed = probe.submit(preview, &reply) && reply.result == 0 &&
                reply.pages == 1 && reply.inkBands >= 3;
        }
        if (result.passed)
        {
            const QString multiline = QDir(folder).absoluteFilePath("multiline.xlsx");
            entries[2].second = "<styleSheet><cellXfs><xf><alignment vertical=\"top\"/></xf></cellXfs></styleSheet>";
            entries[3].second = "<worksheet><cols><col min=\"1\" max=\"1\" width=\"20\"/></cols><sheetData>"
                "<row r=\"1\" ht=\"90\"><c r=\"A1\" t=\"inlineStr\"><is><t>FIRST&#10;SECOND</t></is>"
                "</c></row></sheetData></worksheet>";
            result.passed = makeOfficeZip(multiline, entries) &&
                importPaths(&probe, std::vector<std::string>(1, multiline.toUtf8().constData()), &reply) &&
                reply.result == 0 && reply.files.size() == 2;
            if (result.passed)
            {
                BpcCommand preview = command(BpcPreview);
                preview.fileId = reply.files.back().id;
                preview.dpi = 96;
                result.passed = probe.submit(preview, &reply) && reply.result == 0 &&
                    reply.pages == 1 && reply.inkBands == 2;
            }
        }
        result.detail = "Excel automatic wrapping and explicit newlines both produce separate visible lines";
        break;
    }
    case BatchPrinterTestExcelDateLiterals:
    case BatchPrinterTestExcelDigitPlaceholders:
    {
        const BatchPrinterTestNumberFormatSample dates[] =
        {
            { "45351", QStringLiteral("yyyy\"年\"m\"月\"d\"日\""), QStringLiteral("2024年2月29日") },
            { "45351", QStringLiteral("yyyy\\年m\\月d\\日"), QStringLiteral("2024年2月29日") },
            { "45351", "m\"/\"m", "2/2" },
            { "45351", QStringLiteral("\"日期：\"yyyy-mm-dd\"（闰年）\""), QStringLiteral("日期：2024-02-29（闰年）") },
            { "45351.5", "h:mm yyyy/mm/dd", "12:00 2024/02/29" },
            { "45351", "yyyy\\;mm\\;dd", "2024;02;29" },
            { "60", "yyyy/mm/dd", "1900/02/29" },
            { "45351.5", "yyyy/mm/dd h:mm AM/PM", "2024/02/29 12:00 PM" }
        };
        const BatchPrinterTestNumberFormatSample digits[] =
        {
            { "42", "000000", "000042" },
            { "-42", "000000", "-000042" },
            { "0", "000000", "000000" },
            { "12.3", "0.##", "12.3" },
            { "12", "0.##", "12" },
            { "12.3", "0.00##", "12.30" },
            { "1234.5", "#,##0.00", "1,234.50" },
            { "-42", "000000;[Red](000000)", "(000042)" },
            { "0.08", "0.0#%", "8.0%" },
            { "12200000", "0.00E+00", "1.22E+07" },
            { "42", "0\\;", "42;" },
            { "42", "0\\\"", "42\"" },
            { "0.47", "#.##", ".47" }
        };
        const bool dateCase = id == BatchPrinterTestExcelDateLiterals;
        const BatchPrinterTestNumberFormatSample* samples = dateCase ? dates : digits;
        const size_t count = dateCase ? sizeof(dates) / sizeof(dates[0]) : sizeof(digits) / sizeof(digits[0]);
        result.passed = true;
        for (size_t sample = 0; sample < count && result.passed; ++sample)
        {
            result.detail = "Pixel comparison sample=" + std::to_string(sample + 1) +
                "; expected=" + samples[sample].expected.toUtf8().constData();
            const QString actual = QDir(folder).absoluteFilePath(QString::fromStdString("format-" + std::to_string(sample) + ".xlsx"));
            const QString reference = QDir(folder).absoluteFilePath(QString::fromStdString("reference-" + std::to_string(sample) + ".xlsx"));
            std::vector<std::string> paths;
            paths.push_back(actual.toUtf8().constData());
            paths.push_back(reference.toUtf8().constData());
            result.passed = MakeFormattedWorkbook(actual, samples[sample].value, samples[sample].format, false) &&
                MakeFormattedWorkbook(reference, samples[sample].expected, samples[sample].format, true) &&
                importPaths(&probe, paths, &reply) && reply.result == 0 && reply.files.size() == (sample + 1) * 2;
            if (!result.passed)
            {
                break;
            }
            const uint64_t actualId = reply.files[sample * 2].id;
            const uint64_t referenceId = reply.files[sample * 2 + 1].id;
            uint64_t actualHash = 0;
            for (int pass = 0; pass < 2 && result.passed; ++pass)
            {
                BpcCommand preview = command(BpcPreview);
                preview.fileId = pass == 0 ? actualId : referenceId;
                preview.dpi = 96;
                result.passed = probe.submit(preview, &reply) && reply.result == 0 &&
                    reply.pages == 1 && reply.nonWhite > 0;
                if (pass == 0)
                {
                    actualHash = reply.pixelHash;
                }
                else
                {
                    result.passed = result.passed && actualHash == reply.pixelHash;
                }
            }
        }
        if (!dateCase && result.passed)
        {
            const QString invalidFormats[] = { "0\\", "0\"broken", "0;0;0;0;0", QString(4097, QLatin1Char('0')) };
            for (size_t sample = 0; sample < sizeof(invalidFormats) / sizeof(invalidFormats[0]) && result.passed; ++sample)
            {
                result.detail = "Malformed format must fail without pixels; sample=" + std::to_string(sample + 1);
                const QString path = QDir(folder).absoluteFilePath(QString::fromStdString("invalid-format-" + std::to_string(sample) + ".xlsx"));
                result.passed = MakeFormattedWorkbook(path, "42", invalidFormats[sample], false) &&
                    importPaths(&probe, std::vector<std::string>(1, path.toUtf8().constData()), &reply) &&
                    reply.result == 0 && reply.files.size() == count * 2 + sample + 1;
                if (result.passed)
                {
                    BpcCommand preview = command(BpcPreview);
                    preview.fileId = reply.files.back().id;
                    preview.dpi = 96;
                    result.passed = probe.submit(preview, &reply) && reply.result != 0 && reply.pixelBytes == 0;
                }
            }
        }
        if (result.passed)
        {
            result.detail = std::to_string(count) + " custom formats match independent text reference pixels" +
                (dateCase ? "" : "; 4 malformed/oversized formats rejected");
        }
        break;
    }
    case BatchPrinterTestTextLayoutStress:
    {
        const QString path = QDir(folder).absoluteFilePath("many-lines.txt");
        QByteArray text;
        for (int line = 0; line < 2000; ++line)
        {
            text += "Performance sample abc123\n";
        }
        QFile output(path);
        result.passed = output.open(QIODevice::WriteOnly) && output.write(text) == text.size();
        output.close();
        result.passed = result.passed && addOne(&probe, path.toUtf8().constData(), &reply);
        QElapsedTimer timer;
        timer.start();
        if (result.passed)
        {
            const uint64_t fileId = reply.files[0].id;
            uint32_t pages = 0;
            uint64_t firstHash = 0;
            for (int repeat = 0; repeat < 3 && result.passed; ++repeat)
            {
                BpcCommand preview = command(BpcPreview);
                preview.fileId = fileId;
                preview.pageIndex = repeat == 1 ? pages - 1 : 0;
                preview.dpi = 96;
                result.passed = probe.submit(preview, &reply) && reply.result == 0 &&
                    reply.pages > 1 && reply.nonWhite > 0;
                if (repeat == 0)
                {
                    pages = reply.pages;
                    firstHash = reply.pixelHash;
                }
                else
                {
                    result.passed = result.passed && reply.pages == pages &&
                        (repeat != 2 || reply.pixelHash == firstHash);
                }
            }
        }
        result.detail = "2000 text lines, first/last/first page; elapsed_ms=" + std::to_string(timer.elapsed());
        break;
    }
    case BatchPrinterTestInvalidPreview:
    {
        result.passed = addOne(&probe, a, &reply);
        if (result.passed)
        {
            BpcCommand value = command(BpcPreview);
            value.fileId = reply.files[0].id;
            value.pageIndex = 999;
            result.passed = probe.submit(value, &reply) && reply.result != 0 && reply.pixelBytes == 0;
        }
        result.detail = "越界页不得返回成功像素";
        break;
    }
    case BatchPrinterTestOpenInvalid:
    {
        result.passed = addOne(&probe, a, &reply);
        if (result.passed)
        {
            const uint64_t fileId = reply.files[0].id;
            result.passed = QFile::remove(aPath);
            BpcCommand value = command(BpcOpenForEditing);
            value.fileId = fileId;
            result.passed = result.passed && probe.submit(value, &reply) && reply.result != 0;
        }
        result.detail = "导入后删除源文件，编辑请求须失败";
        break;
    }
    case BatchPrinterTestPrinters:
    {
        BpcCommand value = command(BpcRefreshPrinters);
        result.passed = probe.submit(value, &reply) && reply.result == 0;
        result.detail = "设备数=" + std::to_string(reply.printerCount);
        break;
    }
    case BatchPrinterTestPreviewPaper:
    {
        result.passed = addOne(&probe, a, &reply);
        if (!result.passed) break;
        const uint64_t fileId = reply.files[0].id;
        auto checkPaper = [&](const std::string& printer, int width, int height) -> bool
        {
            for (int landscape = 0; landscape <= 1; ++landscape)
            {
                BpcCommand options = command(BpcApplyOptions);
                options.fileIds = &fileId;
                options.fileIdCount = 1;
                options.orientation = landscape;
                if (!probe.submit(options, &reply) || reply.result != 0) return false;
                BpcCommand preview = command(BpcPreview);
                preview.fileId = fileId;
                preview.printer = printer.c_str();
                preview.dpi = 72;
                if (!probe.submit(preview, &reply) || reply.result != 0 ||
                    qAbs(reply.width - (landscape ? height : width)) > 1 ||
                    qAbs(reply.height - (landscape ? width : height)) > 1) return false;
            }
            return true;
        };
        result.passed = checkPaper("", 596, 842) && checkPaper("BatchPrinter missing 98ac2d91", 596, 842);
        result.detail = "Offline A4 portrait and landscape";
#if defined(_WIN32)
        result.passed = result.passed && probe.submit(command(BpcRefreshPrinters), &reply) && reply.result == 0;
        const std::vector<std::string> printers = reply.printers;
        for (const std::string& printer : printers)
        {
            const std::wstring name = QString::fromUtf8(printer.c_str()).toStdWString();
            HDC dc = CreateDCW(L"WINSPOOL", name.c_str(), nullptr, nullptr);
            if (dc == nullptr) continue;
            const int dpiX = GetDeviceCaps(dc, LOGPIXELSX), dpiY = GetDeviceCaps(dc, LOGPIXELSY);
            const int w = dpiX > 0 ? MulDiv(GetDeviceCaps(dc, PHYSICALWIDTH), 72, dpiX) : 0;
            const int h = dpiY > 0 ? MulDiv(GetDeviceCaps(dc, PHYSICALHEIGHT), 72, dpiY) : 0;
            DeleteDC(dc);
            if (w <= 0 || h <= 0) continue;
            result.detail += "; " + printer + " " + std::to_string(w) + "x" + std::to_string(h) + " pt";
            result.passed = result.passed && checkPaper(printer, qMin(w,h), qMax(w,h));
        }
#endif
        break;
    }
    case BatchPrinterTestMalformed:
    {
        BpcCommand value;
        memset(&value, 0, sizeof(value));
        uint64_t request = 123;
        result.passed = BpcSubmit(probe.handle(), &value, &request) != 0 && request == 0;
        result.detail = "全零命令须立即拒绝";
        break;
    }
    case BatchPrinterTestInvalidPrinterUtf8:
    {
        result.passed = addOne(&probe, a, &reply);
        if (result.passed)
        {
            const unsigned char invalidPrinter[] = { 0xc3, '(', 0 };
            BpcCommand value = command(BpcPrint);
            value.printer = reinterpret_cast<const char*>(invalidPrinter);
            value.intervalMs = 0;
            result.passed = probe.submit(value, &reply) && reply.result == 2 &&
                reply.files.size() == 1 && reply.files[0].status == 4 &&
                reply.files[0].result == 2;
        }
        result.detail = "Invalid UTF-8 printer ID is rejected before native printing";
        break;
    }
    default:
        result.detail = "用例实现不存在";
        break;
    }
    result.passed = probe.close() && result.passed;
    return result;
}
}

void BatchPrinterTestRunner::setProgress(const ProgressFn& callback)
{
    m_progress = callback;
}

const std::vector<TestCaseInfo>& BatchPrinterTestRunner::cases()
{
    static const TestCaseInfo entries[] =
    {
        { BatchPrinterTestCreate, "核心创建与默认配置", "瞬时" },
        { BatchPrinterTestInvalidCommand, "结构尺寸错误被拒绝", "瞬时" },
        { BatchPrinterTestImportDedup, "文件导入同路径去重", "瞬时" },
        { BatchPrinterTestDirectoryReject, "拖入目录被拒绝", "瞬时" },
        { BatchPrinterTestChecked, "勾选状态修改", "瞬时" },
        { BatchPrinterTestOptions, "批量打印选项", "瞬时" },
        { BatchPrinterTestSort, "清单排序", "瞬时" },
        { BatchPrinterTestScanDedup, "扫描追加去重", "瞬时" },
        { BatchPrinterTestPreview, "图片页面预览", "瞬时" },
        { BatchPrinterTestPreviewPaper, "按设备纸型及文件方向预览", "瞬时" },
        { BatchPrinterTestInvalidPreview, "无效页码返回错误", "瞬时" },
        { BatchPrinterTestOpenInvalid, "无效编辑路径返回错误", "瞬时" },
        { BatchPrinterTestPrinters, "打印机枚举", "瞬时" },
        { BatchPrinterTestShutdown, "协作退出", "瞬时" },
        { BatchPrinterTestMalformed, "空命令拒绝", "瞬时" },
        { BatchPrinterTestStressCreate, "重复创建退出", "压力" },
        { BatchPrinterTestStressImport, "重复导入清单", "压力" },
        { BatchPrinterTestStressPreview, "重复页面预览", "压力" },
        { BatchPrinterTestInvalidPrinterUtf8, "无效打印机编码被拒绝", "瞬时" },
        { BatchPrinterTestUiEventCopy, "界面事件深拷贝", "瞬时" },
        { BatchPrinterTestUiSmoke, "产品主界面启动退出", "瞬时" },
        { BatchPrinterTestPdfPreview, "两页 PDF 预览与越界", "瞬时" },
        { BatchPrinterTestLegacyDocPieces, "DOC 正文位置表与改名文件", "瞬时" },
        { BatchPrinterTestWpsOfficeAliases, "WPS 文档表格内容识别", "瞬时" },
        { BatchPrinterTestPlainTextCsv, "TXT 与 CSV 文本预览", "瞬时" },
        { BatchPrinterTestMarkupText, "HTML 与 RTF 文档预览", "瞬时" },
        { BatchPrinterTestDbfPreview, "DBF 表格预览", "瞬时" },
        { BatchPrinterTestTextContainers, "XML、MHTML 与 DIF 预览", "瞬时" },
        { BatchPrinterTestGbkText, "GBK 中文文本与表格预览", "瞬时" },
        { BatchPrinterTestBlankLegacyDoc, "旧 Word/WPS 空白正文拒绝成功页", "瞬时" },
        { BatchPrinterTestLegacyWordWrap, "旧 DOC 正文按字宽换行", "瞬时" },
        { BatchPrinterTestLegacyPageBreak, "旧 Word/WPS 强制分页", "瞬时" },
        { BatchPrinterTestPreviewEscape, "预览 Esc 协作取消", "瞬时" },
        { BatchPrinterTestExcelWrap, "Excel 单元格自动换行", "瞬时" },
        { BatchPrinterTestUiTableUpdates, "列表控件复用与份数输入", "瞬时" },
        { BatchPrinterTestTextLayoutStress, "长文本分页重复预览", "压力" },
        { BatchPrinterTestExcelDateLiterals, "Excel 日期格式文字与转义", "瞬时" },
        { BatchPrinterTestExcelDigitPlaceholders, "Excel 编号补零与可选小数", "瞬时" },
        { BatchPrinterTestPreviewPageInput, "预览多位页码完整提交", "瞬时" },
        { BatchPrinterTestPreviewBusyNavigation, "主窗口忙碌时锁定预览翻页", "瞬时" },
        { BatchPrinterTestPreviewMainCancel, "主窗口取消预览后清理关闭", "瞬时" },
        { BatchPrinterTestRtfGbkTrail, "RTF 中文双字节转义", "瞬时" },
        { BatchPrinterTestUtf8BomValidation, "UTF-8 标记与正文编码一致", "瞬时" },
        { BatchPrinterTestCsvQuotedBoundary, "CSV 引号字段结束校验", "瞬时" },
        { BatchPrinterTestImageComposition, "透明图片彩色灰度合成", "瞬时" },
        { BatchPrinterTestCompositeStress, "高分辨率页面重复合成", "压力" },
        { BatchPrinterTestDeflate, "Office DEFLATE 分块解压与 CRC 校验", "瞬时" },
        { BatchPrinterTestOfficeZipComment, "Office ZIP 备注与目录定位", "瞬时" },
        { BatchPrinterTestWordHeadersFooters, "DOCX 多节页眉页脚与页码", "瞬时" },
        { BatchPrinterTestOfflineBatch, "未登录提交批次", "瞬时" },
        { BatchPrinterTestCancelBetweenFiles, "两文件之间取消批次", "瞬时" },
        { BatchPrinterTestShutdownRace, "并发提交和退出", "压力" },
        { BatchPrinterTestLifetime, "重复生命周期资源趋势", "压力" },
        { BatchPrinterTestAccountPanel, "标题栏账号入口与弹框", "瞬时" },
        { BatchPrinterTestLocalRuntime, "本地配置与界面诊断回调", "瞬时" }
    };
    static const std::vector<TestCaseInfo> listed(entries, entries + sizeof(entries) / sizeof(entries[0]));
    return listed;
}

TestSummary BatchPrinterTestRunner::run(const std::string& mode, const std::string& releaseDir,
    const std::string& reportRoot, const std::string& selection)
{
    TestSummary summary = { 0, 0, 0, std::string() };
    std::set<int> registeredIds;
    const std::vector<TestCaseInfo>& metadata = cases();
    for (size_t index = 0; index < metadata.size(); ++index)
    {
        const TestCaseInfo& item = metadata[index];
        if (item.id <= 0 || item.name == nullptr || item.name[0] == '\0' ||
            item.kind == nullptr ||
            (std::string(item.kind) != "瞬时" && std::string(item.kind) != "压力") ||
            !registeredIds.insert(item.id).second)
        {
            summary.failed = 1;
            summary.message = "Invalid or duplicate test registration";
            return summary;
        }
    }
    std::vector<int> ids;
    std::string error;
    if (mode == "selected")
    {
        if (!parseIds(selection, &ids, &error))
        {
            summary.failed = 1;
            summary.message = error;
            return summary;
        }
    }
    else if (mode == "instant" || mode == "stress" || mode == "all")
    {
        const std::vector<TestCaseInfo>& registered = cases();
        const int phases = mode == "all" ? 2 : 1;
        for (int phase = 0; phase < phases; ++phase)
        {
            const bool wantStress = mode == "all" ? phase != 0 : mode == "stress";
            for (size_t index = 0; index < registered.size(); ++index)
            {
                const bool stress = std::string(registered[index].kind) == "压力";
                if (wantStress == stress)
                {
                    ids.push_back(registered[index].id);
                }
            }
        }
    }
    else
    {
        summary.failed = 1;
        summary.message = "Unknown test mode";
        return summary;
    }
    if (ids.empty())
    {
        summary.failed = 1;
        summary.message = "No executable test case";
        return summary;
    }

    const QString release = releaseDir.empty() ? QCoreApplication::applicationDirPath() :
        QDir(QString::fromUtf8(releaseDir.c_str())).absolutePath();
#if defined(_WIN32)
    const QString productName = QStringLiteral("BatchPrinter1.1.exe");
    const QString coreName = QStringLiteral("BatchPrinterCore.dll");
#elif defined(__APPLE__)
    const QString productName = QStringLiteral("BatchPrinter.app/Contents/MacOS/BatchPrinter");
#ifdef BATCHPRINTER_TEST_CORE_NAME
    const QString coreName = QString::fromUtf8(BATCHPRINTER_TEST_CORE_NAME);
#else
    const QString coreName = QStringLiteral("libBatchPrinterCore.dylib");
#endif
#else
    const QString productName = QStringLiteral("BatchPrinter");
    const QString coreName = QStringLiteral("libBatchPrinterCore.so");
#endif
    if (!QFileInfo(QDir(release).absoluteFilePath(productName)).isFile() ||
        !QFileInfo(QDir(release).absoluteFilePath(coreName)).isFile())
    {
        summary.failed = 1;
        summary.message = "Release directory is missing product binary or Core library";
        return summary;
    }
#if defined(_WIN32)
    const HMODULE loadedCore = GetModuleHandleW(L"BatchPrinterCore.dll");
    wchar_t loadedPath[32768] = { 0 };
    if (loadedCore == nullptr || GetModuleFileNameW(loadedCore, loadedPath, 32768) == 0 ||
        QDir(QFileInfo(QString::fromWCharArray(loadedPath)).absolutePath()).canonicalPath()
            .compare(QDir(release).canonicalPath(), Qt::CaseInsensitive) != 0)
    {
        summary.failed = 1;
        summary.message = "Loaded Core DLL does not match Release directory";
        return summary;
    }
#endif
    const QString root = reportRoot.empty() ? QDir::currentPath() : QString::fromUtf8(reportRoot.c_str());
    const QString stamp = QDateTime::currentDateTime().toString("yyyyMMdd-hhmmss-zzz") +
        "-" + QString::number(QCoreApplication::applicationPid());
    const QString temp = QDir(root).absoluteFilePath("temp/" + stamp);
    const QString reports = QDir(root).absoluteFilePath("reports/" + stamp);
    if (!QDir().mkpath(temp) || !QDir().mkpath(reports))
    {
        summary.failed = 1;
        summary.message = "Cannot create fixture or report directory";
        return summary;
    }
    QFile report(QDir(reports).absoluteFilePath("result.txt"));
    if (!report.open(QIODevice::WriteOnly | QIODevice::Text))
    {
        summary.failed = 1;
        summary.message = "Cannot write test report";
        return summary;
    }
    QTextStream output(&report);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    output.setEncoding(QStringConverter::Utf8);
#else
    output.setCodec("UTF-8");
#endif
    output << "mode\t" << QString::fromUtf8(mode.c_str()) << "\n";
    output << "release\t" << release << "\n";
    output << "product_sha256\t" << sha256(QDir(release).absoluteFilePath(productName)) << "\n";
    output << "core_sha256\t" << sha256(QDir(release).absoluteFilePath(coreName)) << "\n";
    output << "test_sha256\t" << sha256(QCoreApplication::applicationFilePath()) << "\n";
    output << "qt\t" << qVersion() << "\tprocess_bits=" << static_cast<int>(sizeof(void*) * 8) << "\n";
    output << "fixture\t" << temp << "\tmaxPagePixels=16000000\n";
    output << "ids\t";
    for (size_t index = 0; index < ids.size(); ++index)
    {
        if (index != 0)
        {
            output << ',';
        }
        output << ids[index];
    }
    output << "\n";
    output << "started\t" << QDateTime::currentDateTime().toString(Qt::ISODate) << "\n";
    const std::vector<TestCaseInfo>& registered = cases();
    for (size_t index = 0; index < ids.size(); ++index)
    {
        const int id = ids[index];
        const TestCaseInfo* info = nullptr;
        for (size_t known = 0; known < registered.size(); ++known)
        {
            if (registered[known].id == id)
            {
                info = &registered[known];
                break;
            }
        }
        const qint64 started = QDateTime::currentMSecsSinceEpoch();
        CaseResult result;
        try
        {
            result = runCase(id, temp);
        }
        catch (...)
        {
            result.detail = "Unhandled exception in test case";
        }
        const qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - started;
        if (result.passed)
        {
            ++summary.passed;
        }
        else
        {
            ++summary.failed;
        }
        const QString name = info == nullptr ? QString() : QString::fromUtf8(info->name);
        const QString kind = info == nullptr ? QString() : QString::fromUtf8(info->kind);
        output << id << '\t' << kind << '\t' << name << '\t' <<
            (result.passed ? "PASS" : "FAIL") << '\t' << elapsed << "ms\t" <<
            QString::fromUtf8(result.detail.c_str()).replace('\n', ' ') << "\n";
        output.flush();
        if (m_progress)
        {
            TestProgress progress;
            progress.completed = static_cast<uint32_t>(index + 1);
            progress.total = static_cast<uint32_t>(ids.size());
            progress.line = (QString::number(id) + " " + name +
                (result.passed ? QStringLiteral("：通过") : QStringLiteral("：失败")))
                .toUtf8().constData();
            m_progress(progress);
        }
    }
    output << "finished\t" << QDateTime::currentDateTime().toString(Qt::ISODate) << "\n";
    output << "total\tpassed=" << summary.passed << "\tfailed=" << summary.failed <<
        "\tcancelled=" << summary.cancelled << "\n";
    output.flush();
    summary.message = QStringLiteral("报告：%1；通过=%2，失败=%3")
        .arg(reports).arg(summary.passed).arg(summary.failed).toUtf8().constData();
    return summary;
}
