#include "SplitViewerAccountDialogFactory.h"
#include "SplitViewerAccountDialogParam.h"
#include "SplitViewerAccountView.h"
#include "SplitViewerAccountController.h"
#include "SplitViewerAboutDialog.h"
#include <memory>

CustomDialog* SplitViewerAccountDialogFactory::createDialog(const DialogParam& param)
{
    const auto* account = dynamic_cast<const SplitViewerAccountDialogParam*>(&param);
    if (account == nullptr || !account->m_controller)
    {
        return nullptr;
    }
    std::unique_ptr<SplitViewerAboutDialog> dialog(new SplitViewerAboutDialog);
    std::unique_ptr<SplitViewerAccountView> view(new SplitViewerAccountView);
    if (!dialog->setView(view.get()))
    {
        return nullptr;
    }
    view.release();
    dialog->setShowMode(MODELESS_DIALOG_SHOW_MODE);
    return dialog.release();
}

void SplitViewerAccountDialogFactory::destroy(CustomDialogFactory* factory)
{
    delete factory;
}

DialogShowMode SplitViewerAccountDialogFactory::showMode(const DialogParam& param) const
{
    (void)param;
    return MODELESS_DIALOG_SHOW_MODE;
}