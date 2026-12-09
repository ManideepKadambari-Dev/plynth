#pragma once

#include <plynth/core/Command.h>
#include <plynth/core/Status.h>
#include <plynth/core/Styles.h>

#include "widgets/DialogFrame.h"

#include <functional>
#include <memory>

class QCheckBox;
class QLabel;
class QListWidget;
class QPushButton;

namespace plynth {
class Document;
}

namespace plynth::app {

class LibraryHost;

// Edit > Style: lists the styles that ship with Plynth and the user's own, shows what the chosen one sets, applies
// it to the whole project as one undo step (with the choice to keep what single objects name themselves), saves the
// project's current look as a style of the user's and removes a user style. It never edits the plan itself: the
// project changes only through the command it hands to the runner.
class StyleDialog : public DialogFrame {
    Q_OBJECT
public:
    using Runner = std::function<plynth::Status(std::unique_ptr<plynth::Command>)>;

    StyleDialog(LibraryHost& host, plynth::Document& document, Runner runner, QWidget* parent = nullptr);

    // For checks only: chooses a style by id. False when the list has none.
    bool selectStyle(const QString& id);
    // For checks only: the text under the list.
    QString resultText() const;

private:
    void reload();
    void showChosen();
    void apply();
    void saveCurrent();
    void removeChosen();
    void say(const QString& text, bool refused = false);
    const plynth::Style* chosen() const;
    plynth::StyleEntry chosenEntry() const;

    LibraryHost& host_;
    plynth::Document& document_;
    Runner runner_;
    plynth::StyleList list_;
    QListWidget* styles_ = nullptr;
    QLabel* description_ = nullptr;
    QLabel* sets_ = nullptr;
    QCheckBox* keepOverrides_ = nullptr;
    QLabel* result_ = nullptr;
    QPushButton* apply_ = nullptr;
    QPushButton* save_ = nullptr;
    QPushButton* remove_ = nullptr;
};

}
