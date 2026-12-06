#include "Dtws.h"
#include "CSystem/CSystemAPI.h"
#include <QTimer>
#include <QtWidgets/QApplication>
#include <cstdio>
#include <vector>

namespace
{
struct DtwsProcessLease
{
    std::vector<uint64_t> state;
    ~DtwsProcessLease() { CSystem::releaseProcessLease(state); }
};
}

int32_t main(int argc, char* argv[])
{
    // All Dtws versions share this role. Keep it through window and Qt teardown.
    DtwsProcessLease lease;
    if (CSystem::acquireProcessLease("Dtws", true, 30000, lease.state) != 1)
    {
        std::fprintf(stderr, "Dtws could not acquire its process lease (timeout or system error).\n");
        return 1;
    }

    QApplication app(argc, argv);
    Dtws window;
    QTimer replacementCheck;
    QObject::connect(&replacementCheck, &QTimer::timeout, &window, [&]() {
        const int32_t stop = CSystem::processLeaseStopState(lease.state);
        if (stop != 0)
        {
            if (stop < 0) { std::fprintf(stderr, "Dtws could not query its process lease.\n"); }
            replacementCheck.stop();
            window.close();
        }
    });
    replacementCheck.start(100);
    window.show();
    return app.exec();
}
