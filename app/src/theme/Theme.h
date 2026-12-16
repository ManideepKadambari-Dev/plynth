#pragma once

#include <QColor>
#include <QEasingCurve>
#include <array>
#include <QFont>
#include <QString>

class QStyle;
class QWidget;

namespace plynth::app {

// The text roles of the type scale. Each has a font, size, weight, line height and letter spacing.
enum class TextRole { Display, Title, Heading, Body, Label, Small, Caption, Mono, MonoStrong };
struct TextStyle {
    QString family;
    int pixelSize = 13;
    int weight = 400;
    int lineHeight = 20;
    double trackingEm = 0.0;
    bool upperCase = false;
    bool tabularNumbers = false;
};
// The surface steps, from the page up to dialogs. Each has a fill and, for floating ones, a shadow.
enum class Elevation { Ground, Canvas, Panel, Raised, Overlay, Dialog, Sheet };
struct Shadow {
    int offsetY = 0;
    int blur = 0;
    QColor color;
};
// What a coloured mark or chip means.
enum class Tone { Neutral, Accent, Working, Success, Warning, Danger };
// The style a widget asks for. Theme::styleSheet() has one rule set for each, with hover, pressed, focus,
// checked and disabled states, so widgets never write their own style sheet.
enum class Role {
    Primary, Secondary, Ghost, Danger, Link, IconButton, ToolButton,
    Chip, Card, SectionHeader, SegmentTab, PillTab, FieldUnit, Hint, Toolbar, Divider,
    // A group of controls floating over a view, such as the 3D preview's camera buttons, on the Overlay step.
    Floating,
    // A list that shows the surface behind it, with a hairline at its right, such as one column of a picker.
    ColumnList,
    // A floor tab for a floor below ground: a pill tab with a dashed border.
    PillTabBelow
};

// Every color, font and spacing value the UI uses, read from one JSON file.
class Theme {
public:
    // The style for inputs (spin boxes, combo boxes, check boxes). It draws from the palette, so they follow the theme.
    QStyle* controlStyle() const;

    static Theme& instance();

    bool load(const QString& resourcePath);
    void loadBundledFonts();

    QColor ground() const { return ground_; }
    QColor canvas() const { return canvas_; }
    QColor panel() const { return panel_; }
    QColor raised() const { return raised_; }
    QColor overlay() const { return overlay_; }
    QColor hover() const { return hover_; }
    // The hairline between regions. Decoration only; field borders use line().
    QColor divider() const { return divider_; }
    // The border of fields, check boxes and outline buttons.
    QColor line() const { return line_; }
    QColor text() const { return text_; }
    QColor muted() const { return muted_; }
    QColor disabled() const { return disabled_; }
    QColor action() const { return action_; }
    QColor onAction() const { return onAction_; }
    QColor secondary() const { return secondary_; }
    QColor onSecondary() const { return onSecondary_; }
    QColor accent() const { return accent_; }
    QColor onAccent() const { return onAccent_; }
    QColor focus() const { return focus_; }
    QColor selection() const { return selection_; }
    QColor success() const { return success_; }
    QColor warning() const { return warning_; }
    QColor danger() const { return danger_; }
    QColor info() const { return info_; }
    QColor signalBlue() const { return signalBlue_; }
    QColor signalAmber() const { return signalAmber_; }
    QColor sheet() const { return sheet_; }
    QColor sheetInk() const { return sheetInk_; }
    QColor planLine() const { return planLine_; }
    QColor planRoom() const { return planRoom_; }
    QColor planSelection() const { return planSelection_; }
    QColor viewport3d() const { return viewport3d_; }
    // The colour of a tone: neutral is muted text, working is signal amber.
    QColor tone(Tone tone) const;

    const TextStyle& textStyle(TextRole role) const;
    QFont font(TextRole role) const;
    // Sets the font and the text colour role on a label or button, so it follows the type scale.
    void setText(QWidget* widget, TextRole role) const;
    QColor surface(Elevation level) const;
    Shadow shadow(Elevation level) const;
    // Puts the shadow of a floating level under a widget (menus, pills, the plan sheet).
    void applyShadow(QWidget* widget, Elevation level) const;

    QFont uiFont(int pixelSize = 0, int weight = QFont::Normal) const;
    QFont monoFont(int pixelSize = 0) const;
    // Older size names, kept until every caller uses a text role: Small and Body.
    int sizeSmall() const { return textStyle(TextRole::Small).pixelSize; }
    int sizeNormal() const { return textStyle(TextRole::Body).pixelSize; }

    int gapTight() const { return gapTight_; }
    int gap() const { return gap_; }
    int gapWide() const { return gapWide_; }
    int pagePadding() const { return pagePadding_; }
    int pageMargin() const { return pageMargin_; }
    int panelPadding() const { return panelPadding_; }
    int controlHeight() const { return controlHeight_; }
    int rowHeight() const { return rowHeight_; }
    int labelColumn() const { return labelColumn_; }
    int iconSize() const { return iconSize_; }
    int iconSizeSmall() const { return iconSizeSmall_; }
    double iconStroke() const { return iconStroke_; }
    int focusRing() const { return focusRing_; }
    int radiusControl() const { return radiusControl_; }
    int radiusCard() const { return radiusCard_; }
    int radiusDialog() const { return radiusDialog_; }
    int radiusPill() const { return radiusPill_; }
    int topBarHeight() const { return topBarHeight_; }
    int statusBarHeight() const { return statusBarHeight_; }
    int floorTabsHeight() const { return floorTabsHeight_; }
    int railWidth() const { return railWidth_; }
    int railOpenWidth() const { return railOpenWidth_; }
    int inspectorWidth() const { return inspectorWidth_; }
    int inspectorMinWidth() const { return inspectorMinWidth_; }
    int inspectorMaxWidth() const { return inspectorMaxWidth_; }
    int inspectorGrip() const { return inspectorGrip_; }
    // The inspector width on screens wider than wideScreenWidth(), the width of the side tab strip, the mouse
    // pixels that change a number field by one step while dragging, and the interface scale in percent.
    int inspectorWideWidth() const { return inspectorWideWidth_; }
    // The width the side panel takes while its Terminal tab is open, about 80 columns.
    int inspectorTerminalWidth() const { return inspectorTerminalWidth_; }
    int wideScreenWidth() const { return wideScreenWidth_; }
    int sideTabWidth() const { return sideTabWidth_; }
    int dragPixelsPerStep() const { return dragPixelsPerStep_; }
    int interfaceScale() const { return interfaceScale_; }
    // Sets the scale in percent. It only records the value, the size of everything changes at the next start.
    void setInterfaceScale(int percent) { interfaceScale_ = percent; }
    // The pointer shape over a number field that can be dragged.
    Qt::CursorShape numberDragCursor() const { return Qt::SizeHorCursor; }
    int bottomPanelHeight() const { return bottomPanelHeight_; }
    int bottomPanelMinHeight() const { return bottomPanelMinHeight_; }
    int dialogWidth() const { return dialogWidth_; }
    int dialogWideWidth() const { return dialogWideWidth_; }
    int cardMinWidth() const { return cardMinWidth_; }

    int hoverMs() const { return hoverMs_; }
    int pressMs() const { return pressMs_; }
    int panelMs() const { return panelMs_; }
    int pageMs() const { return pageMs_; }
    int railDelayMs() const { return railDelayMs_; }
    int tooltipDelayMs() const { return tooltipDelayMs_; }
    QEasingCurve easing() const { return easing_; }
    // False when Windows has animations turned off or the app is taking a screenshot; then every change is instant.
    bool animationsOn() const;
    // Marks a screenshot run, which turns every motion off, and applies that to the whole app.
    void setScreenshotMode(bool on);
    // Turns the app's own menu, list and tooltip effects on or off to match animationsOn().
    void applyMotion() const;
    // True while the app takes a screenshot: clocks and moving bars hold still so pictures match every run.
    bool screenshotMode() const { return screenshotMode_; }

    // Gives a widget a style role and a tone (dynamic properties plynthRole and plynthTone) and repolishes it.
    static void setRole(QWidget* widget, Role role);
    static void setTone(QWidget* widget, Tone tone);
    // The names the style sheet uses for a role, a tone and a text role.
    static QString roleName(Role role);
    static QString toneName(Tone tone);
    static QString textRoleName(TextRole role);

    int unit() const { return unit_; }
    int titleBarHeight() const { return titleBarHeight_; }
    int titleButtonWidth() const { return titleButtonWidth_; }
    int resizeBorder() const { return resizeBorder_; }
    // The corner of controls; the same as radiusControl().
    int radius() const { return radiusControl_; }
    int logoSize() const { return logoSize_; }
    int sheetPadding() const { return sheetPadding_; }
    int pointDot() const { return pointDot_; }
    int overlayAlpha() const { return overlayAlpha_; }
    int readOnlyDim() const { return readOnlyDim_; }
    int terminalSelectionAlpha() const { return terminalSelectionAlpha_; }
    int roomFillAlpha() const { return roomFillAlpha_; }
    int proposalFillAlpha() const { return proposalFillAlpha_; }
    int proposalLineAlpha() const { return proposalLineAlpha_; }
    int proposalDash() const { return proposalDash_; }
    int assetsWidth() const { return assetsWidth_; }
    int toolWindowWidth() const { return toolWindowWidth_; }
    int toolWindowHeight() const { return toolWindowHeight_; }
    // The smallest size of the main window. Content that does not fit elides, wraps or scrolls.
    int windowMinWidth() const { return windowMinWidth_; }
    int windowMinHeight() const { return windowMinHeight_; }
    int toolWindowNarrowWidth() const { return toolWindowNarrowWidth_; }
    int toolWindowColumnWidth() const { return toolWindowColumnWidth_; }
    int detailsMinWidth() const { return detailsMinWidth_; }
    int detailsMaxWidth() const { return detailsMaxWidth_; }
    int thumbnailTile() const { return thumbnailTile_; }
    int thumbnailLarge() const { return thumbnailLarge_; }
    int setupRowGap() const { return setupRowGap_; }
    int dialogMargin() const { return dialogMargin_; }
    int sectionGap() const { return sectionGap_; }
    int snapRadius() const { return snapRadius_; }
    int wallViewMinHeight() const { return wallViewMinHeight_; }
    int wallViewMargin() const { return wallViewMargin_; }
    int handleSize() const { return handleSize_; }
    int bendHandle() const { return bendHandle_; }
    // A drawn railing on the plan: the width of its line, the side of a post mark and, for glass, the gap between
    // the two thin lines of its panels, in canvas pixels.
    int railingLine() const { return railingLine_; }
    int railingPost() const { return railingPost_; }
    int railingGlassGap() const { return railingGlassGap_; }
    // Site elements on the plan: the width of a fence line, of a boundary wall and of a gate's leaf and arc, in
    // canvas pixels, and how strongly paths and other site surfaces are filled.
    int siteLine() const { return siteLine_; }
    int siteWallLine() const { return siteWallLine_; }
    int gateLine() const { return gateLine_; }
    int siteFillAlpha() const { return siteFillAlpha_; }
    int pickerColumnWidth() const { return pickerColumnWidth_; }
    int pickerRowHeight() const { return pickerRowHeight_; }
    int materialSwatch() const { return materialSwatch_; }
    int materialGridThumb() const { return materialGridThumb_; }
    int previewWidth() const { return previewWidth_; }
    int rotationHandle() const { return rotationHandle_; }
    int itemLabelMinPixels() const { return itemLabelMinPixels_; }
    int itemFillAlpha() const { return itemFillAlpha_; }
    int problemMarker() const { return problemMarker_; }
    int lightMarker() const { return lightMarker_; }
    // A light strip on the plan: the width of its bright line and of the glow round it, in canvas pixels.
    int stripLine() const { return stripLine_; }
    int stripGlow() const { return stripGlow_; }
    int deckBoardStep() const { return deckBoardStep_; }
    int qualityMark() const { return qualityMark_; }
    double markStroke() const { return markStroke_; }
    int previewButton() const { return previewButton_; }
    int helpListWidth() const { return helpListWidth_; }
    int scrollBarWidth() const { return scrollBarWidth_; }
    double overlay3dOpacity() const { return overlay3dOpacity_; }
    double floorBelowOpacity() const { return floorBelowOpacity_; }
    double roofAreaOpacity() const { return roofAreaOpacity_; }
    double stripGlowOpacity() const { return stripGlowOpacity_; }
    double deckAreaOpacity() const { return deckAreaOpacity_; }
    double keyLightBrightness() const { return keyLightBrightness_; }
    double probeExposure() const { return probeExposure_; }
    int aoStrength() const { return aoStrength_; }
    QColor lightColor() const { return lightColor_; }
    QColor skyTopColor() const { return skyTop_; }
    QColor skyHorizonColor() const { return skyHorizon_; }
    QColor groundHorizonColor() const { return groundHorizon_; }
    QColor groundBottomColor() const { return groundBottom_; }
    QColor terminalAnsi(int index) const { return ansi_[static_cast<size_t>(index)]; }
    QString monoFamily() const { return monoFamily_; }
    // The fill of a checked control under the mouse, one step lighter than selection().
    QColor selectionHover() const { return selection_.lighter(118); }
    // How strongly the wall view shades the parts of a face outside its free span, how dark its cladding hatch
    // is, and how solid the backing of its measure labels is (0 to 255).
    int wallShadeAlpha() const { return wallShadeAlpha_; }
    int wallHatchAlpha() const { return wallHatchAlpha_; }
    int labelBackingAlpha() const { return labelBackingAlpha_; }
    // The faint dots on the canvas around the plan sheet, and the gap between them in pixels.
    QColor canvasDot() const { return canvasDot_; }
    int canvasDotStep() const { return canvasDotStep_; }
    // The width of every hairline: dividers, card and list borders.
    int hairline() const { return hairline_; }
    // How long a short confirmation such as "Copied" stays before the text goes back. Not a motion.
    int noticeMs() const { return noticeMs_; }

    QString styleSheet() const;
    // Rich text for a sentence, with every file name and path set in the mono font.
    QString withMonoPaths(const QString& text) const;
    void apply() const;

private:
    Theme();
    QString scrollStyleSheet() const;
    QString roleStyleSheet() const;
    static QString expandRoles(const QString& sheet);
    void resolveTextFamilies();

    QColor ground_, canvas_, panel_, raised_, overlay_, hover_, divider_, line_, text_, muted_, disabled_;
    QColor action_, onAction_, secondary_, onSecondary_, accent_, onAccent_, focus_, selection_;
    QColor success_, warning_, danger_, info_, signalBlue_, signalAmber_;
    QColor sheet_, sheetInk_, planLine_, planRoom_, planSelection_, viewport3d_;
    QString uiFamily_, displayFamily_, monoFamily_;
    QString fallbackUi_, fallbackMono_;
    // Which family each text role asks for in the file: "ui", "display" or "mono".
    std::array<QString, 9> textFamilyKey_;
    std::array<TextStyle, 9> textStyles_;
    std::array<Shadow, 3> shadows_; // Overlay, Dialog, Sheet
    int unit_ = 4, titleBarHeight_ = 40, titleButtonWidth_ = 46;
    int resizeBorder_ = 6, logoSize_ = 20;
    int gapTight_ = 8, gap_ = 12, gapWide_ = 16, pagePadding_ = 32, pageMargin_ = 64, panelPadding_ = 16;
    int controlHeight_ = 28, rowHeight_ = 32, labelColumn_ = 112;
    int iconSize_ = 20, iconSizeSmall_ = 16;
    double iconStroke_ = 1.5;
    int focusRing_ = 2;
    int radiusControl_ = 6, radiusCard_ = 10, radiusDialog_ = 12, radiusPill_ = 14;
    int topBarHeight_ = 48, statusBarHeight_ = 26, floorTabsHeight_ = 38, railWidth_ = 52, railOpenWidth_ = 212;
    int inspectorWidth_ = 340, inspectorMinWidth_ = 280, inspectorMaxWidth_ = 640, inspectorGrip_ = 12;
    int inspectorWideWidth_ = 440, inspectorTerminalWidth_ = 680, wideScreenWidth_ = 2200, sideTabWidth_ = 30, dragPixelsPerStep_ = 4, interfaceScale_ = 100;
    int bottomPanelHeight_ = 268, bottomPanelMinHeight_ = 120;
    int dialogWidth_ = 560, dialogWideWidth_ = 760, cardMinWidth_ = 260;
    int hoverMs_ = 120, pressMs_ = 80, panelMs_ = 180, pageMs_ = 160, railDelayMs_ = 300, tooltipDelayMs_ = 300;
    QEasingCurve easing_{QEasingCurve::OutCubic};
    bool screenshotMode_ = false;
    int sheetPadding_ = 24;
    int pointDot_ = 9;
    int overlayAlpha_ = 150;
    int readOnlyDim_ = 150;
    int terminalSelectionAlpha_ = 80;
    int roomFillAlpha_ = 36;
    int proposalFillAlpha_ = 40;
    int proposalLineAlpha_ = 220;
    int proposalDash_ = 4;
    int assetsWidth_ = 372;
    int toolWindowWidth_ = 1120;
    int toolWindowHeight_ = 760;
    int windowMinWidth_ = 960;
    int windowMinHeight_ = 600;
    int toolWindowNarrowWidth_ = 920;
    int toolWindowColumnWidth_ = 880;
    int detailsMinWidth_ = 360;
    int detailsMaxWidth_ = 480;
    int thumbnailTile_ = 128;
    int thumbnailLarge_ = 256;
    int setupRowGap_ = 12;
    int dialogMargin_ = 20;
    int sectionGap_ = 24;
    int snapRadius_ = 10;
    int wallViewMinHeight_ = 160;
    int wallViewMargin_ = 24;
    int handleSize_ = 8;
    int bendHandle_ = 10;
    int railingLine_ = 2;
    int railingPost_ = 6;
    int railingGlassGap_ = 4;
    int siteLine_ = 2;
    int siteWallLine_ = 6;
    int gateLine_ = 2;
    int siteFillAlpha_ = 46;
    int pickerColumnWidth_ = 220;
    int pickerRowHeight_ = 28;
    int materialSwatch_ = 20;
    int materialGridThumb_ = 96;
    int previewWidth_ = 288;
    int rotationHandle_ = 10;
    int itemLabelMinPixels_ = 48;
    int itemFillAlpha_ = 153;
    int problemMarker_ = 12;
    int lightMarker_ = 14;
    int stripLine_ = 2;
    int stripGlow_ = 8;
    int deckBoardStep_ = 6;
    int qualityMark_ = 14;
    int previewButton_ = 28;
    int helpListWidth_ = 240;
    int scrollBarWidth_ = 6;
    int scrollHandleAlpha_ = 110;
    double overlay3dOpacity_ = 0.85;
    double floorBelowOpacity_ = 0.35;
    double roofAreaOpacity_ = 0.15;
    double stripGlowOpacity_ = 0.35;
    double deckAreaOpacity_ = 0.12;
    double markStroke_ = 1.4;
    double keyLightBrightness_ = 1.0;
    double probeExposure_ = 1.0;
    int aoStrength_ = 35;
    QColor lightColor_ = Qt::white;
    QColor skyTop_ = Qt::lightGray, skyHorizon_ = Qt::lightGray;
    QColor groundHorizon_ = Qt::gray, groundBottom_ = Qt::gray;
    std::array<QColor, 16> ansi_;
    int wallShadeAlpha_ = 48;
    int wallHatchAlpha_ = 90;
    int labelBackingAlpha_ = 230;
    QColor canvasDot_ = Qt::darkGray;
    int canvasDotStep_ = 24;
    int hairline_ = 1;
    int noticeMs_ = 1500;
};

}
