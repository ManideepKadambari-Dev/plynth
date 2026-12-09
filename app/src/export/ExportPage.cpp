#include "ExportPage.h"

#include "theme/Theme.h"
#include "widgets/EmptyState.h"

#include <QPushButton>
#include <QVBoxLayout>

namespace plynth::app {

// Until the export cards come, the page points to the Export window, where the export panel lives.
ExportPage::ExportPage(ExportPanel* panel, QWidget* parent) : QWidget(parent), panel_(panel)
{
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    empty_ = new EmptyState("export", tr("Export opens in its own window."), this);
    QPushButton* openWindow = empty_->setAction(tr("Open Export"), Role::Secondary);
    openWindow->setToolTip(tr("Open the Export window (Ctrl+Shift+X)"));
    connect(openWindow, &QPushButton::clicked, this, [this]() { emit ownWindowChanged(true); });
    column->addWidget(empty_, 1);
}

// The details for the inspector; empty until the page has them.
QWidget* ExportPage::details()
{
    if (!details_)
        details_ = new QWidget(this);
    return details_;
}

// Keeps whether the export shows in its own window and says so when it changed.
void ExportPage::setInOwnWindow(bool own)
{
    if (own == ownWindow_)
        return;
    ownWindow_ = own;
    emit ownWindowChanged(own);
}

}
