#include "BatchPrinterWork.h"
#include <string.h>

BatchPrinterWork::BatchPrinterWork() :
m_id(0),
m_exit(false),
m_result(BatchPrinterSuccess)
{
    memset(&m_command, 0, sizeof(m_command));
}