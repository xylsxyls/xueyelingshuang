#pragma once
#ifndef BATCHPRINTERCORE_USE_C_API
#define BATCHPRINTERCORE_USE_C_API
#endif
#include "BatchPrinterCore/BatchPrinterCoreAPI.h"
#include <QImage>
#include <QStringList>
#include <QSharedPointer>
#include <QVector>

/** GUI线程自有文件快照；不保存DLL借用字符串 */
struct BatchPrinterUiFile
{
    BpcFile value;
    QString path;
    QString name;
    QString extension;
};

/** 跨线程排队的展示数据；没有Core业务决策 */
struct BatchPrinterUiEvent
{
    /** 在回调有效期内复制显示所需字段
    @param [in] event Core借用事件
    */
    explicit BatchPrinterUiEvent(const BpcEvent& event);
    int type;
    int command;
    quint64 requestId;
    quint64 revision;
    int result;
    QString message;
    QVector<BatchPrinterUiFile> files;
    QStringList printers;
    QString defaultPrinter;
    QImage image;
    uint pageCount;
    uint completed;
    uint total;
};
typedef QSharedPointer<BatchPrinterUiEvent> BatchPrinterUiEventPtr;
Q_DECLARE_METATYPE(BatchPrinterUiEventPtr)