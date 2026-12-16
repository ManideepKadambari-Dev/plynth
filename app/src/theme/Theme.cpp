#include <algorithm>
#include "Theme.h"

#include "widgets/FocusRing.h"

#include <QApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFontDatabase>
#include <QGraphicsDropShadowEffect>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QMap>
#include <QPalette>
#include <QProxyStyle>
#include <QRegularExpression>
#include <QStyle>
#include <QStandardPaths>
#include <QStyleFactory>
#include <QToolTip>
#include <QWidget>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace plynth::app {

namespace {

// The app's style over the platform one: tooltips wait the theme's delay, and Qt's own widget animations stop
// when motion is off.
class ThemeStyle : public QProxyStyle {
public:
    using QProxyStyle::QProxyStyle;

    // Answers the tooltip delay and the animation time from the theme, everything else as the base style does.
    int styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget,
                  QStyleHintReturn* returnData) const override
    {
        const Theme& t = Theme::instance();
        if (hint == SH_ToolTip_WakeUpDelay)
            return t.tooltipDelayMs();
        if (hint == SH_Widget_Animation_Duration && !t.animationsOn())
            return 0;
        return QProxyStyle::styleHint(hint, option, widget, returnData);
    }
};

}

// Returns the one shared theme.
Theme& Theme::instance()
{
    static Theme theme;
    return theme;
}

// One shared Fusion style for inputs. Other widgets keep the menu look from milestone 2.
QStyle* Theme::controlStyle() const
{
    static QStyle* style = new ThemeStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    return style;
}

// Plain neutral defaults, used only when the theme file cannot be read. The type scale has its values from the
// start, so text keeps its sizes even then.
Theme::Theme()
    : ground_(Qt::black), canvas_(Qt::black), panel_(Qt::darkGray), raised_(Qt::darkGray), overlay_(Qt::darkGray),
      hover_(Qt::gray), divider_(Qt::gray), line_(Qt::gray), text_(Qt::white), muted_(Qt::lightGray),
      disabled_(Qt::gray), action_(Qt::white), onAction_(Qt::black), secondary_(Qt::darkGray), onSecondary_(Qt::white),
      accent_(Qt::lightGray), onAccent_(Qt::black), focus_(Qt::white), selection_(Qt::darkGray),
      success_(Qt::lightGray), warning_(Qt::lightGray), danger_(Qt::lightGray), info_(Qt::lightGray),
      signalBlue_(Qt::lightGray), signalAmber_(Qt::gray), sheet_(Qt::white), sheetInk_(Qt::black),
      planLine_(Qt::darkGray), planRoom_(Qt::lightGray), planSelection_(Qt::darkGray), viewport3d_(Qt::darkGray),
      uiFamily_("Segoe UI"), displayFamily_("Segoe UI"), monoFamily_("Consolas"),
      fallbackUi_("Segoe UI"), fallbackMono_("Consolas")
{
    ansi_.fill(Qt::gray);
    const auto role = [&](TextRole r, const char* family, int size, int line, int weight, double tracking,
                          bool upper = false, bool tabular = false) {
        const auto i = static_cast<size_t>(r);
        textFamilyKey_[i] = QString::fromLatin1(family);
        textStyles_[i] = TextStyle{QString(), size, weight, line, tracking, upper, tabular};
    };
    role(TextRole::Display, "display", 28, 36, 600, -0.02);
    role(TextRole::Title, "display", 20, 28, 600, -0.01);
    role(TextRole::Heading, "ui", 15, 22, 600, 0.0);
    role(TextRole::Body, "ui", 13, 20, 400, 0.0);
    role(TextRole::Label, "ui", 13, 20, 500, 0.0);
    role(TextRole::Small, "ui", 12, 16, 400, 0.0);
    role(TextRole::Caption, "ui", 11, 16, 600, 0.06, true);
    role(TextRole::Mono, "mono", 12, 16, 400, 0.0, false, true);
    role(TextRole::MonoStrong, "mono", 12, 16, 500, 0.0, false, true);
    shadows_[0] = Shadow{12, 32, QColor(0, 0, 0, 115)};
    shadows_[1] = Shadow{24, 64, QColor(0, 0, 0, 140)};
    shadows_[2] = Shadow{18, 40, QColor(0, 0, 0, 128)};
    resolveTextFamilies();
}

// Reads colors, fonts and spacing from the JSON file in the resources.
bool Theme::load(const QString& resourcePath)
{
    QFile file(resourcePath);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    if (root.isEmpty())
        return false;

    const QJsonObject colors = root["colors"].toObject();
    auto pick = [&](const char* key, QColor& target) {
        const QColor c(colors[key].toString());
        if (c.isValid())
            target = c;
    };
    pick("ground", ground_);
    pick("canvas", canvas_);
    pick("panel", panel_);
    pick("raised", raised_);
    pick("overlay", overlay_);
    pick("hover", hover_);
    pick("divider", divider_);
    pick("line", line_);
    pick("text", text_);
    pick("muted", muted_);
    pick("disabled", disabled_);
    pick("action", action_);
    pick("onAction", onAction_);
    pick("secondary", secondary_);
    pick("onSecondary", onSecondary_);
    pick("accent", accent_);
    pick("onAccent", onAccent_);
    pick("focus", focus_);
    pick("selection", selection_);
    pick("success", success_);
    pick("warning", warning_);
    pick("danger", danger_);
    pick("info", info_);
    pick("signalBlue", signalBlue_);
    pick("signalAmber", signalAmber_);
    pick("sheet", sheet_);
    pick("sheetInk", sheetInk_);
    pick("planLine", planLine_);
    pick("planRoom", planRoom_);
    pick("planSelection", planSelection_);
    pick("viewport3d", viewport3d_);
    pick("canvasDot", canvasDot_);

    const QJsonObject fonts = root["fonts"].toObject();
    uiFamily_ = fonts["ui"].toString(uiFamily_);
    displayFamily_ = fonts["uiDisplay"].toString(uiFamily_);
    monoFamily_ = fonts["mono"].toString(monoFamily_);
    fallbackUi_ = fonts["uiFallback"].toString(fallbackUi_);
    fallbackMono_ = fonts["monoFallback"].toString(fallbackMono_);

    const QJsonObject type = root["type"].toObject();
    static const std::array<const char*, 9> roleKeys = {"display", "title", "heading", "body", "label",
                                                        "small", "caption", "mono", "monoStrong"};
    for (size_t i = 0; i < roleKeys.size(); ++i) {
        const QJsonObject entry = type[roleKeys[i]].toObject();
        if (entry.isEmpty())
            continue;
        TextStyle& st = textStyles_[i];
        textFamilyKey_[i] = entry["font"].toString(textFamilyKey_[i]);
        st.pixelSize = entry["size"].toInt(st.pixelSize);
        st.lineHeight = entry["lineHeight"].toInt(st.lineHeight);
        st.weight = entry["weight"].toInt(st.weight);
        st.trackingEm = entry["tracking"].toDouble(st.trackingEm);
        st.upperCase = entry["upperCase"].toBool(st.upperCase);
        st.tabularNumbers = entry["tabularNumbers"].toBool(st.tabularNumbers);
    }

    const QJsonObject radius = root["radius"].toObject();
    radiusControl_ = radius["control"].toInt(radiusControl_);
    radiusCard_ = radius["card"].toInt(radiusCard_);
    radiusDialog_ = radius["dialog"].toInt(radiusDialog_);
    radiusPill_ = radius["pill"].toInt(radiusPill_);

    const QJsonObject elevation = root["elevation"].toObject();
    static const std::array<const char*, 3> shadowKeys = {"overlay", "dialog", "sheet"};
    for (size_t i = 0; i < shadowKeys.size(); ++i) {
        const QJsonObject entry = elevation[shadowKeys[i]].toObject();
        if (entry.isEmpty())
            continue;
        Shadow& sh = shadows_[i];
        sh.offsetY = entry["offsetY"].toInt(sh.offsetY);
        sh.blur = entry["blur"].toInt(sh.blur);
        QColor c(entry["color"].toString());
        if (c.isValid()) {
            c.setAlphaF(static_cast<float>(std::clamp(entry["alpha"].toDouble(1.0), 0.0, 1.0)));
            sh.color = c;
        }
    }

    const QJsonObject motion = root["motion"].toObject();
    hoverMs_ = motion["hoverMs"].toInt(hoverMs_);
    pressMs_ = motion["pressMs"].toInt(pressMs_);
    panelMs_ = motion["panelMs"].toInt(panelMs_);
    pageMs_ = motion["pageMs"].toInt(pageMs_);
    railDelayMs_ = motion["railDelayMs"].toInt(railDelayMs_);
    tooltipDelayMs_ = motion["tooltipDelayMs"].toInt(tooltipDelayMs_);
    noticeMs_ = motion["noticeMs"].toInt(noticeMs_);
    const QString easingName = motion["easing"].toString();
    if (easingName == QLatin1String("Linear"))
        easing_ = QEasingCurve(QEasingCurve::Linear);
    else if (easingName == QLatin1String("OutQuad"))
        easing_ = QEasingCurve(QEasingCurve::OutQuad);
    else if (easingName == QLatin1String("InOutCubic"))
        easing_ = QEasingCurve(QEasingCurve::InOutCubic);
    else
        easing_ = QEasingCurve(QEasingCurve::OutCubic);

    const QJsonObject spacing = root["spacing"].toObject();
    unit_ = spacing["unit"].toInt(unit_);
    titleBarHeight_ = spacing["titleBarHeight"].toInt(titleBarHeight_);
    titleButtonWidth_ = spacing["titleButtonWidth"].toInt(titleButtonWidth_);
    resizeBorder_ = spacing["resizeBorder"].toInt(resizeBorder_);
    radiusControl_ = spacing["radius"].toInt(radiusControl_);
    logoSize_ = spacing["logoSize"].toInt(logoSize_);
    sheetPadding_ = spacing["sheetPadding"].toInt(sheetPadding_);
    pointDot_ = spacing["pointDot"].toInt(pointDot_);
    assetsWidth_ = spacing["assetsWidth"].toInt(assetsWidth_);
    toolWindowWidth_ = spacing["toolWindowWidth"].toInt(toolWindowWidth_);
    toolWindowHeight_ = spacing["toolWindowHeight"].toInt(toolWindowHeight_);
    windowMinWidth_ = spacing["windowMinWidth"].toInt(windowMinWidth_);
    windowMinHeight_ = spacing["windowMinHeight"].toInt(windowMinHeight_);
    toolWindowNarrowWidth_ = spacing["toolWindowNarrowWidth"].toInt(toolWindowNarrowWidth_);
    toolWindowColumnWidth_ = spacing["toolWindowColumnWidth"].toInt(toolWindowColumnWidth_);
    detailsMinWidth_ = spacing["detailsMinWidth"].toInt(detailsMinWidth_);
    detailsMaxWidth_ = spacing["detailsMaxWidth"].toInt(detailsMaxWidth_);
    thumbnailTile_ = spacing["thumbnailTile"].toInt(thumbnailTile_);
    thumbnailLarge_ = spacing["thumbnailLarge"].toInt(thumbnailLarge_);
    setupRowGap_ = spacing["setupRowGap"].toInt(setupRowGap_);
    dialogMargin_ = spacing["dialogMargin"].toInt(dialogMargin_);
    sectionGap_ = spacing["sectionGap"].toInt(sectionGap_);
    snapRadius_ = spacing["snapRadius"].toInt(snapRadius_);
    wallViewMinHeight_ = spacing["wallViewMinHeight"].toInt(wallViewMinHeight_);
    wallViewMargin_ = spacing["wallViewMargin"].toInt(wallViewMargin_);
    handleSize_ = spacing["handleSize"].toInt(handleSize_);
    bendHandle_ = spacing["bendHandle"].toInt(bendHandle_);
    railingLine_ = spacing["railingLine"].toInt(railingLine_);
    railingPost_ = spacing["railingPost"].toInt(railingPost_);
    railingGlassGap_ = spacing["railingGlassGap"].toInt(railingGlassGap_);
    siteLine_ = spacing["siteLine"].toInt(siteLine_);
    siteWallLine_ = spacing["siteWallLine"].toInt(siteWallLine_);
    gateLine_ = spacing["gateLine"].toInt(gateLine_);
    proposalDash_ = spacing["proposalDash"].toInt(proposalDash_);
    pickerColumnWidth_ = spacing["pickerColumnWidth"].toInt(pickerColumnWidth_);
    pickerRowHeight_ = spacing["pickerRowHeight"].toInt(pickerRowHeight_);
    materialSwatch_ = spacing["materialSwatch"].toInt(materialSwatch_);
    materialGridThumb_ = spacing["materialGridThumb"].toInt(materialGridThumb_);
    previewWidth_ = spacing["previewWidth"].toInt(previewWidth_);
    rotationHandle_ = spacing["rotationHandle"].toInt(rotationHandle_);
    itemLabelMinPixels_ = spacing["itemLabelMinPixels"].toInt(itemLabelMinPixels_);
    problemMarker_ = spacing["problemMarker"].toInt(problemMarker_);
    lightMarker_ = spacing["lightMarker"].toInt(lightMarker_);
    stripLine_ = spacing["stripLine"].toInt(stripLine_);
    stripGlow_ = spacing["stripGlow"].toInt(stripGlow_);
    deckBoardStep_ = spacing["deckBoardStep"].toInt(deckBoardStep_);
    qualityMark_ = spacing["qualityMark"].toInt(qualityMark_);
    markStroke_ = spacing["markStroke"].toDouble(markStroke_);
    previewButton_ = spacing["previewButton"].toInt(previewButton_);
    helpListWidth_ = spacing["helpListWidth"].toInt(helpListWidth_);
    scrollBarWidth_ = spacing["scrollBarWidth"].toInt(scrollBarWidth_);
    gapTight_ = spacing["gapTight"].toInt(gapTight_);
    gap_ = spacing["gap"].toInt(gap_);
    gapWide_ = spacing["gapWide"].toInt(gapWide_);
    pagePadding_ = spacing["pagePadding"].toInt(pagePadding_);
    pageMargin_ = spacing["pageMargin"].toInt(pageMargin_);
    panelPadding_ = spacing["panelPadding"].toInt(panelPadding_);
    controlHeight_ = spacing["controlHeight"].toInt(controlHeight_);
    rowHeight_ = spacing["rowHeight"].toInt(rowHeight_);
    labelColumn_ = spacing["labelColumn"].toInt(labelColumn_);
    iconSize_ = spacing["iconSize"].toInt(iconSize_);
    iconSizeSmall_ = spacing["iconSizeSmall"].toInt(iconSizeSmall_);
    iconStroke_ = spacing["iconStroke"].toDouble(iconStroke_);
    focusRing_ = spacing["focusRing"].toInt(focusRing_);
    topBarHeight_ = spacing["topBarHeight"].toInt(topBarHeight_);
    statusBarHeight_ = spacing["statusBarHeight"].toInt(statusBarHeight_);
    floorTabsHeight_ = spacing["floorTabsHeight"].toInt(floorTabsHeight_);
    railWidth_ = spacing["railWidth"].toInt(railWidth_);
    railOpenWidth_ = spacing["railOpenWidth"].toInt(railOpenWidth_);
    inspectorWidth_ = spacing["inspectorWidth"].toInt(inspectorWidth_);
    inspectorMinWidth_ = spacing["inspectorMinWidth"].toInt(inspectorMinWidth_);
    inspectorMaxWidth_ = spacing["inspectorMaxWidth"].toInt(inspectorMaxWidth_);
    inspectorGrip_ = spacing["inspectorGrip"].toInt(inspectorGrip_);
    inspectorWideWidth_ = spacing["inspectorWideWidth"].toInt(inspectorWideWidth_);
    inspectorTerminalWidth_ = spacing["inspectorTerminalWidth"].toInt(inspectorTerminalWidth_);
    wideScreenWidth_ = spacing["wideScreenWidth"].toInt(wideScreenWidth_);
    sideTabWidth_ = spacing["sideTabWidth"].toInt(sideTabWidth_);
    dragPixelsPerStep_ = std::max(1, spacing["dragPixelsPerStep"].toInt(dragPixelsPerStep_));
    bottomPanelHeight_ = spacing["bottomPanelHeight"].toInt(bottomPanelHeight_);
    bottomPanelMinHeight_ = spacing["bottomPanelMinHeight"].toInt(bottomPanelMinHeight_);
    dialogWidth_ = spacing["dialogWidth"].toInt(dialogWidth_);
    dialogWideWidth_ = spacing["dialogWideWidth"].toInt(dialogWideWidth_);
    cardMinWidth_ = spacing["cardMinWidth"].toInt(cardMinWidth_);
    canvasDotStep_ = spacing["canvasDotStep"].toInt(canvasDotStep_);
    hairline_ = std::max(1, spacing["hairline"].toInt(hairline_));

    const QJsonObject opacity = root["opacity"].toObject();
    overlay3dOpacity_ = opacity["overlay3d"].toDouble(overlay3dOpacity_);
    floorBelowOpacity_ = opacity["floorBelow"].toDouble(floorBelowOpacity_);
    roofAreaOpacity_ = opacity["roofArea"].toDouble(roofAreaOpacity_);
    stripGlowOpacity_ = opacity["stripGlow"].toDouble(stripGlowOpacity_);
    deckAreaOpacity_ = opacity["deckArea"].toDouble(deckAreaOpacity_);
    const QJsonObject preview = root["preview"].toObject();
    const QColor light(preview["lightColor"].toString());
    if (light.isValid())
        lightColor_ = light;
    const auto readColor = [&](const char* key, QColor& target) {
        const QColor c(preview[key].toString());
        if (c.isValid())
            target = c;
    };
    readColor("skyTopColor", skyTop_);
    readColor("skyHorizonColor", skyHorizon_);
    readColor("groundHorizonColor", groundHorizon_);
    readColor("groundBottomColor", groundBottom_);
    keyLightBrightness_ = preview["keyLightBrightness"].toDouble(keyLightBrightness_);
    probeExposure_ = preview["probeExposure"].toDouble(probeExposure_);
    aoStrength_ = preview["aoStrength"].toInt(aoStrength_);

    const QJsonObject effects = root["effects"].toObject();
    overlayAlpha_ = effects["overlayAlpha"].toInt(overlayAlpha_);
    readOnlyDim_ = effects["readOnlyDim"].toInt(readOnlyDim_);
    terminalSelectionAlpha_ = effects["terminalSelectionAlpha"].toInt(terminalSelectionAlpha_);
    roomFillAlpha_ = effects["roomFillAlpha"].toInt(roomFillAlpha_);
    proposalFillAlpha_ = effects["proposalFillAlpha"].toInt(proposalFillAlpha_);
    proposalLineAlpha_ = effects["proposalLineAlpha"].toInt(proposalLineAlpha_);
    itemFillAlpha_ = effects["itemFillAlpha"].toInt(itemFillAlpha_);
    siteFillAlpha_ = effects["siteFillAlpha"].toInt(siteFillAlpha_);
    scrollHandleAlpha_ = effects["scrollHandleAlpha"].toInt(scrollHandleAlpha_);
    wallShadeAlpha_ = effects["wallShadeAlpha"].toInt(wallShadeAlpha_);
    wallHatchAlpha_ = effects["wallHatchAlpha"].toInt(wallHatchAlpha_);
    labelBackingAlpha_ = effects["labelBackingAlpha"].toInt(labelBackingAlpha_);

    const QJsonArray ansi = root["terminal"].toObject()["ansi"].toArray();
    for (int i = 0; i < 16 && i < ansi.size(); ++i) {
        const QColor c(ansi[i].toString());
        if (c.isValid())
            ansi_[static_cast<size_t>(i)] = c;
    }
    resolveTextFamilies();
    return true;
}

// Registers the bundled font files. If a family did not load, its fallback name is used.
void Theme::loadBundledFonts()
{
    QDirIterator it(":/fonts", {"*.ttf"}, QDir::Files);
    while (it.hasNext())
        QFontDatabase::addApplicationFont(it.next());

    const QStringList families = QFontDatabase::families();
    if (!families.contains(uiFamily_))
        uiFamily_ = fallbackUi_;
    if (!families.contains(monoFamily_))
        monoFamily_ = fallbackMono_;
    // Some font engines list a static cut under its legacy name, such as "Inter Display SemiBold".
    if (!families.contains(displayFamily_) && families.contains(displayFamily_ + QStringLiteral(" SemiBold")))
        displayFamily_ += QStringLiteral(" SemiBold");
    if (!families.contains(displayFamily_))
        displayFamily_ = uiFamily_;
    resolveTextFamilies();
}

// Fills in the family of each text role from the family it asks for in the file.
void Theme::resolveTextFamilies()
{
    for (size_t i = 0; i < textStyles_.size(); ++i) {
        const QString& key = textFamilyKey_[i];
        textStyles_[i].family = key == QLatin1String("mono")      ? monoFamily_
                                : key == QLatin1String("display") ? displayFamily_
                                                                  : uiFamily_;
    }
}

// Builds a font in the UI family at a pixel size.
QFont Theme::uiFont(int pixelSize, int weight) const
{
    QFont f(uiFamily_);
    f.setFamilies({uiFamily_, fallbackUi_});
    f.setPixelSize(pixelSize > 0 ? pixelSize : sizeNormal());
    f.setWeight(static_cast<QFont::Weight>(weight));
    f.setHintingPreference(QFont::PreferVerticalHinting);
    return f;
}

// Builds a font in the monospace family for numbers and measurements.
QFont Theme::monoFont(int pixelSize) const
{
    QFont f(monoFamily_);
    f.setFamilies({monoFamily_, fallbackMono_});
    f.setPixelSize(pixelSize > 0 ? pixelSize : sizeNormal());
    f.setHintingPreference(QFont::PreferVerticalHinting);
    f.setFeature(QFont::Tag("liga"), 0);
    f.setFeature(QFont::Tag("calt"), 0);
    f.setFeature(QFont::Tag("tnum"), 1);
    return f;
}

// Fills the {name} places of a style sheet with theme values.
static QString fillSheet(QString sheet, const QMap<QString, QString>& values)
{
    for (auto it = values.cbegin(); it != values.cend(); ++it)
        sheet.replace(QLatin1Char('{') + it.key() + QLatin1Char('}'), it.value());
    return sheet;
}

// A copy of a theme icon with its colour filled in, as a file the style sheet can point at, because a style sheet
// draws an svg with the default colour. Falls back to the plain icon when the copy cannot be written.
static QString tintedIconUrl(const QString& name, const QColor& colour)
{
    const QString plain = QStringLiteral(":/icons/%1.svg").arg(name);
    QFile source(plain);
    if (!source.open(QIODevice::ReadOnly))
        return plain;
    QString text = QString::fromUtf8(source.readAll());
    text.replace(QStringLiteral("currentColor"), colour.name());
    const QDir folder(QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/plynth-theme"));
    if (!folder.mkpath(QStringLiteral(".")))
        return plain;
    const QString path = folder.filePath(QStringLiteral("%1-%2.svg").arg(name, colour.name().mid(1)));
    if (!QFile::exists(path)) {
        QFile out(path);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return plain;
        out.write(text.toUtf8());
    }
    return path;
}

// The theme values a style sheet can name, as text.
static QMap<QString, QString> sheetValues(const Theme& t)
{
    const auto px = [](int v) { return QString::number(v) + QStringLiteral("px"); };
    QMap<QString, QString> v;
    v["ground"] = t.ground().name();
    v["canvas"] = t.canvas().name();
    v["panel"] = t.panel().name();
    v["raised"] = t.raised().name();
    v["overlay"] = t.overlay().name();
    v["hover"] = t.hover().name();
    v["overlayHover"] = t.overlay().lighter(122).name();
    v["overlayPressed"] = t.overlay().lighter(140).name();
    v["divider"] = t.divider().name();
    v["line"] = t.line().name();
    v["text"] = t.text().name();
    v["muted"] = t.muted().name();
    v["disabled"] = t.disabled().name();
    v["action"] = t.action().name();
    v["actionHover"] = t.action().lighter(104).name();
    v["actionPressed"] = t.action().darker(108).name();
    v["onAction"] = t.onAction().name();
    v["secondary"] = t.secondary().name();
    v["onSecondary"] = t.onSecondary().name();
    v["accent"] = t.accent().name();
    v["onAccent"] = t.onAccent().name();
    v["focus"] = t.focus().name();
    v["selection"] = t.selection().name();
    v["selectionHover"] = t.selectionHover().name();
    v["success"] = t.success().name();
    v["warning"] = t.warning().name();
    v["danger"] = t.danger().name();
    const QColor danger = t.danger();
    const auto tint = [&danger](double alpha) {
        return QStringLiteral("rgba(%1, %2, %3, %4)").arg(danger.red()).arg(danger.green()).arg(danger.blue()).arg(alpha);
    };
    v["dangerHover"] = tint(0.14);
    v["dangerPressed"] = tint(0.22);
    v["info"] = t.info().name();
    v["working"] = t.signalAmber().name();
    v["unit"] = px(t.unit());
    v["half"] = px(std::max(1, t.unit() / 2));
    v["gapTight"] = px(t.gapTight());
    v["gap"] = px(t.gap());
    v["gapWide"] = px(t.gapWide());
    v["gapWideLess"] = px(t.gapWide() - 1);
    v["gapTightLess"] = px(t.gapTight() - 1);
    v["controlInner"] = px(t.controlHeight() - 2);
    v["control"] = px(t.controlHeight());
    v["ring"] = px(t.focusRing());
    v["radiusControl"] = px(t.radiusControl());
    v["radiusCard"] = px(t.radiusCard());
    v["radiusPill"] = px(t.radiusPill());
    v["radiusSmall"] = px(std::max(1, t.radiusControl() / 2));
    v["indicator"] = px(t.iconSizeSmall() - 2);
    v["indicatorRound"] = px((t.iconSizeSmall() - 2) / 2);
    v["hairline"] = px(t.hairline());
    v["chevronDown"] = tintedIconUrl(QStringLiteral("chevron-down"), t.muted());
    v["chevronSize"] = px(t.iconSizeSmall());
    return v;
}

// Style sheet for the whole app, made only from theme values: the base look of every kind of control with its
// hover, pressed, checked and disabled states, then one rule set for each style role. No state changes a border's
// width, so nothing moves when the mouse or the keyboard comes to a control. Keyboard focus is the ring that
// FocusRing draws outside the control; fields also take the focus colour on their border while they are edited.
QString Theme::styleSheet() const
{
    const QString sheet = QStringLiteral(R"(
        QWidget { color: {text}; }
        QMainWindow, QDialog { background: {ground}; }
        QLabel { background: transparent; }
        QLabel:disabled { color: {disabled}; }
        QMenuBar { background: transparent; color: {text}; }
        QMenuBar::item { background: transparent; padding: {unit} {gap}; border-radius: {radiusControl}; }
        QMenuBar::item:selected { background: {hover}; }
        QMenuBar::item:pressed { background: {overlay}; }
        QMenu { background: {overlay}; color: {text}; border: 1px solid {divider}; padding: {unit} 0px; }
        QMenu::item { padding: {unit} {gapWide}; border-radius: {radiusSmall}; margin: 0px {unit}; }
        QMenu::item:selected { background: {overlayHover}; }
        QMenu::item:disabled { color: {disabled}; background: transparent; }
        QMenu::separator { height: 1px; background: {divider}; margin: {unit} 0px; }
        QToolTip { background: {overlay}; color: {text}; border: 1px solid {divider}; padding: {unit} {gapTight}; }

        QPushButton {
            background: {secondary}; color: {onSecondary}; border: 1px solid {line};
            border-radius: {radiusControl}; padding: 0px {gapWideLess}; min-height: {controlInner};
        }
        QPushButton:hover { background: {hover}; }
        QPushButton:pressed { background: {overlay}; }
        QPushButton:checked { background: {selection}; border-color: {accent}; }
        QPushButton:checked:hover { background: {selectionHover}; }
        QPushButton:default { background: {action}; color: {onAction}; border-color: {action}; }
        QPushButton:default:hover { background: {actionHover}; border-color: {actionHover}; }
        QPushButton:default:pressed { background: {actionPressed}; border-color: {actionPressed}; }
        QPushButton:disabled { background: {panel}; color: {disabled}; border-color: {divider}; }

        QToolButton { background: transparent; color: {text}; border: 1px solid transparent; border-radius: {radiusControl}; padding: {half}; }
        QToolButton:hover { background: {hover}; }
        QToolButton:pressed { background: {overlay}; }
        QToolButton:checked { background: {raised}; color: {accent}; }
        QToolButton:checked:hover { background: {hover}; }
        QToolButton:disabled { color: {disabled}; background: transparent; }

        QLineEdit, QAbstractSpinBox, QComboBox {
            background: {ground}; color: {text}; border: 1px solid {line}; border-radius: {radiusControl};
            padding: 0px {gapTight}; min-height: {controlInner};
            selection-background-color: {selection}; selection-color: {text};
        }
        QLineEdit:hover, QAbstractSpinBox:hover, QComboBox:hover { border-color: {muted}; }
        QLineEdit:focus, QAbstractSpinBox:focus, QComboBox:focus, QComboBox:on { border-color: {focus}; }
        QLineEdit:disabled, QAbstractSpinBox:disabled, QComboBox:disabled { color: {disabled}; border-color: {divider}; background: {panel}; }
        QLineEdit[readOnly="true"] { background: {panel}; border-color: {divider}; }
        QComboBox::drop-down { border: none; width: {gapWide}; subcontrol-origin: padding; subcontrol-position: center right; }
        QComboBox::down-arrow { image: url("{chevronDown}"); width: {chevronSize}; height: {chevronSize}; }
        QAbstractSpinBox::up-button, QAbstractSpinBox::down-button { width: 0px; height: 0px; border: none; background: transparent; }
        QAbstractSpinBox::up-arrow, QAbstractSpinBox::down-arrow { width: 0px; height: 0px; image: none; }
        QComboBox QAbstractItemView {
            background: {overlay}; color: {text}; border: 1px solid {divider};
            selection-background-color: {overlayHover}; selection-color: {text}; outline: 0px;
        }

        QAbstractButton, QTabBar, QTabBar::tab { outline: 0px; }
        QCheckBox, QRadioButton { spacing: {gapTight}; background: transparent; }
        QCheckBox:disabled, QRadioButton:disabled { color: {disabled}; }
        QCheckBox::indicator, QListView::indicator, QTreeView::indicator {
            width: {indicator}; height: {indicator}; border: 1px solid {line}; border-radius: {radiusSmall}; background: {ground};
        }
        QRadioButton::indicator {
            width: {indicator}; height: {indicator}; border: 1px solid {line}; border-radius: {indicatorRound}; background: {ground};
        }
        QCheckBox::indicator:hover, QRadioButton::indicator:hover, QListView::indicator:hover, QTreeView::indicator:hover { border-color: {text}; }
        QCheckBox::indicator:pressed, QRadioButton::indicator:pressed { background: {overlay}; }
        QCheckBox::indicator:checked, QRadioButton::indicator:checked, QListView::indicator:checked, QTreeView::indicator:checked {
            background: {accent}; border-color: {accent};
        }
        QCheckBox::indicator:checked, QListView::indicator:checked, QTreeView::indicator:checked { image: url(:/icons/check.svg); }
        QCheckBox::indicator:checked:hover, QRadioButton::indicator:checked:hover { background: {focus}; border-color: {focus}; }
        QCheckBox::indicator:indeterminate { background: {selection}; border-color: {accent}; }
        QCheckBox::indicator:disabled, QRadioButton::indicator:disabled, QListView::indicator:disabled, QTreeView::indicator:disabled {
            border-color: {divider}; background: {panel};
        }
        QCheckBox::indicator:checked:disabled, QRadioButton::indicator:checked:disabled { background: {disabled}; border-color: {disabled}; }

        QTabBar::tab { background: transparent; color: {muted}; border: none; border-bottom: 2px solid transparent; padding: {gapTight} {gapWide}; }
        QTabBar::tab:hover { color: {text}; }
        QTabBar::tab:selected { color: {text}; border-bottom-color: {accent}; }
        QTabBar::tab:disabled { color: {disabled}; }

        QListView, QTreeView {
            background: {ground}; color: {text}; border: 1px solid {divider}; border-radius: {radiusControl};
            selection-background-color: {selection}; selection-color: {text}; outline: 0px;
        }
        QListView::item:hover, QTreeView::item:hover { background: {hover}; }
        QListView::item:selected, QTreeView::item:selected { background: {selection}; color: {text}; }
        QListView::item:selected:hover, QTreeView::item:selected:hover { background: {selectionHover}; }
        QListView::item:disabled, QTreeView::item:disabled { color: {disabled}; }

        QProgressBar { background: {raised}; border: none; border-radius: {radiusSmall}; color: {text}; text-align: center; }
        QProgressBar::chunk { background: {accent}; border-radius: {radiusSmall}; }
        QProgressBar:disabled::chunk { background: {disabled}; }
)");
    const QMap<QString, QString> values = sheetValues(*this);
    return fillSheet(sheet, values) + fillSheet(expandRoles(roleStyleSheet()), values) + scrollStyleSheet();
}

// One rule set for each style role and tone, keyed by the plynthRole, plynthTone and plynthText properties. A
// selector written @name stands for a push button, a tool button and any other widget with that role, and %name
// for any widget with that role as a parent of the rest of the selector.
QString Theme::roleStyleSheet() const
{
    return QStringLiteral(R"(
        @primary {
            background: {action}; color: {onAction}; border: 1px solid {action};
            border-radius: {radiusControl}; padding: 0px {gapWideLess}; min-height: {controlInner};
        }
        @primary:hover { background: {actionHover}; border-color: {actionHover}; }
        @primary:pressed { background: {actionPressed}; border-color: {actionPressed}; }
        @primary:disabled { background: {raised}; color: {disabled}; border-color: {divider}; }

        @secondary {
            background: {secondary}; color: {onSecondary}; border: 1px solid {line};
            border-radius: {radiusControl}; padding: 0px {gapWideLess}; min-height: {controlInner};
        }
        @secondary:hover { background: {hover}; }
        @secondary:pressed { background: {overlay}; }
        @secondary:checked { background: {selection}; border-color: {accent}; }
        @secondary:checked:hover { background: {selectionHover}; }
        @secondary:disabled { background: {panel}; color: {disabled}; border-color: {divider}; }

        @ghost {
            background: transparent; color: {text}; border: 1px solid transparent;
            border-radius: {radiusControl}; padding: 0px {gapTight}; min-height: {controlInner};
        }
        @ghost:hover { background: {hover}; }
        @ghost:pressed { background: {overlay}; }
        @ghost:checked { background: {raised}; color: {accent}; }
        @ghost:checked:hover { background: {hover}; }
        @ghost:disabled { background: transparent; color: {disabled}; }

        @danger {
            background: transparent; color: {danger}; border: 1px solid {danger};
            border-radius: {radiusControl}; padding: 0px {gapWideLess}; min-height: {controlInner};
        }
        @danger:hover { background: {dangerHover}; }
        @danger:pressed { background: {dangerPressed}; }
        @danger:disabled { background: transparent; color: {disabled}; border-color: {divider}; }

        @link { background: transparent; color: {accent}; border: none; padding: 0px; min-height: 0px; text-align: left; }
        @link:hover { text-decoration: underline; }
        @link:pressed { color: {focus}; text-decoration: underline; }
        @link:disabled { color: {disabled}; text-decoration: none; }

        @iconButton {
            background: transparent; color: {muted}; border: 1px solid transparent;
            border-radius: {radiusControl}; padding: {half}; min-height: 0px; min-width: 0px;
        }
        @iconButton:hover { background: {hover}; color: {text}; }
        @iconButton:pressed { background: {overlay}; color: {text}; }
        @iconButton:checked { background: {raised}; color: {accent}; }
        @iconButton:checked:hover { background: {hover}; }
        @iconButton:disabled { background: transparent; color: {disabled}; }

        @toolButton {
            background: transparent; color: {muted}; border: 1px solid transparent;
            border-radius: {radiusControl}; padding: {half}; min-height: 0px;
        }
        @toolButton:hover { background: {hover}; color: {text}; }
        @toolButton:pressed { background: {overlay}; color: {text}; }
        @toolButton:checked { background: {raised}; color: {text}; }
        @toolButton:checked:hover { background: {hover}; }
        @toolButton:disabled { background: transparent; color: {disabled}; }

        @chip {
            background: {raised}; color: {text}; border: 1px solid {divider};
            border-radius: {radiusPill}; padding: 0px {gapTight}; min-height: 0px;
        }
        @chip:hover { background: {hover}; }
        @chip:pressed { background: {overlay}; }
        @chip[plynthTone="accent"] { color: {accent}; }
        @chip[plynthTone="working"] { color: {working}; }
        @chip[plynthTone="success"] { color: {success}; }
        @chip[plynthTone="warning"] { color: {warning}; }
        @chip[plynthTone="danger"] { color: {danger}; }
        @chip:disabled { color: {disabled}; background: {panel}; }

        @card { background: {raised}; border: {hairline} solid {divider}; border-radius: {radiusCard}; }
        @card:hover { border-color: {line}; }
        *[plynthRole="card"] QProgressBar { background: {overlayPressed}; }
        @sectionHeader { color: {muted}; background: transparent; border: none; }
        @sectionHeader:hover { color: {text}; }
        @sectionHeader:pressed { color: {text}; }
        @sectionHeader:disabled { color: {disabled}; }

        @segmentTab {
            background: transparent; color: {muted}; border: 1px solid transparent;
            border-radius: {radiusControl}; padding: 0px {gap}; min-height: {controlInner};
        }
        @segmentTab:hover { color: {text}; background: {hover}; }
        @segmentTab:pressed { color: {text}; background: {overlay}; }
        @segmentTab:checked { color: {text}; background: {raised}; border-color: {divider}; }
        @segmentTab:checked:hover { background: {raised}; border-color: {line}; }
        @segmentTab:disabled { color: {disabled}; background: transparent; }

        @pillTab {
            background: transparent; color: {muted}; border: 1px solid {divider};
            border-radius: {radiusPill}; padding: 0px {gap}; min-height: {controlInner};
        }
        @pillTab:hover { color: {text}; background: {hover}; }
        @pillTab:pressed { color: {text}; background: {overlay}; }
        @pillTab:checked { color: {text}; background: {raised}; border-color: {line}; }
        @pillTab:checked:hover { border-color: {muted}; }
        @pillTab:disabled { color: {disabled}; background: transparent; }

        @fieldUnit { color: {disabled}; background: transparent; }
        @hint { color: {muted}; background: transparent; }
        @hint:disabled { color: {disabled}; }
        @toolbar { background: {panel}; }
        @divider { background: {divider}; border: none; }
        @floating { background: {overlay}; border: {hairline} solid {divider}; border-radius: {radiusPill}; }
        @columnList {
            background: transparent; border: none; border-right: {hairline} solid {divider};
            border-radius: 0px; padding: {unit} 0px; outline: none;
        }

        @pillTabBelow {
            background: transparent; color: {muted}; border: 1px dashed {divider};
            border-radius: {radiusPill}; padding: 0px {gap}; min-height: {controlInner};
        }
        @pillTabBelow:hover { color: {text}; background: {hover}; }
        @pillTabBelow:pressed { color: {text}; background: {overlay}; }
        @pillTabBelow:checked { color: {text}; background: {raised}; border-color: {line}; }
        @pillTabBelow:checked:hover { border-color: {muted}; }
        @pillTabBelow:disabled { color: {disabled}; background: transparent; }

        %floating QPushButton:hover, %floating QToolButton:hover { background: {overlayHover}; }
        %floating QPushButton:pressed, %floating QToolButton:pressed { background: {overlayPressed}; }
        %floating QPushButton:checked, %floating QToolButton:checked { background: {selection}; color: {accent}; }
        %floating QPushButton:checked:hover, %floating QToolButton:checked:hover { background: {selectionHover}; }
        %floating QPushButton:disabled, %floating QToolButton:disabled { background: transparent; color: {disabled}; }

        QLabel[plynthText="caption"] { color: {muted}; }
        QLabel[plynthText="small"] { color: {muted}; }
        QLabel[plynthTone="accent"][plynthTone="accent"] { color: {accent}; }
        QLabel[plynthTone="working"][plynthTone="working"] { color: {working}; }
        QLabel[plynthTone="success"][plynthTone="success"] { color: {success}; }
        QLabel[plynthTone="warning"][plynthTone="warning"] { color: {warning}; }
        QLabel[plynthTone="danger"][plynthTone="danger"] { color: {danger}; }
)");
}

// Writes each @name selector out as the push button, tool button and general selectors of that role, and each
// %name as the parent selector of that role. The role is named twice in each selector on purpose: that raises the
// rule above the base rules with two states, such as QPushButton:default:hover, so a focused role button in a
// dialog keeps its role's look instead of taking the main button's.
QString Theme::expandRoles(const QString& sheet)
{
    static const QRegularExpression roleSelector(
        QStringLiteral(R"(@([A-Za-z]+)((?:\[[^\]]*\]|::?[A-Za-z-]+)*))"));
    static const QRegularExpression parentSelector(QStringLiteral(R"(%([A-Za-z]+))"));
    QString out = sheet;
    out.replace(roleSelector,
                QStringLiteral(R"(QPushButton[plynthRole="\1"][plynthRole="\1"]\2, )"
                               R"(QToolButton[plynthRole="\1"][plynthRole="\1"]\2, *[plynthRole="\1"][plynthRole="\1"]\2)"));
    out.replace(parentSelector, QStringLiteral(R"(*[plynthRole="\1"][plynthRole="\1"])"));
    return out;
}

// The thin scroll bars and quiet splitter handles of every window: no arrows and no track, a rounded Muted
// handle that brightens under the mouse. Qt hides a scroll bar when there is nothing to scroll.
QString Theme::scrollStyleSheet() const
{
    const QString sheet = QStringLiteral(R"(
        QScrollBar:vertical { background: transparent; width: %1px; margin: 0px; border: none; }
        QScrollBar:horizontal { background: transparent; height: %1px; margin: 0px; border: none; }
        QScrollBar::handle { background: %3; border: none; border-radius: %2px; }
        QScrollBar::handle:vertical { min-height: %5px; }
        QScrollBar::handle:horizontal { min-width: %5px; }
        QScrollBar::handle:hover, QScrollBar::handle:pressed { background: %4; }
        QScrollBar::add-line, QScrollBar::sub-line { width: 0px; height: 0px; background: none; border: none; }
        QScrollBar::up-arrow, QScrollBar::down-arrow, QScrollBar::left-arrow, QScrollBar::right-arrow { background: none; border: none; }
        QScrollBar::add-page, QScrollBar::sub-page { background: none; }
        QAbstractScrollArea::corner { background: transparent; border: none; }
        QSplitter::handle { background: transparent; }
        QSplitter::handle:hover, QSplitter::handle:pressed { background: %6; }
    )");
    const QString handle = QStringLiteral("rgba(%1, %2, %3, %4)")
                               .arg(muted_.red())
                               .arg(muted_.green())
                               .arg(muted_.blue())
                               .arg(std::clamp(scrollHandleAlpha_, 0, 255));
    return sheet.arg(scrollBarWidth_)
        .arg(std::max(1, scrollBarWidth_ / 2))
        .arg(handle, muted_.name())
        .arg(unit_ * 6)
        .arg(divider_.name());
}

// Escapes the sentence and wraps every path or file name in a span that uses the mono font.
QString Theme::withMonoPaths(const QString& text) const
{
    static const QRegularExpression pathPattern(
        QStringLiteral(R"re((?:\.[A-Za-z0-9_-]+[\\/][^\s"'<>|]+|[A-Za-z]:[\\/][^\s"'<>|]+|\\\\[^\s"'<>|]+|[^\s"'<>|\\/]+(?:[\\/][^\s"'<>|\\/]+)*\.(?:png|jpe?g|bmp|tif|tiff|blend|fbx|obj|gltf|glb|zip|json|log|db)))re"),
        QRegularExpression::CaseInsensitiveOption);
    const QString open = QStringLiteral("<span style=\"font-family:'%1';\">").arg(monoFamily_);
    QString out;
    qsizetype last = 0;
    QRegularExpressionMatchIterator it = pathPattern.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        qsizetype end = m.capturedEnd();
        QString found = m.captured();
        while (!found.isEmpty() && QStringLiteral(".,;:)").contains(found.back())) {
            found.chop(1);
            --end;
        }
        if (found.isEmpty())
            continue;
        out += text.mid(last, m.capturedStart() - last).toHtmlEscaped();
        out += open + found.toHtmlEscaped() + QStringLiteral("</span>");
        last = end;
    }
    out += text.mid(last).toHtmlEscaped();
    return out;
}

// Sets the palette, default font and style sheet on the running application.
void Theme::apply() const
{
    QPalette p;
    p.setColor(QPalette::Window, ground_);
    p.setColor(QPalette::Base, ground_);
    p.setColor(QPalette::AlternateBase, raised_);
    p.setColor(QPalette::Button, secondary_);
    p.setColor(QPalette::WindowText, text_);
    p.setColor(QPalette::Text, text_);
    p.setColor(QPalette::ButtonText, text_);
    p.setColor(QPalette::PlaceholderText, muted_);
    p.setColor(QPalette::ToolTipBase, overlay_);
    p.setColor(QPalette::ToolTipText, text_);
    p.setColor(QPalette::Highlight, selection_);
    p.setColor(QPalette::HighlightedText, text_);
    // Rich text labels, help pages and markdown take their link color from the application palette when the
    // text is read, so it is set here before any window is made.
    p.setColor(QPalette::Link, accent_);
    p.setColor(QPalette::LinkVisited, accent_);
    p.setColor(QPalette::Disabled, QPalette::WindowText, disabled_);
    p.setColor(QPalette::Disabled, QPalette::Text, disabled_);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, disabled_);
    // The proxy goes on first, because setting a style resets the palette.
    QApplication::setStyle(new ThemeStyle());
    QApplication::setPalette(p);
    QApplication::setFont(font(TextRole::Body));
    QToolTip::setFont(font(TextRole::Small));
    qApp->setStyleSheet(styleSheet());
    applyMotion();
    FocusRing::install();
}

// Marks a screenshot run and turns the app's effects off for it.
void Theme::setScreenshotMode(bool on)
{
    screenshotMode_ = on;
    if (qApp != nullptr)
        applyMotion();
}

// Menus, lists, combo boxes and tooltips fade or slide only while motion is on.
void Theme::applyMotion() const
{
    const bool on = animationsOn();
    for (const Qt::UIEffect effect : {Qt::UI_AnimateMenu, Qt::UI_FadeMenu, Qt::UI_AnimateCombo, Qt::UI_AnimateTooltip,
                                      Qt::UI_FadeTooltip, Qt::UI_AnimateToolBox})
        QApplication::setEffectEnabled(effect, on);
}

// The colour of a tone.
QColor Theme::tone(Tone tone) const
{
    switch (tone) {
    case Tone::Accent: return accent_;
    case Tone::Working: return signalAmber_;
    case Tone::Success: return success_;
    case Tone::Warning: return warning_;
    case Tone::Danger: return danger_;
    case Tone::Neutral: break;
    }
    return muted_;
}

// The size, weight and spacing of a text role.
const TextStyle& Theme::textStyle(TextRole role) const
{
    return textStyles_[static_cast<size_t>(role)];
}

// Builds the font of a text role: its family with a fallback, size, weight, tracking, capitals and figures.
QFont Theme::font(TextRole role) const
{
    const TextStyle& st = textStyle(role);
    const bool mono = st.family == monoFamily_;
    QFont f(st.family);
    f.setFamilies({st.family, mono ? fallbackMono_ : fallbackUi_});
    f.setPixelSize(st.pixelSize);
    f.setWeight(static_cast<QFont::Weight>(st.weight));
    f.setHintingPreference(QFont::PreferVerticalHinting);
    if (st.trackingEm != 0.0)
        f.setLetterSpacing(QFont::AbsoluteSpacing, st.trackingEm * st.pixelSize);
    if (st.upperCase)
        f.setCapitalization(QFont::AllUppercase);
    if (st.tabularNumbers)
        f.setFeature(QFont::Tag("tnum"), 1);
    if (mono) {
        f.setFeature(QFont::Tag("liga"), 0);
        f.setFeature(QFont::Tag("calt"), 0);
    }
    return f;
}

// Sets the font of a text role on a widget and names the role for the style sheet, which gives Caption and
// Small their muted colour. A label keeps one line of height even while its text is empty, so nothing below it
// moves when the text comes.
void Theme::setText(QWidget* widget, TextRole role) const
{
    if (!widget)
        return;
    widget->setFont(font(role));
    if (qobject_cast<QLabel*>(widget) != nullptr) {
        const int line = textStyle(role).lineHeight;
        if (widget->maximumHeight() >= line && widget->minimumHeight() < line)
            widget->setMinimumHeight(line);
    }
    widget->setProperty("plynthText", textRoleName(role));
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

// The fill of a surface step.
QColor Theme::surface(Elevation level) const
{
    switch (level) {
    case Elevation::Ground: return ground_;
    case Elevation::Canvas: return canvas_;
    case Elevation::Panel: return panel_;
    case Elevation::Raised: return raised_;
    case Elevation::Overlay: return overlay_;
    case Elevation::Dialog: return overlay_;
    case Elevation::Sheet: return sheet_;
    }
    return ground_;
}

// The shadow under a surface step. Steps that do not float have none.
Shadow Theme::shadow(Elevation level) const
{
    switch (level) {
    case Elevation::Overlay: return shadows_[0];
    case Elevation::Dialog: return shadows_[1];
    case Elevation::Sheet: return shadows_[2];
    default: break;
    }
    return Shadow{};
}

// Puts the shadow of a floating step under a widget, or takes it away for a step without one.
void Theme::applyShadow(QWidget* widget, Elevation level) const
{
    if (!widget)
        return;
    const Shadow sh = shadow(level);
    if (sh.blur <= 0) {
        widget->setGraphicsEffect(nullptr);
        return;
    }
    auto* effect = new QGraphicsDropShadowEffect(widget);
    effect->setOffset(0, sh.offsetY);
    effect->setBlurRadius(sh.blur);
    effect->setColor(sh.color);
    widget->setGraphicsEffect(effect);
}

// Asks Windows whether window animations are on; a screenshot always runs without motion.
bool Theme::animationsOn() const
{
    if (screenshotMode_)
        return false;
    BOOL on = TRUE;
    if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0))
        return true;
    return on != FALSE;
}

// Gives a widget a style role and has the style sheet look at it again.
void Theme::setRole(QWidget* widget, Role role)
{
    if (!widget)
        return;
    widget->setProperty("plynthRole", roleName(role));
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

// Gives a widget a tone and has the style sheet look at it again.
void Theme::setTone(QWidget* widget, Tone tone)
{
    if (!widget)
        return;
    widget->setProperty("plynthTone", toneName(tone));
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

// The name of a style role in the style sheet.
QString Theme::roleName(Role role)
{
    switch (role) {
    case Role::Primary: return QStringLiteral("primary");
    case Role::Secondary: return QStringLiteral("secondary");
    case Role::Ghost: return QStringLiteral("ghost");
    case Role::Danger: return QStringLiteral("danger");
    case Role::Link: return QStringLiteral("link");
    case Role::IconButton: return QStringLiteral("iconButton");
    case Role::ToolButton: return QStringLiteral("toolButton");
    case Role::Chip: return QStringLiteral("chip");
    case Role::Card: return QStringLiteral("card");
    case Role::SectionHeader: return QStringLiteral("sectionHeader");
    case Role::SegmentTab: return QStringLiteral("segmentTab");
    case Role::PillTab: return QStringLiteral("pillTab");
    case Role::FieldUnit: return QStringLiteral("fieldUnit");
    case Role::Hint: return QStringLiteral("hint");
    case Role::Toolbar: return QStringLiteral("toolbar");
    case Role::Divider: return QStringLiteral("divider");
    case Role::Floating: return QStringLiteral("floating");
    case Role::ColumnList: return QStringLiteral("columnList");
    case Role::PillTabBelow: return QStringLiteral("pillTabBelow");
    }
    return QString();
}

// The name of a tone in the style sheet.
QString Theme::toneName(Tone tone)
{
    switch (tone) {
    case Tone::Neutral: return QStringLiteral("neutral");
    case Tone::Accent: return QStringLiteral("accent");
    case Tone::Working: return QStringLiteral("working");
    case Tone::Success: return QStringLiteral("success");
    case Tone::Warning: return QStringLiteral("warning");
    case Tone::Danger: return QStringLiteral("danger");
    }
    return QString();
}

// The name of a text role in the style sheet.
QString Theme::textRoleName(TextRole role)
{
    switch (role) {
    case TextRole::Display: return QStringLiteral("display");
    case TextRole::Title: return QStringLiteral("title");
    case TextRole::Heading: return QStringLiteral("heading");
    case TextRole::Body: return QStringLiteral("body");
    case TextRole::Label: return QStringLiteral("label");
    case TextRole::Small: return QStringLiteral("small");
    case TextRole::Caption: return QStringLiteral("caption");
    case TextRole::Mono: return QStringLiteral("mono");
    case TextRole::MonoStrong: return QStringLiteral("monoStrong");
    }
    return QString();
}

}
