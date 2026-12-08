#pragma once

#include <QColor>
#include <array>
#include <QFont>
#include <QString>

class QStyle;

namespace plynth::app {

// Every color, font and spacing value the UI uses, read from one JSON file.
class Theme {
public:
    // The style for inputs (spin boxes, combo boxes, check boxes). It draws from the palette, so they follow the theme.
    QStyle* controlStyle() const;

    static Theme& instance();

    bool load(const QString& resourcePath);
    void loadBundledFonts();

    QColor ground() const { return ground_; }
    QColor panel() const { return panel_; }
    QColor raised() const { return raised_; }
    QColor line() const { return line_; }
    QColor text() const { return text_; }
    QColor muted() const { return muted_; }
    QColor signalBlue() const { return signalBlue_; }
    QColor signalAmber() const { return signalAmber_; }
    QColor onBlue() const { return onBlue_; }

    QFont uiFont(int pixelSize = 0, int weight = QFont::Normal) const;
    QFont monoFont(int pixelSize = 0) const;
    int sizeSmall() const { return sizeSmall_; }
    int sizeNormal() const { return sizeNormal_; }
    int sizeLarge() const { return sizeLarge_; }

    int unit() const { return unit_; }
    int titleBarHeight() const { return titleBarHeight_; }
    int titleButtonWidth() const { return titleButtonWidth_; }
    int resizeBorder() const { return resizeBorder_; }
    int radius() const { return radius_; }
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
    int toolButton() const { return toolButton_; }
    int toolStripWidth() const { return toolStripWidth_; }
    int propertiesWidth() const { return propertiesWidth_; }
    int assetsWidth() const { return assetsWidth_; }
    int sidePanelWidth() const { return sidePanelWidth_; }
    int sidePanelMinWidth() const { return sidePanelMinWidth_; }
    int sidePanelMaxWidth() const { return sidePanelMaxWidth_; }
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
    int terminalButton() const { return terminalButton_; }
    int terminalPanelWidth() const { return terminalPanelWidth_; }
    int terminalPanelHeight() const { return terminalPanelHeight_; }
    int buildBarHeight() const { return buildBarHeight_; }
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

    QString styleSheet() const;
    // Rich text for a sentence, with every file name and path set in the mono font.
    QString withMonoPaths(const QString& text) const;
    void apply() const;

private:
    Theme();
    QString scrollStyleSheet() const;

    QColor ground_, panel_, raised_, line_, text_, muted_;
    QColor signalBlue_, signalAmber_, onBlue_;
    QString uiFamily_, monoFamily_;
    QString fallbackUi_, fallbackMono_;
    int sizeSmall_ = 11, sizeNormal_ = 13, sizeLarge_ = 16;
    int unit_ = 4, titleBarHeight_ = 36, titleButtonWidth_ = 46;
    int resizeBorder_ = 6, radius_ = 4, logoSize_ = 20;
    int sheetPadding_ = 24;
    int pointDot_ = 9;
    int overlayAlpha_ = 150;
    int readOnlyDim_ = 150;
    int terminalSelectionAlpha_ = 80;
    int roomFillAlpha_ = 36;
    int proposalFillAlpha_ = 40;
    int proposalLineAlpha_ = 220;
    int proposalDash_ = 4;
    int toolButton_ = 32;
    int toolStripWidth_ = 44;
    int propertiesWidth_ = 280;
    int assetsWidth_ = 372;
    int sidePanelWidth_ = 372;
    int sidePanelMinWidth_ = 280;
    int sidePanelMaxWidth_ = 640;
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
    int terminalButton_ = 44;
    int terminalPanelWidth_ = 760;
    int terminalPanelHeight_ = 420;
    int buildBarHeight_ = 40;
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
};

}
