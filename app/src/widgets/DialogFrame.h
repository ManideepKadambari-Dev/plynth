#pragma once

#include <QDialog>
#include <QHash>
#include <QPointer>

class QHBoxLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;

namespace plynth::app {

// The one dialog layout: Title, a short help line, content, then the button row in fixed places. Enter runs the
// main action, Esc cancels. Field errors show under their field and disable only the main action.
class DialogFrame : public QDialog {
    Q_OBJECT

public:
    DialogFrame(const QString& title, const QString& help, QWidget* parent = nullptr, bool wide = false);

    QVBoxLayout* content();
    // Changes the short help line under the title; empty text hides it.
    void setHelp(const QString& help);
    // The main action, bottom right. It accepts the dialog unless the caller connects its own handler first.
    QPushButton* setMainAction(const QString& text);
    // Cancel, left of the main action. Empty text means "Cancel".
    QPushButton* setCancel(const QString& text = {});
    // A third button, left of Cancel, for a second way to finish such as "Open folder". The caller connects what
    // it does.
    QPushButton* setSecondaryAction(const QString& text);
    // A destructive action, bottom left. The caller connects what it does.
    QPushButton* setDangerAction(const QString& text);
    // Shows a message under a field in the danger colour; an empty message clears it.
    void setFieldError(QWidget* field, const QString& message);
    bool hasFieldErrors() const;

private:
    void updateMainAction();

    QLabel* title_ = nullptr;
    QLabel* help_ = nullptr;
    QVBoxLayout* content_ = nullptr;
    QHBoxLayout* left_ = nullptr;
    QHBoxLayout* right_ = nullptr;
    QPushButton* main_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QPushButton* secondary_ = nullptr;
    QPushButton* danger_ = nullptr;
    QHash<QWidget*, QPointer<QLabel>> errors_;
};

}
