#pragma once
#include <QWidget>
class BatchPrinterAccountBridge;

/** Local account form. The bridge belongs to the application and outlives the window. */
class BatchPrinterAccountPanel : public QWidget
{
public:
    BatchPrinterAccountPanel(BatchPrinterAccountBridge& account, QWidget* parent);
};
