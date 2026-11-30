#pragma once

#include <plynth/core/PartSlots.h>

#include <QString>
#include <QWidget>

#include <map>
#include <string>
#include <vector>

class QLineEdit;
class QVBoxLayout;

namespace plynth::app {

// The "Material slots" list of the Export window: each part slot of the last export with its plain label and a
// button that copies the slot name, so the slot can be found in the engine's Details panel.
class ExportSlotsList : public QWidget {
    Q_OBJECT
public:
    explicit ExportSlotsList(QWidget* parent = nullptr);

    // Shows the slots. A slot with no entry in labels gets a label worked out from its name.
    void setSlots(const std::vector<plynth::UsedPartSlot>& slots, const std::map<std::string, std::string>& labels);

    // The plain words for a slot name such as Wall_w3_Left, from the naming rules in PartSlots.h.
    static QString labelFromName(const QString& name);

private:
    void rebuild();

    std::vector<plynth::UsedPartSlot> slots_;
    std::map<std::string, std::string> labels_;
    bool showAll_ = false;
    QString filter_;
    QLineEdit* filterEdit_ = nullptr;
    QWidget* rows_ = nullptr;
    QVBoxLayout* rowsLayout_ = nullptr;
};

}
