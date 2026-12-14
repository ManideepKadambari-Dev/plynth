#include "AboutPage.h"

#include "CenterColumn.h"
#include "HelpRender.h"

#include <plynth/core/About.h>
#include <plynth/core/Version.h>

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QStringList>
#include <QTextBrowser>
#include <QTextDocument>
#include <QVBoxLayout>

namespace plynth::guide {

namespace {

// Text from core as a Qt string.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// A paragraph of the page font that wraps, in the text color or muted.
QLabel* sentence(const QString& text, const GuideStyle& style, bool muted, QWidget* parent)
{
    auto* label = new QLabel(text, parent);
    setGuideText(label, style.reading);
    if (muted) setGuideRole(label, "hint");
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

// A small heading above a group of rows.
QLabel* groupHeading(const QString& text, const GuideStyle& style, QWidget* parent)
{
    auto* label = new QLabel(text, parent);
    setGuideText(label, style.caption, "caption");
    return label;
}

}

// Reads the About facts from core and lays them out top to bottom in a column of reading width.
AboutPage::AboutPage(const GuideStyle& style, const QPixmap& logo, const std::filesystem::path& licensesFolder,
                     QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("guideRoot"));
    const plynth::AboutInfo info = plynth::aboutInfo(licensesFolder);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* body = new QWidget;
    auto* column = new QVBoxLayout(body);
    column->setContentsMargins(style.pagePadding, style.sectionGap, style.pagePadding, style.pagePadding);
    column->setSpacing(style.gapWide);
    outer->addWidget(new CenterColumn(body, style.measure > 0 ? style.measure + 2 * style.pagePadding : 0, this));

    auto* head = new QHBoxLayout;
    head->setSpacing(style.sectionGap);
    auto* picture = new QLabel(body);
    picture->setToolTip(tr("The Plynth logo. It is not part of the CC0 samples"));
    const int logoSize = style.unit * 16;
    if (!logo.isNull()) picture->setPixmap(logo.scaled(logoSize, logoSize, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    head->addWidget(picture, 0, Qt::AlignTop);
    auto* titles = new QVBoxLayout;
    titles->setSpacing(style.gapTight);
    auto* name = new QLabel(QStringLiteral("Plynth"), body);
    setGuideText(name, style.display);
    titles->addWidget(name);
    auto* version = new QLabel(tr("Version %1 %2").arg(fromCore(info.version), QString::fromUtf8(kReleaseChannel.data(), static_cast<qsizetype>(kReleaseChannel.size()))), body);
    setGuideText(version, style.mono);
    version->setToolTip(tr("The version of this copy of Plynth"));
    version->setTextInteractionFlags(Qt::TextSelectableByMouse);
    titles->addWidget(version);
    auto* copyright = new QLabel(fromCore(info.copyright), body);
    setGuideText(copyright, style.smallText, "small");
    copyright->setWordWrap(true);
    copyright->setTextInteractionFlags(Qt::TextSelectableByMouse);
    titles->addWidget(copyright);
    titles->addStretch(1);
    head->addLayout(titles, 1);
    column->addLayout(head);

    column->addWidget(sentence(tr("Plynth's source is %1. This program includes Qt Quick 3D and Qt Quick Timeline, "
                                  "so it is distributed under GPL version 3.")
                                   .arg(fromCore(info.sourceLicense)),
                               style, false, body));
    column->addWidget(sentence(tr("The sample plans, models, materials, shapes and projects are dedicated to the "
                                  "public domain under %1.")
                                   .arg(fromCore(info.sampleLicense)),
                               style, false, body));
    column->addWidget(sentence(tr("The logo is not part of the CC0 samples."), style, true, body));
    if (!info.status.ok()) {
        column->addWidget(sentence(tr("The license notices are missing from this copy of Plynth."), style, true, body));
    }

    column->addWidget(groupHeading(tr("Sponsors"), style, body));
    const QString sponsorUrl = QString::fromUtf8(kSponsorsUrl.data(), static_cast<qsizetype>(kSponsorsUrl.size()));
    QStringList thanked;
    for (const plynth::Sponsor& sponsor : info.sponsors) {
        const QString shown = sponsor.name.empty() ? fromCore(sponsor.login) : fromCore(sponsor.name);
        thanked << QStringLiteral("<a href=\"%1\">%2</a>").arg(fromCore(sponsor.url).toHtmlEscaped(), shown.toHtmlEscaped());
    }
    QLabel* sponsorLine = sentence(thanked.isEmpty()
                                       ? tr("No sponsors yet. <a href=\"%1\">Sponsor Plynth on GitHub</a> to keep it free.").arg(sponsorUrl)
                                       : tr("Thank you to %1. <a href=\"%2\">Sponsor Plynth on GitHub</a>.").arg(thanked.join(QStringLiteral(", ")), sponsorUrl),
                                   style, false, body);
    sponsorLine->setTextFormat(Qt::RichText);
    sponsorLine->setTextInteractionFlags(Qt::TextBrowserInteraction);
    sponsorLine->setOpenExternalLinks(true);
    sponsorLine->setToolTip(tr("People who sponsor Plynth's development"));
    column->addWidget(sponsorLine);

    column->addWidget(groupHeading(tr("Third party notices"), style, body));
    notices_ = new QTextBrowser(body);
    notices_->setObjectName(QStringLiteral("guideNotices"));
    notices_->setToolTip(tr("Every library, font and data file Plynth ships, with its license"));
    notices_->setOpenLinks(false);
    HelpPageLook look = helpPageLook(style);
    look.margin = style.gapTight;
    QTextDocument* document = renderHelpMarkdown(fromCore(info.notices), look).release();
    document->setParent(notices_);
    notices_->setDocument(document);
    connect(notices_, &QTextBrowser::anchorClicked, this, &AboutPage::linkClicked);
    column->addWidget(notices_, 3);

    column->addWidget(groupHeading(tr("License texts"), style, body));
    texts_ = new QListWidget(body);
    texts_->setObjectName(QStringLiteral("guideRows"));
    texts_->setToolTip(tr("The full license texts. Click one, or press Enter on it, to read it"));
    texts_->setFont(style.mono);
    texts_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    texts_->setUniformItemSizes(true);
    texts_->viewport()->setMouseTracking(true);
    const std::filesystem::path textsFolder = licensesFolder / std::filesystem::path(u8"texts");
    for (const std::filesystem::path& file : info.licenseFiles) {
        const std::filesystem::path relative = file.lexically_relative(textsFolder);
        auto* item = new QListWidgetItem(QString::fromStdWString(relative.generic_wstring()), texts_);
        item->setData(Qt::UserRole, QString::fromStdWString(file.wstring()));
        item->setSizeHint(QSize(0, style.rowHeight));
    }
    const auto openText = [this](QListWidgetItem* item) {
        emit licenseFileRequested(std::filesystem::path(item->data(Qt::UserRole).toString().toStdWString()));
    };
    connect(texts_, &QListWidget::itemActivated, this, openText);
    connect(texts_, &QListWidget::itemClicked, this, openText);
    column->addWidget(texts_, 2);
}

}
