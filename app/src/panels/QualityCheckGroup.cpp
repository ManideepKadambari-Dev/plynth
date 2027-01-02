#include "QualityCheckGroup.h"

#include "building/ProblemMark.h"
#include "theme/Theme.h"

#include <plynth/core/QualityCheck.h>
#include <plynth/core/QualityTargets.h>

#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QVariant>
#include <QVBoxLayout>

#include <string>
#include <utility>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// The mark of a finding: a filled triangle in the danger colour for an error, an outline in the warning colour for
// a warning, and a grey ring for information.
class SeverityMark : public QWidget {
public:
    SeverityMark(std::string severity, QWidget* parent) : QWidget(parent), severity_(std::move(severity))
    {
        const Theme& t = Theme::instance();
        setFixedSize(t.qualityMark(), t.qualityMark());
    }

protected:
    // Draws the mark for the finding's severity.
    void paintEvent(QPaintEvent*) override
    {
        const Theme& t = Theme::instance();
        QPainter p(this);
        const QRectF box(rect());
        if (severity_ != "info") {
            const bool error = severity_ == "error";
            paintProblemMark(p, box, error, error ? t.danger() : t.warning(), t.markStroke());
            return;
        }
        const double w = t.markStroke();
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(t.muted(), w));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(box.adjusted(w * 2, w * 2, -w * 2, -w * 2));
    }

private:
    std::string severity_;
};

// A label that wraps and always keeps the height its text needs at its width, so a long text is never cut off.
class WrapLabel : public QLabel {
public:
    explicit WrapLabel(QWidget* parent) : QLabel(parent) { setWordWrap(true); }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QLabel::resizeEvent(event);
        setMinimumHeight(heightForWidth(width()));
    }
};

// A small muted label that wraps.
QLabel* mutedLine(const QString& text, QWidget* parent)
{
    const Theme& t = Theme::instance();
    auto* label = new WrapLabel(parent);
    label->setTextFormat(Qt::PlainText);
    label->setText(text);
    t.setText(label, TextRole::Small);
    return label;
}

}

QualityCheckGroup::QualityCheckGroup(QWidget* parent) : QWidget(parent)
{
    const Theme& t = Theme::instance();
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(t.gapTight());

    auto* heading = new QLabel(tr("Quality check"), this);
    t.setText(heading, TextRole::Caption);
    heading->setToolTip(tr("How ready the last export is for a quality target, and what to fix first"));
    column->addWidget(heading);

    QLabel* hint = mutedLine(tr("The last export scored from 0 to 100 against a quality target. Fixes that lose "
                                "nothing come first. Full size textures are never a problem for a target without a "
                                "texture size."),
                             this);
    hint->setToolTip(tr("What the quality check does"));
    column->addWidget(hint);

    auto* row = new QWidget(this);
    auto* rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(t.gap());
    auto* label = new QLabel(tr("Score against"), row);
    label->setFixedWidth(t.labelColumn());
    t.setText(label, TextRole::Label);
    Theme::setRole(label, Role::Hint);
    const QString targetTip = tr("The target to score the last export against. This changes only the score, not the "
                                 "project's target");
    label->setToolTip(targetTip);
    target_ = new QComboBox(row);
    target_->setToolTip(targetTip);
    rowLayout->addWidget(label);
    rowLayout->addWidget(target_, 1);
    column->addWidget(row);

    auto* scoreRow = new QWidget(this);
    auto* scoreLayout = new QHBoxLayout(scoreRow);
    scoreLayout->setContentsMargins(0, t.unit(), 0, 0);
    scoreLayout->setSpacing(t.gap());
    score_ = new QLabel(scoreRow);
    t.setText(score_, TextRole::MonoStrong);
    score_->setToolTip(tr("The score out of 100. A warning costs %1 points and an error %2")
                           .arg(plynth::kScoreWarningCost)
                           .arg(plynth::kScoreErrorCost));
    summary_ = new QLabel(scoreRow);
    summary_->setTextFormat(Qt::PlainText);
    summary_->setWordWrap(true);
    t.setText(summary_, TextRole::Body);
    summary_->setToolTip(tr("What the score means for the target"));
    scoreLayout->addWidget(score_);
    scoreLayout->addWidget(summary_, 1);
    column->addWidget(scoreRow);

    list_ = new QWidget(this);
    listLayout_ = new QVBoxLayout(list_);
    listLayout_->setContentsMargins(0, 0, 0, 0);
    listLayout_->setSpacing(t.gapTight());
    column->addWidget(list_);

    connect(target_, &QComboBox::activated, this, [this](int index) {
        picked_ = index > 0 ? target_->itemData(index).toString() : QString();
        rebuild();
    });
}

// Shows the score of the project's last export, keeping the picked target while the folder stays the same.
void QualityCheckGroup::showCheck(const std::filesystem::path& projectFolder, const plynth::ProjectSettings& settings)
{
    if (projectFolder != folder_)
        picked_.clear();
    folder_ = projectFolder;
    settings_ = settings;
    fillTargets();
    rebuild();
}

// Lists the project's target first and then every registered target, and selects the picked one.
void QualityCheckGroup::fillTargets()
{
    const plynth::QualityTarget* own = plynth::findQualityTarget(settings_.qualityTarget);
    const QString ownName = own != nullptr ? fromCore(own->name) : fromCore(settings_.qualityTarget);
    target_->blockSignals(true);
    target_->clear();
    target_->addItem(tr("The project's target (%1)").arg(ownName), QString());
    for (const plynth::QualityTarget* target : plynth::allQualityTargets())
        target_->addItem(fromCore(target->name), fromCore(target->id));
    int index = picked_.isEmpty() ? 0 : target_->findData(picked_);
    if (index <= 0) {
        picked_.clear();
        index = 0;
    }
    target_->setCurrentIndex(index);
    target_->blockSignals(false);
}

// Scores the last export again and lists what it found.
void QualityCheckGroup::rebuild()
{
    const Theme& t = Theme::instance();
    while (QLayoutItem* item = listLayout_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    const plynth::LastExportScore checked = plynth::scoreLastExport(folder_, settings_, picked_.toStdString());
    if (!checked.status.ok()) {
        score_->clear();
        score_->hide();
        summary_->setText(fromCore(checked.status.message));
        Theme::setRole(summary_, Role::Hint);
        return;
    }
    const int score = checked.score.score;
    score_->setText(tr("%1 / 100").arg(score));
    Theme::setTone(score_, score >= 90 ? Tone::Success : Tone::Warning);
    score_->show();
    summary_->setText(tr("%1: %2").arg(fromCore(plynth::qualityScoreWords(score)), fromCore(checked.targetName)));
    summary_->setProperty("plynthRole", QVariant());
    t.setText(summary_, TextRole::Body);

    if (checked.score.findings.empty()) {
        listLayout_->addWidget(mutedLine(tr("Nothing to fix."), list_));
        return;
    }
    for (const plynth::ScoreFinding& finding : checked.score.findings) {
        auto* row = new QWidget(list_);
        auto* rowLayout = new QGridLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setHorizontalSpacing(t.gapTight());
        rowLayout->setVerticalSpacing(t.unit() / 2);
        rowLayout->setColumnStretch(1, 1);
        auto* mark = new SeverityMark(finding.severity, row);
        mark->setToolTip(finding.severity == "error"     ? tr("Error: far over what the target allows")
                         : finding.severity == "warning" ? tr("Warning: over what the target allows")
                                                         : tr("Information: costs no points"));
        rowLayout->addWidget(mark, 0, 0, Qt::AlignTop);
        auto* message = new WrapLabel(row);
        message->setTextFormat(Qt::PlainText);
        message->setText(fromCore(finding.message));
        t.setText(message, TextRole::Body);
        message->setToolTip(fromCore(finding.code));
        rowLayout->addWidget(message, 0, 1);
        if (!finding.fix.empty()) {
            QLabel* fix = mutedLine(fromCore(finding.fix), row);
            fix->setToolTip(tr("What to do about it"));
            rowLayout->addWidget(fix, 1, 1);
        }
        listLayout_->addWidget(row);
    }
}

}
