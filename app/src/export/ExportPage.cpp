#include "ExportPage.h"

#include "panels/ExportPanel.h"
#include "theme/Theme.h"
#include "widgets/EmptyState.h"

#include <QLabel>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace plynth::app {

// Builds the page: the title and its line, then the panel, or the note that the export is in its own window.
ExportPage::ExportPage(ExportPanel* panel, QWidget* parent) : QWidget(parent), panel_(panel)
{
    const Theme& t = Theme::instance();
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);

    auto* header = new QWidget(this);
    auto* headerColumn = new QVBoxLayout(header);
    headerColumn->setContentsMargins(t.pagePadding(), t.pagePadding(), t.pagePadding(), 0);
    headerColumn->setSpacing(t.unit());
    auto* title = new QLabel(tr("Export"), header);
    t.setText(title, TextRole::Title);
    title->setToolTip(tr("Send the building to Unreal Engine, write a plain file for any tool, or pack the project "
                         "(3 or Ctrl+Shift+X)"));
    headerColumn->addWidget(title);
    auto* line = new QLabel(tr("Check the building, then send it where it goes next."), header);
    line->setWordWrap(true);
    t.setText(line, TextRole::Small);
    line->setToolTip(tr("What the Export page is for"));
    headerColumn->addWidget(line);
    column->addWidget(header);

    stack_ = new QStackedWidget(this);
    pageHost_ = new QWidget(stack_);
    pageLayout_ = new QVBoxLayout(pageHost_);
    pageLayout_->setContentsMargins(0, 0, 0, 0);
    stack_->addWidget(pageHost_);
    empty_ = new EmptyState("external", tr("Export is open in its own window."), stack_);
    QPushButton* back = empty_->setAction(tr("Show here"), Role::Secondary);
    back->setToolTip(tr("Close the Export window and show the export on this page"));
    connect(back, &QPushButton::clicked, this, [this]() { setInOwnWindow(false); });
    stack_->addWidget(empty_);
    column->addWidget(stack_, 1);

    // The tool window's content: empty until the export moves into its own window. Hidden on the page until the
    // tool window takes it in and shows it.
    windowContent_ = new QWidget(this);
    windowContent_->hide();
    windowLayout_ = new QVBoxLayout(windowContent_);
    windowLayout_->setContentsMargins(0, 0, 0, 0);

    if (panel_ != nullptr) {
        pageLayout_->addWidget(panel_);
        panel_->setDetailsInside(false);
        panel_->show();
    }
    stack_->setCurrentWidget(pageHost_);
}

// The panel's details for the inspector, or null while they sit in the panel in its own window.
QWidget* ExportPage::details()
{
    if (panel_ == nullptr || ownWindow_)
        return nullptr;
    return panel_->details();
}

// Moves the panel between this page and the tool window's content, with the details inside it in the window.
void ExportPage::setInOwnWindow(bool own)
{
    if (own == ownWindow_)
        return;
    ownWindow_ = own;
    if (panel_ != nullptr) {
        if (own) {
            windowLayout_->addWidget(panel_);
            panel_->setDetailsInside(true);
        } else {
            pageLayout_->addWidget(panel_);
            panel_->setDetailsInside(false);
        }
        panel_->show();
    }
    stack_->setCurrentWidget(own ? static_cast<QWidget*>(empty_) : pageHost_);
    emit ownWindowChanged(own);
}

}
