#define PDFREADERCORE_USE_C_API
#include "PdfReaderCore/PdfReaderCoreAPI.h"

/* 该编译单元只使用C接口，确保API.h的宏分支始终可以被C编译器消费。 */
int pdfReaderCoreCCompileSmoke(void)
{
    PdfReaderCoreCPageInfo info;
    PdfReaderCoreCConfig config;
    PdfReaderCoreCConfigV2 extended;
    pdfReaderCoreDefaultConfig(&config);
    pdfReaderCoreDefaultConfigV2(&extended);
    if (extended.structSize != sizeof(extended) || extended.version != 2) { return 1; }
    {
        PdfReaderCoreAccountConfig account;
        PdfReaderCoreAccountSnapshot snapshot;
        pdfReaderAccountDefaultConfig(&account);
        if (account.m_structSize != sizeof(account) || account.m_requestObserver != 0 ||
            account.m_requestObserverContext != 0)
        {
            return 1;
        }
        (void)pdfReaderAccountConfigureNetworkHost((const NetHostFunctions*)0);
        snapshot.m_structSize = sizeof(snapshot);
    }
    info.width = 0.0;
    info.height = 0.0;
    return (int)info.width;
}