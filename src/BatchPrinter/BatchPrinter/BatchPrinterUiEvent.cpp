#include "BatchPrinterUiEvent.h"

BatchPrinterUiEvent::BatchPrinterUiEvent(const BpcEvent& event) :
type(event.type),
command(event.command),
requestId(event.requestId),
revision(event.revision),
result(event.result),
message(QString::fromUtf8(event.message == nullptr ? "" : event.message)),
pageCount(event.pageCount),
completed(event.completed),
total(event.total)
{
    files.reserve(static_cast<int>(event.fileCount));
    for (uint index = 0; index < event.fileCount; ++index)
    {
        BatchPrinterUiFile file;
        file.value = event.files[index];
        file.path = QString::fromUtf8(file.value.path);
        file.name = QString::fromUtf8(file.value.name);
        file.extension = QString::fromUtf8(file.value.extension);
        file.value.path = file.value.name = file.value.extension = nullptr;
        files.append(file);
    }
    for (uint index = 0; index < event.printerCount; ++index)
    {
        const QString name = QString::fromUtf8(event.printers[index].id);
        printers.append(name);
        if (event.printers[index].isDefault)
        {
            defaultPrinter = name;
        }
    }
    if (event.pixels != nullptr && event.width > 0 && event.height > 0)
    {
        image = QImage(event.pixels, event.width, event.height, event.stride, QImage::Format_RGB32).copy();
    }
}