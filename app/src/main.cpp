#include "panels/ExportPanel.h"
#include "theme/NumberDrag.h"
#include "theme/Theme.h"
#include "catalog/LibraryHost.h"
#include "window/MainWindow.h"
#include "window/TopBar.h"
#include "bottom/BottomPanel.h"
#include "inspector/Inspector.h"
#include "rail/ToolRail.h"
#include "window/CrashNotice.h"
#include "setup/SetupCheckDialog.h"
#include "guide/GuideHost.h"
#include "preview/RenderHost.h"
#include "preview/PerfProbe.h"
#include "preview/GraphicsProbe.h"
#include "update/UpdateController.h"
#ifdef _WIN32
#include "links/CheckEditor.h"
#endif

#include <plynth/cli/Cli.h>
#include <plynth/core/CrashReport.h>
#include <plynth/core/Geometry.h>
#include <plynth/core/Settings.h>
#include <plynth/core/Update.h>
#include <plynth/core/Version.h>

#include <QApplication>
#include <QCommandLineParser>
#include <QCursor>
#include <QRect>
#include <QScreen>
#include <QElapsedTimer>
#include <QImage>
#include <QKeyEvent>
#include <QMessageBox>
#include <QPointF>
#include <QPushButton>
#include <QRegularExpression>
#include <QTimer>

#include <algorithm>
#include <memory>
#include <optional>
#include <vector>

#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace {

constexpr int kExitSaved = 0;
constexpr int kExitSaveFailed = 1;
constexpr int kExitBadArguments = 2;
constexpr int kExitImageFailed = 3;
constexpr int kExitTerminalFailed = 4;
constexpr int kExitUpdateInProgress = 5;
constexpr qint64 kDetectionWaitMs = 15000;
constexpr qint64 kSetupWaitMs = 60000;
constexpr qint64 kPreviewWaitMs = 30000;
constexpr qint64 kBuildWaitMs = 1800000;

// Reads "WxH" into a size. Returns false when the text is not two positive numbers.
bool parseSize(const QString& text, QSize& out)
{
    static const QRegularExpression pattern(QStringLiteral("^(\\d+)x(\\d+)$"));
    const QRegularExpressionMatch m = pattern.match(text);
    if (!m.hasMatch())
        return false;
    const int w = m.captured(1).toInt();
    const int h = m.captured(2).toInt();
    if (w < 1 || h < 1)
        return false;
    out = QSize(w, h);
    return true;
}

// Sizes the window to 80 percent of the work area of the screen the pointer is on, never below what its content
// needs or above the work area, and centres it there. Used when no saved place of the window fits a screen.
void placeFirstWindow(QWidget& window)
{
    const QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (screen == nullptr)
        screen = QGuiApplication::primaryScreen();
    if (screen == nullptr)
        return;
    const QRect area = screen->availableGeometry();
    const QSize need = window.minimumSizeHint();
    const QSize size(std::min(area.width(), std::max(area.width() * 4 / 5, need.width())),
                     std::min(area.height(), std::max(area.height() * 4 / 5, need.height())));
    window.resize(size);
    window.move(area.center() - QPoint(size.width() / 2, size.height() / 2));
}

// After the first show, pulls a normal window back inside the work area of the screen it is mostly on, in case the
// system or the content minimum size pushed it out.
void keepWindowOnScreen(QWidget& window)
{
    if (window.isMaximized() || window.isFullScreen())
        return;
    const QScreen* screen = window.screen() != nullptr ? window.screen() : QGuiApplication::primaryScreen();
    if (screen == nullptr)
        return;
    const QRect area = screen->availableGeometry();
    QRect frame = window.frameGeometry();
    if (area.contains(frame))
        return;
    frame.setWidth(std::min(frame.width(), area.width()));
    frame.setHeight(std::min(frame.height(), area.height()));
    frame.moveLeft(std::clamp(frame.left(), area.left(), area.right() - frame.width() + 1));
    frame.moveTop(std::clamp(frame.top(), area.top(), area.bottom() - frame.height() + 1));
    window.setGeometry(frame);
}

// Reads "x1,y1,x2,y2,..." in metres into points. Returns false when the numbers do not come in pairs.
bool parsePoints(const QString& text, std::vector<plynth::Vec2>& out)
{
    out.clear();
    const QStringList parts = text.split(QLatin1Char(','), Qt::SkipEmptyParts);
    if (parts.size() % 2 != 0)
        return false;
    for (qsizetype i = 0; i + 1 < parts.size(); i += 2) {
        bool okX = false;
        bool okY = false;
        const double x = parts[i].trimmed().toDouble(&okX);
        const double y = parts[i + 1].trimmed().toDouble(&okY);
        if (!okX || !okY)
            return false;
        out.push_back(plynth::Vec2{x, y});
    }
    return true;
}

// The interface scale in percent that --interface-scale asks for, or 0 when the flag is not given or its value is not
// a number. Read from the raw arguments because Qt's scale factor must be set before the application is made.
int interfaceScaleFromArguments(int argc, char* argv[])
{
    constexpr std::string_view flag = "--interface-scale";
    for (int i = 1; i < argc; ++i) {
        std::string_view arg = argv[i];
        std::string_view value;
        if (arg == flag && i + 1 < argc)
            value = argv[i + 1];
        else if (arg.size() > flag.size() + 1 && arg.substr(0, flag.size()) == flag && arg[flag.size()] == '=')
            value = arg.substr(flag.size() + 1);
        else
            continue;
        int percent = 0;
        for (char c : value) {
            if (c < '0' || c > '9')
                return 0;
            percent = percent * 10 + (c - '0');
            if (percent > 1000)
                return 0;
        }
        return percent;
    }
    return 0;
}

// Sets Qt's scale factor from the saved interface scale, or from --interface-scale when it is given, so every size in
// the app grows together (issue 310). A QT_SCALE_FACTOR already in the environment is kept unless the flag is used.
// Returns the percent that applies.
int applyInterfaceScale(int argc, char* argv[])
{
    int percent = interfaceScaleFromArguments(argc, argv);
    if (percent <= 0) {
        if (qEnvironmentVariableIsSet("QT_SCALE_FACTOR"))
            return 100;
        const plynth::SettingsLoad saved = plynth::loadSettings();
        percent = saved.status.ok() ? saved.settings.interfaceScale : 100;
    }
    if (percent < 100 || percent > 300)
        percent = 100;
    if (percent != 100)
        qputenv("QT_SCALE_FACTOR", QByteArray::number(percent / 100.0, 'f', 2));
    return percent;
}

// Saves a picture of the window at its own size. When a size was asked for and the window has another size, it
// says so and fails instead of scaling, so a check never looks at a squeezed picture (issue 196).
bool saveScreenshot(plynth::app::MainWindow& window, const QString& file, const QSize& size)
{
    QImage image = window.grabPicture();
    // Sizes are compared in logical pixels, so a run with QT_SCALE_FACTOR saves the asked size times the factor.
    const QSize logical = image.deviceIndependentSize().toSize();
    if (size.isValid() && logical != size) {
        std::fprintf(stderr, "The window is %d x %d, not the %d x %d asked for.\n", logical.width(), logical.height(),
                     size.width(), size.height());
        return false;
    }
    image.setDevicePixelRatio(1.0);
    return image.save(file, "PNG");
}

// Writes the one JSON answer of a command that cannot run while setup runs, in the form the command line uses,
// to the redirected output or the console that started it.
void answerRefusedCommand(const char* command, const plynth::Status& status)
{
    plynth::Json error = plynth::Json::object();
    error["code"] = std::string(plynth::errorCodeName(status.code));
    error["message"] = status.message;
    plynth::Json answer = plynth::Json::object();
    answer["ok"] = false;
    answer["command"] = std::string(command);
    answer["error"] = std::move(error);
    const std::string text = answer.dump(-1, ' ', false, plynth::Json::error_handler_t::replace) + "\n";
#ifdef _WIN32
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    bool owns = false;
    if (out == nullptr || out == INVALID_HANDLE_VALUE || GetFileType(out) == FILE_TYPE_UNKNOWN) {
        if (!AttachConsole(ATTACH_PARENT_PROCESS))
            return;
        out = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE | FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0,
                          nullptr);
        if (out == INVALID_HANDLE_VALUE)
            return;
        SetConsoleOutputCP(CP_UTF8);
        owns = true;
    }
    std::size_t done = 0;
    while (done < text.size()) {
        DWORD written = 0;
        if (!WriteFile(out, text.data() + done, static_cast<DWORD>(text.size() - done), &written, nullptr) ||
            written == 0)
            break;
        done += written;
    }
    if (owns)
        CloseHandle(out);
#else
    std::fputs(text.c_str(), stdout);
#endif
}

// Tells the user who started the window that Plynth is being installed, and offers nothing else.
void showUpdateInProgress(const plynth::Status& status)
{
    QMessageBox box;
    box.setIcon(QMessageBox::NoIcon);
    box.setTextFormat(Qt::PlainText);
    box.setWindowTitle(QObject::tr("Plynth is being updated"));
    box.setText(QString::fromUtf8(status.message.data(), static_cast<qsizetype>(status.message.size())) +
                QStringLiteral("\n\n") + QObject::tr("Start Plynth again when the installer has finished."));
    box.setStandardButtons(QMessageBox::Ok);
    box.button(QMessageBox::Ok)->setToolTip(QObject::tr("Close this message"));
    box.exec();
}

}

#ifdef _WIN32
// Ask laptop drivers (NVIDIA Optimus, AMD PowerXpress) for the fast graphics card.
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

// Parses the options, opens the window and optionally saves a screenshot.
int main(int argc, char* argv[])
{
    const bool command = argc > 1 && plynth::cli::isCommandWord(argv[1]);
    plynth::installCrashHandler(command ? "cli" : "app", plynth::version());
    if (command) {
        plynth::keepCrashLogLine(std::string("command: ") + argv[1]);
        // A packaged program marks itself running, and refuses to run while its installer replaces it.
        const plynth::Status packaged = plynth::beginPackagedRun();
        if (!packaged.ok()) {
            answerRefusedCommand(argv[1], packaged);
            return plynth::cli::kExitFailed;
        }
        // Only render gets the 3D view, so no other command starts Qt.
        plynth::cli::CliHost host;
        if (std::string_view(argv[1]) == "render")
            host.render = plynth::app::renderShot;
        return plynth::cli::runFromProcess(argc, argv, host);
    }

    plynth::app::keepLogForCrashes();
    plynth::app::chooseGraphicsAdapter();
    plynth::keepCrashLogLine("graphics card: " + plynth::app::chosenAdapterName());
    // Fractional scales such as 125 percent are used as they are, so text and hairlines stay sharp.
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    const int interfaceScale = applyInterfaceScale(argc, argv);
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Plynth"));
    QApplication::setApplicationVersion(QString::fromUtf8(plynth::version().data(), static_cast<qsizetype>(plynth::version().size())));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Plynth"));
    parser.addPositionalArgument(QStringLiteral("project"),
                                 QStringLiteral("Project folder to open (optional)."));
    QCommandLineOption screenshotOption(QStringLiteral("screenshot"),
                                        QStringLiteral("Save a picture of the window and exit."),
                                        QStringLiteral("file"));
    QCommandLineOption sizeOption(QStringLiteral("size"),
                                  QStringLiteral("Window size in pixels, for example 1280x720."),
                                  QStringLiteral("WxH"));
    QCommandLineOption interfaceScaleOption(QStringLiteral("interface-scale"),
                                            QStringLiteral("Interface scale in percent for this run, for example 125. For checks only."),
                                            QStringLiteral("percent"));
    QCommandLineOption imageOption(QStringLiteral("image"),
                                   QStringLiteral("Plan image to open."),
                                   QStringLiteral("file"));
    QCommandLineOption terminalOption(QStringLiteral("terminal"),
                                      QStringLiteral("Open the terminal and type this text. For checks only."),
                                      QStringLiteral("text"));
    QCommandLineOption toolOption(QStringLiteral("tool"),
                                  QStringLiteral("Activate a tool: select, scale, wall, opening, room, stair, light, light-strip, canopy, deck, railing, slat-screen, shell, dormer, site, furniture or detect. For checks only."),
                                  QStringLiteral("name"));
    QCommandLineOption wallCheckOption(QStringLiteral("wall-check"),
                                       QStringLiteral("With --screenshot, drive the plan with the mouse: guides:x1,y1,x2,y2, join:point,x,y "
                                                      "or split:x,y, in metres. Writes <file>.txt and <file>-middle.png. For checks only."),
                                       QStringLiteral("spec"));
    QCommandLineOption selectOption(QStringLiteral("select"),
                                    QStringLiteral("Select the point, wall, opening, room, item, stair, light, light strip, canopy, deck, railing, shell, dormer or site element with this id, ground, or first-wall. For checks only."),
                                    QStringLiteral("id"));
    QCommandLineOption floorOption(QStringLiteral("floor"),
                                   QStringLiteral("Show the floor with this id, such as f2. For checks only."), QStringLiteral("id"));
    QCommandLineOption wallSideOption(QStringLiteral("wall-side"),
                                      QStringLiteral("Side of the wall the wall view is seen from: left or right. For checks only."),
                                      QStringLiteral("side"));
    QCommandLineOption catalogOption(QStringLiteral("catalog"),
                                     QStringLiteral("Open the Assets window. For checks only."));
    QCommandLineOption selectAssetOption(QStringLiteral("select-asset"),
                                         QStringLiteral("Select the asset with this id in the Assets window. For checks only."),
                                         QStringLiteral("id"));
    QCommandLineOption assetCategoriesOption(QStringLiteral("asset-categories"),
                                             QStringLiteral("With --select-asset, scroll the details to the categories. For checks only."));
    QCommandLineOption materialsTabOption(QStringLiteral("materials-tab"),
                                          QStringLiteral("Open the Materials window. For checks only."));
    QCommandLineOption selectMaterialOption(QStringLiteral("select-material"),
                                            QStringLiteral("Select the material with this id in the Materials window. For checks only."),
                                            QStringLiteral("id"));
    QCommandLineOption materialPickerOption(QStringLiteral("material-picker"),
                                            QStringLiteral("Open the material picker for a target such as w3.outside, r2.floor or default.floor. For checks only."),
                                            QStringLiteral("target"));
    QCommandLineOption hoverMaterialOption(QStringLiteral("hover-material"),
                                           QStringLiteral("With --material-picker, hover the material with this id. For checks only."),
                                           QStringLiteral("id"));
    QCommandLineOption pickMaterialOption(QStringLiteral("pick-material"),
                                          QStringLiteral("With --material-picker, choose the material with this id as a click would. For checks only."),
                                          QStringLiteral("id"));
    QCommandLineOption setupOption(QStringLiteral("setup"), QStringLiteral("Open the setup check. For checks only."));
    QCommandLineOption setupItemOption(QStringLiteral("setup-item"),
                                       QStringLiteral("Open the setup check scrolled to the item with this title. For checks only."),
                                       QStringLiteral("title"));
    QCommandLineOption importOption(QStringLiteral("import"),
                                    QStringLiteral("Queue an import of this file or folder. For checks only."),
                                    QStringLiteral("file"));
    QCommandLineOption importMaterialsOption(QStringLiteral("import-materials"),
                                             QStringLiteral("Open the Import materials window. For checks only."));
    QCommandLineOption materialSourceOption(QStringLiteral("material-source"),
                                            QStringLiteral("With --import-materials, add this file or folder to the list. For checks only."),
                                            QStringLiteral("path"));
    QCommandLineOption addAssetMaterialOption(QStringLiteral("add-asset-material"),
                                              QStringLiteral("Add a material of an asset to the materials catalog, as asset/material, as the button does. For checks only."),
                                              QStringLiteral("asset/material"));
    QCommandLineOption addSamplesOption(QStringLiteral("add-sample-materials"),
                                        QStringLiteral("Import the sample materials as the button does. For checks only."));
    QCommandLineOption furnitureAtOption(QStringLiteral("furniture-at"),
                                         QStringLiteral("Open the furniture picker at x,y in metres on the plan. For checks only."),
                                         QStringLiteral("x,y"));
    QCommandLineOption hoverAssetOption(QStringLiteral("hover-asset"),
                                        QStringLiteral("With --furniture-at, hover the asset with this id. For checks only."),
                                        QStringLiteral("id"));
    QCommandLineOption viewOption(QStringLiteral("view"),
                                  QStringLiteral("Show the plan or the 3D page: plan or 3d. For checks only."),
                                  QStringLiteral("name"));
    QCommandLineOption cameraOption(QStringLiteral("camera"),
                                    QStringLiteral("Camera of the 3D page: three-quarter or top. For checks only."),
                                    QStringLiteral("name"));
    QCommandLineOption zoomOption(QStringLiteral("zoom"),
                                  QStringLiteral("Zoom of the plan: fit or actual (100 percent). For checks only."),
                                  QStringLiteral("mode"));
    QCommandLineOption overlayOption(QStringLiteral("overlay-3d"),
                                     QStringLiteral("Show the 3D overlay on the plan. For checks only."));
    QCommandLineOption buildOption(QStringLiteral("build"),
                                   QStringLiteral("Build the project after opening it and wait for the end. For checks only."));
    QCommandLineOption swapBuildOption(QStringLiteral("swap-build"),
                                       QStringLiteral("After the 3D page has drawn the building, copy this build folder over "
                                                      "the project's build and load it as after a build. For checks only."),
                                       QStringLiteral("folder"));
    parser.addOption(swapBuildOption);
    QCommandLineOption flyCheckOption(QStringLiteral("fly-check"),
                                      QStringLiteral("After the 3D page has drawn the building, fly with the right button: "
                                                     "look, move or frame. For checks only."),
                                      QStringLiteral("mode"));
    parser.addOption(flyCheckOption);
    QCommandLineOption buildTabOption(QStringLiteral("build-tab"), QStringLiteral("Open the bottom panel on Problems. For checks only."));
    QCommandLineOption checkBuildOption(QStringLiteral("check-build"),
                                        QStringLiteral("Run Build > Check build after opening the project and show what it found "
                                                       "in the Problems tab. For checks only."));
    QCommandLineOption touchBuildOption(QStringLiteral("touch-build"),
                                        QStringLiteral("Give build/building.glb the time of now, as a new build would, so the last "
                                                       "export dates from an older build. Only the file time changes. For checks only."));
    QCommandLineOption variationPreviewOption(QStringLiteral("variation-preview"),
                                              QStringLiteral("Preview the project's seed in the Variation group of the inspector. For checks only."));
    parser.addOption(checkBuildOption);
    parser.addOption(touchBuildOption);
    parser.addOption(variationPreviewOption);
    QCommandLineOption alignImageOption(QStringLiteral("align-image"),
                                        QStringLiteral("Turn on image alignment of the shown floor. For checks only."));
    QCommandLineOption roofSectionsOption(QStringLiteral("roof-sections"),
                                          QStringLiteral("Show the roof sections of the shown floor on the plan. For checks only."));
    QCommandLineOption selectRoofOption(QStringLiteral("select-roof"),
                                        QStringLiteral("Select the roof section <floor>:<index>, such as f2:0, on its floor. For checks only."),
                                        QStringLiteral("id"));
    QCommandLineOption roofTypeOption(QStringLiteral("roof-type"),
                                      QStringLiteral("Pick this roof type, such as saltbox, for the roof section that --select-roof selects, "
                                                     "as the Type box would. For checks only."),
                                      QStringLiteral("id"));
    QCommandLineOption noRoofsOption(QStringLiteral("no-roofs"),
                                     QStringLiteral("Hide the roofs in the 3D view. For checks only."));
    QCommandLineOption cutAtFloorOption(QStringLiteral("cut-at-floor"),
                                        QStringLiteral("Cut the 3D view at the shown floor. For checks only."));
    QCommandLineOption exportOption(QStringLiteral("export"),
                                    QStringLiteral("Export the last build after opening the project and wait for the end. For checks only."));
    QCommandLineOption exportCheckOption(QStringLiteral("export-check"),
                                         QStringLiteral("Run the export quality checks after opening the project and wait for the end. For checks only."));
    QCommandLineOption exportTabOption(QStringLiteral("export-tab"), QStringLiteral("Show the Export page. For checks only."));
    QCommandLineOption packDialogOption(QStringLiteral("pack-dialog"),
                                        QStringLiteral("Show the pack or the unpack dialog, the clean library cache question or the missing images question: "
                                                       "pack, unpack, clean-cache or missing-images. For checks only."),
                                        QStringLiteral("kind"));
    parser.addOption(packDialogOption);
    QCommandLineOption integrationsTabOption(QStringLiteral("integrations-tab"),
                                             QStringLiteral("Open the Sources window. For checks only."));
    QCommandLineOption blenderKitAddressOption(QStringLiteral("blenderkit-address"),
                                               QStringLiteral("Fill the BlenderKit address field of the Sources window. For checks only."),
                                               QStringLiteral("text"));
    QCommandLineOption fabImportOption(QStringLiteral("fab-import"),
                                       QStringLiteral("Open the Fab import dialog for this model zip. For checks only."),
                                       QStringLiteral("zip"));
    QCommandLineOption turnCheckOption(QStringLiteral("turn-check"),
                                       QStringLiteral("dialog:<asset> opens Front and top, run:<asset>:<x>,<y>,<z> turns it and shows the "
                                                      "Update sizes question. For checks only."),
                                       QStringLiteral("spec"));
    QCommandLineOption lighterCheckOption(QStringLiteral("lighter-check"),
                                          QStringLiteral("Open the Lighter copy window for this asset, or <asset>:wireframe to show the edges. :close looks at both models from near by. For checks only."),
                                          QStringLiteral("asset"));
    QCommandLineOption integrationFileOption(QStringLiteral("integration-file"),
                                             QStringLiteral("Followed by an integration id and a file: does what its import button does with that file. For checks only."),
                                             QStringLiteral("id"));
    QCommandLineOption exportGroupsExpandedOption(QStringLiteral("export-groups-expanded"),
                                                  QStringLiteral("Open every group on the Export page. For checks only."));
    QCommandLineOption lightToolOption(QStringLiteral("light-tool"), QStringLiteral("Activate the Light tool. For checks only."));
    QCommandLineOption addLightOption(QStringLiteral("add-light"),
                                      QStringLiteral("Place a light at x,y in metres on the shown floor, with an optional kind "
                                                     "(ceiling, wall or standing), and select it. Repeat for several. For checks only."),
                                      QStringLiteral("x,y[,kind]"));
    QCommandLineOption lightStripToolOption(QStringLiteral("light-strip-tool"),
                                            QStringLiteral("Activate the Light strip tool. For checks only."));
    QCommandLineOption addLightStripOption(QStringLiteral("add-light-strip"),
                                           QStringLiteral("Add a light strip on the shown floor and select it: cove, soffit or edge "
                                                          "followed by x,y pairs in metres, or step followed by a stair id. Repeat "
                                                          "for several. For checks only."),
                                           QStringLiteral("kind,x1,y1,x2,y2[,...] or step,stair"));
    QCommandLineOption lightStripDraftOption(QStringLiteral("light-strip-draft"),
                                             QStringLiteral("Show the Light strip tool drawing a line through x,y pairs in metres. "
                                                            "For checks only."),
                                             QStringLiteral("x1,y1,x2,y2[,...]"));
    QCommandLineOption railingToolOption(QStringLiteral("railing-tool"),
                                         QStringLiteral("Activate the Railing tool. For checks only."));
    QCommandLineOption addRailingOption(QStringLiteral("add-railing"),
                                        QStringLiteral("Add a railing on the shown floor and select it: a style such as glass or "
                                                       "posts_rails, closed when it is a loop, then x,y pairs in metres. Repeat "
                                                       "for several. For checks only."),
                                        QStringLiteral("style[,closed],x1,y1,x2,y2[,...]"));
    QCommandLineOption addDeckRailingsOption(QStringLiteral("add-deck-railings"),
                                             QStringLiteral("Add railings round the open edges of a deck of the shown floor, as a "
                                                            "click with the Railing tool does, with an optional style. For checks only."),
                                             QStringLiteral("deck[,style]"));
    QCommandLineOption railingDraftOption(QStringLiteral("railing-draft"),
                                          QStringLiteral("Show the Railing tool drawing a line through x,y pairs in metres. "
                                                         "For checks only."),
                                          QStringLiteral("x1,y1,x2,y2[,...]"));
    QCommandLineOption dormerToolOption(QStringLiteral("dormer-tool"), QStringLiteral("Activate the Dormer tool. For checks only."));
    QCommandLineOption addDormerOption(QStringLiteral("add-dormer"),
                                       QStringLiteral("Place a dormer with its front at x,y in metres on the shown floor, with an "
                                                      "optional type (gable or shed), and select it. Repeat for several. For checks only."),
                                       QStringLiteral("x,y[,type]"));
    QCommandLineOption dormerPreviewOption(QStringLiteral("dormer-preview"),
                                           QStringLiteral("Activate the Dormer tool and show where a new dormer would go with its "
                                                          "front at x,y in metres. For checks only."),
                                           QStringLiteral("x,y"));
    QCommandLineOption projectFinishOption(QStringLiteral("project-finish"),
                                           QStringLiteral("Show the Trim and Variation groups of the project. For checks only."));
    QCommandLineOption variationsDialogOption(QStringLiteral("variations-dialog"),
                                              QStringLiteral("Open Build > Make variations. For checks only."));
    QCommandLineOption styleDialogOption(QStringLiteral("style-dialog"),
                                         QStringLiteral("Open Edit > Style. For checks only."));
    QCommandLineOption changeManyDialogOption(QStringLiteral("change-many-dialog"),
                                              QStringLiteral("Open Edit > Change many on a kind of part: 0 walls, 1 openings, "
                                                             "2 items, 3 rooms. For checks only."),
                                              QStringLiteral("kind"));
    QCommandLineOption furnishRoomOption(QStringLiteral("furnish-room"),
                                         QStringLiteral("Select a room of the shown floor and furnish it, as room[,preset[,seed]]. "
                                                        "For checks only."),
                                         QStringLiteral("room"));
    QCommandLineOption openingAssetPickerOption(QStringLiteral("opening-asset-picker"),
                                                QStringLiteral("Open the door and window picker of the selected opening, or of the "
                                                               "first door. For checks only."));
    QCommandLineOption addCanopyOption(QStringLiteral("add-canopy"),
                                       QStringLiteral("Add a canopy on the shown floor over the outline x,y;x,y;x,y in metres, with an optional "
                                                      "roof type id last (flat when left out), as the Canopy tool does, and select it. "
                                                      "Repeat for several. For checks only."),
                                       QStringLiteral("x,y;x,y;x,y[;type]"));
    QCommandLineOption addSlatScreenOption(QStringLiteral("add-slat-screen"),
                                           QStringLiteral("Add a slat screen on the shown floor in front of a wall, given as wall-id,left or "
                                                          "wall-id,right, as the Slat screen tool does, and select it. For checks only. "
                                                          "May be given more than once."),
                                           QStringLiteral("wall,side"));
    QCommandLineOption addShellOption(QStringLiteral("add-shell"),
                                      QStringLiteral("Add a round shell on the shown floor with its centre and radius in metres, as the Shell "
                                                     "tool does, and select it. For checks only. May be given more than once."),
                                      QStringLiteral("x,y,radius"));
    QCommandLineOption canopyDraftOption(QStringLiteral("canopy-draft"),
                                         QStringLiteral("Activate the Canopy tool and show an outline being drawn through x,y;x,y;... in metres, "
                                                        "the last place standing for the cursor. For checks only."),
                                         QStringLiteral("x,y;x,y;..."));
    QCommandLineOption groundFloorOption(QStringLiteral("ground-floor"),
                                         QStringLiteral("Make the floor with this id the ground floor, as its tab menu does, so the "
                                                        "floors under it go below ground. For checks only."),
                                         QStringLiteral("floor id"));
    QCommandLineOption addStairOption(QStringLiteral("add-stair"),
                                      QStringLiteral("Add a stair on the shown floor from x1,y1 toward x2,y2 in metres, as a drag of the "
                                                     "Stair tool does, with an optional type such as ramp, and select it. For checks only."),
                                      QStringLiteral("x1,y1,x2,y2[,type]"));
    parser.addOption(groundFloorOption);
    parser.addOption(addStairOption);
    QCommandLineOption addCladdingOption(QStringLiteral("add-cladding"),
                                         QStringLiteral("Add a cladding zone to a wall: wall id (or first-wall), side "
                                                        "(right or left), start, end, bottom and top in metres and a "
                                                        "material id. Repeat for several. For checks only."),
                                         QStringLiteral("wall,side,start,end,bottom,top,material"));
    QCommandLineOption openingFillOption(QStringLiteral("opening-fill"),
                                         QStringLiteral("Set the fill of an opening (an id, first-window or first-door) to "
                                                        "sliding_door, garage_door, roller_shutter, bifold_door, double_door, "
                                                        "fixed_window, glass_wall, shop_front or none. Repeat for "
                                                        "several. For checks only."),
                                         QStringLiteral("opening=fill"));
    parser.addOption(addCladdingOption);
    parser.addOption(openingFillOption);
    parser.addOption(lightToolOption);
    parser.addOption(addLightOption);
    parser.addOption(addCanopyOption);
    parser.addOption(canopyDraftOption);
    parser.addOption(addSlatScreenOption);
    parser.addOption(addShellOption);
    parser.addOption(lightStripToolOption);
    parser.addOption(addLightStripOption);
    parser.addOption(lightStripDraftOption);
    QCommandLineOption addDeckOption(QStringLiteral("add-deck"),
                                     QStringLiteral("Add a deck on the shown floor with corners x,y;x,y;x,y... in metres, as the Deck "
                                                    "tool does, and select it. Repeat for several. For checks only."),
                                     QStringLiteral("corners"));
    QCommandLineOption deckDraftOption(QStringLiteral("deck-draft"),
                                       QStringLiteral("Activate the Deck tool and show an outline being drawn through corners "
                                                      "x,y;x,y;... in metres, the cursor at the last one. For checks only."),
                                       QStringLiteral("corners"));
    QCommandLineOption addStepsOption(QStringLiteral("add-steps"),
                                      QStringLiteral("Add outside steps on the shown floor as a Stair tool drag from x,y toward tx,ty "
                                                     "in metres would, with an optional rise, and select them. Repeat for several. "
                                                     "For checks only."),
                                      QStringLiteral("x,y,tx,ty[,rise]"));
    parser.addOption(addDeckOption);
    parser.addOption(deckDraftOption);
    parser.addOption(addStepsOption);
    parser.addOption(railingToolOption);
    parser.addOption(addRailingOption);
    parser.addOption(addDeckRailingsOption);
    parser.addOption(railingDraftOption);
    parser.addOption(dormerToolOption);
    parser.addOption(addDormerOption);
    parser.addOption(dormerPreviewOption);
    QCommandLineOption siteToolOption(QStringLiteral("site-tool"),
                                      QStringLiteral("Activate the Site tool in a mode: path, fence, wall, gate or ground. "
                                                     "For checks only."),
                                      QStringLiteral("mode"));
    QCommandLineOption siteDraftOption(QStringLiteral("site-draft"),
                                       QStringLiteral("With --site-tool, show a line being drawn through x1,y1,x2,y2,... in "
                                                      "metres. For checks only."),
                                       QStringLiteral("points"));
    QCommandLineOption addSiteOption(QStringLiteral("add-site"),
                                     QStringLiteral("Add a site element as the Site tool does and select it: kind:points or "
                                                    "fence:style:points, with closed: in front for a closed line. kind is "
                                                    "path, driveway, paving, lawn, wall or fence; points are x1,y1,x2,y2,... "
                                                    "in metres. Repeat for several. For checks only."),
                                     QStringLiteral("spec"));
    QCommandLineOption addGateOption(QStringLiteral("add-gate"),
                                     QStringLiteral("Put a gate in the selected fence or wall at a distance along its line in "
                                                    "metres, with slide for a sliding gate, then select the fence again. "
                                                    "Repeat for several. For checks only."),
                                     QStringLiteral("offset[,slide]"));
    parser.addOption(siteToolOption);
    parser.addOption(siteDraftOption);
    parser.addOption(addSiteOption);
    parser.addOption(addGateOption);
    parser.addOption(projectFinishOption);
    QCommandLineOption exportLicensesOnOption(QStringLiteral("export-licenses-on"),
                                              QStringLiteral("Tick the license report box and show the Export page. For checks only."));
    parser.addOption(exportLicensesOnOption);
    QCommandLineOption exportKitOffOption(QStringLiteral("export-kit-off"),
                                          QStringLiteral("Untick the Send as modular kit box of the Unreal Engine section of the Export page. For checks only."));
    QCommandLineOption exportGameplayOnOption(QStringLiteral("export-gameplay-on"),
                                              QStringLiteral("Tick the gameplay data box of the Unreal Engine section and show the Export page. For checks only."));
    QCommandLineOption unrealFakeEditorOption(QStringLiteral("unreal-fake-editor"),
                                              QStringLiteral("Answer the Unreal Engine link's search as an open editor with this project, on this "
                                                             "computer only, and open the Export window. For checks only."),
                                              QStringLiteral("project"));
    QCommandLineOption unrealNotOpenOption(QStringLiteral("unreal-not-open"),
                                           QStringLiteral("Make the Unreal Engine link see no running editor, so it shows that Unreal "
                                                          "Engine is not open, and open the Export window. For checks only."));
    QCommandLineOption unrealPluginOption(QStringLiteral("unreal-plugin"),
                                          QStringLiteral("With --unreal-fake-editor: the Plynth Link state of its project, missing, "
                                                         "installed (not loaded yet) or loaded (the default). For checks only."),
                                          QStringLiteral("state"));
    parser.addOption(exportKitOffOption);
    parser.addOption(exportGameplayOnOption);
    parser.addOption(unrealFakeEditorOption);
    parser.addOption(unrealNotOpenOption);
    parser.addOption(unrealPluginOption);
    parser.addOption(variationsDialogOption);
    parser.addOption(styleDialogOption);
    parser.addOption(changeManyDialogOption);
    parser.addOption(furnishRoomOption);
    QCommandLineOption settingsDialogOption(QStringLiteral("settings-dialog"),
                                            QStringLiteral("Open File > Settings. For checks only."));
    QCommandLineOption settingsSkillFolderOption(QStringLiteral("settings-skill-folder"),
                                                 QStringLiteral("Open File > Settings and set up the coding assistant "
                                                                "with this skills folder, keeping a skill file that is "
                                                                "there. For checks only."),
                                                 QStringLiteral("folder"));
    QCommandLineOption exportUnrealOption(QStringLiteral("export-unreal"),
                                          QStringLiteral("Scroll the Export page to the Unreal Engine card before the picture. For checks only."));
    parser.addOption(exportUnrealOption);
    QCommandLineOption unrealSendOption(QStringLiteral("unreal-send"),
                                        QStringLiteral("Press Send to Unreal on the Export page as soon as an editor can take the "
                                                       "building; the picture waits for the send to end. For checks only."));
    parser.addOption(unrealSendOption);
    QCommandLineOption settingsPageOption(QStringLiteral("settings-page"),
                                          QStringLiteral("Open File > Settings on this page: folders, interface, engines or "
                                                         "assistant. For checks only."),
                                          QStringLiteral("page"));
    parser.addOption(settingsDialogOption);
    parser.addOption(settingsSkillFolderOption);
    parser.addOption(settingsPageOption);
    parser.addOption(openingAssetPickerOption);
    QCommandLineOption homeOption(QStringLiteral("home"), QStringLiteral("Show the home screen. For checks only."));
    QCommandLineOption newProjectDialogOption(QStringLiteral("new-project-dialog"),
                                              QStringLiteral("Show the New project dialog. For checks only."));
    QCommandLineOption newProjectNameOption(QStringLiteral("new-project-name"),
                                            QStringLiteral("Type this name in the New project dialog. For checks only."),
                                            QStringLiteral("text"));
    QCommandLineOption newProjectLocationOption(QStringLiteral("new-project-location"),
                                                QStringLiteral("Type this location in the New project dialog. For checks only."),
                                                QStringLiteral("folder"));
    QCommandLineOption floorMenuOption(QStringLiteral("floor-menu"),
                                       QStringLiteral("Open the menu of this floor's tab. For checks only."),
                                       QStringLiteral("floor id"));
    QCommandLineOption createProjectOption(QStringLiteral("create-project"),
                                           QStringLiteral("Make and open a new project in this folder as the New project dialog does, "
                                                          "with --image as the plan image of floor 1. For checks only."),
                                           QStringLiteral("folder"));
    parser.addOption(createProjectOption);
    parser.addOption(newProjectDialogOption);
    parser.addOption(newProjectNameOption);
    parser.addOption(newProjectLocationOption);
    parser.addOption(floorMenuOption);
    parser.addOption(zoomOption);
    parser.addOption(overlayOption);
    parser.addOption(buildOption);
    parser.addOption(buildTabOption);
    parser.addOption(exportOption);
    parser.addOption(exportCheckOption);
    parser.addOption(exportTabOption);
    parser.addOption(exportGroupsExpandedOption);
    parser.addOption(viewOption);
    parser.addOption(cameraOption);
    parser.addOption(homeOption);
    QCommandLineOption openFromHomeOption(QStringLiteral("open-from-home"), QStringLiteral("Open a project as a click on its home screen card does. For checks only."), QStringLiteral("folder"));
    parser.addOption(openFromHomeOption);
    QCommandLineOption speedTourOption(QStringLiteral("speed-tour"), QStringLiteral("With --open-from-home: once the project is open, shows the 3D view, the Export page and the plan one after the other, renames a floor and undoes it, with a mark in the PLYNTH_PERF log before each. The project is not saved. For checks only."));
    parser.addOption(speedTourOption);
    QCommandLineOption helpPageOption(QStringLiteral("help-page"), QStringLiteral("Open the Help window at a page. For checks only."),
                                      QStringLiteral("id"));
    QCommandLineOption helpSearchOption(QStringLiteral("help-search"),
                                        QStringLiteral("Open the Help window with the hits of a search. For checks only."),
                                        QStringLiteral("text"));
    QCommandLineOption aboutOption(QStringLiteral("about"), QStringLiteral("Open About in the Help window. For checks only."));
    parser.addOption(helpPageOption);
    parser.addOption(helpSearchOption);
    parser.addOption(aboutOption);
    parser.addOption(integrationsTabOption);
    parser.addOption(blenderKitAddressOption);
    parser.addOption(fabImportOption);
    parser.addOption(turnCheckOption);
    parser.addOption(lighterCheckOption);
    parser.addOption(integrationFileOption);
    parser.addOption(alignImageOption);
    parser.addOption(roofSectionsOption);
    parser.addOption(selectRoofOption);
    parser.addOption(roofTypeOption);
    parser.addOption(noRoofsOption);
    parser.addOption(cutAtFloorOption);
    parser.addOption(furnitureAtOption);
    parser.addOption(hoverAssetOption);
    parser.addOption(assetCategoriesOption);
    parser.addOption(materialsTabOption);
    parser.addOption(selectMaterialOption);
    parser.addOption(materialPickerOption);
    parser.addOption(hoverMaterialOption);
    parser.addOption(pickMaterialOption);
    parser.addOption(setupOption);
    parser.addOption(setupItemOption);
    parser.addOption(importOption);
    parser.addOption(importMaterialsOption);
    parser.addOption(materialSourceOption);
    parser.addOption(addSamplesOption);
    QCommandLineOption addSampleGeneratorsOption(QStringLiteral("add-sample-generators"),
                                                 QStringLiteral("Copy the sample generators as the Catalog menu does. For checks only."));
    parser.addOption(addSampleGeneratorsOption);
    parser.addOption(addAssetMaterialOption);
    parser.addOption(catalogOption);
    parser.addOption(selectAssetOption);
    parser.addOption(toolOption);
    parser.addOption(selectOption);
    parser.addOption(wallCheckOption);
    parser.addOption(floorOption);
    QCommandLineOption generatorParamOption(QStringLiteral("generator-param"),
                                            QStringLiteral("Set a parameter of the selected generator item, for example diameter=0.5. "
                                                           "Repeat for several. For checks only."),
                                            QStringLiteral("id=value"));
    QCommandLineOption undoOption(QStringLiteral("undo"), QStringLiteral("Undo the last change once, after the other options. For checks only."));
    parser.addOption(generatorParamOption);
    parser.addOption(undoOption);
    parser.addOption(wallSideOption);
    parser.addOption(imageOption);
    parser.addOption(terminalOption);
    QCommandLineOption screenshotWindowOption(QStringLiteral("screenshot-window"),
                                              QStringLiteral("With --screenshot, open one of the app's own windows and save its picture instead: "
                                                             "assets, materials, sources, material-import, export or gallery. build shows the main window with the "
                                                             "bottom panel on Problems."),
                                              QStringLiteral("name"));
    QCommandLineOption panelOption(QStringLiteral("panel"),
                                   QStringLiteral("Open or close the inspector, without saving it: open or closed. Same as --inspector. For checks only."),
                                   QStringLiteral("state"));
    QCommandLineOption updateStateOption(QStringLiteral("update-state"),
                                         QStringLiteral("With --screenshot, show a made up update state: ") +
                                             plynth::app::UpdateController::cannedNames().join(QStringLiteral(", ")) +
                                             QStringLiteral(". Nothing is sent, downloaded or installed. For checks only."),
                                         QStringLiteral("name"));
    parser.addOption(updateStateOption);
    QCommandLineOption blenderOfferOption(QStringLiteral("blender-offer"),
                                          QStringLiteral("With --setup or --setup-item, pretend no Blender was found and show "
                                                         "Get Blender for me in a made up state: ") +
                                              plynth::app::SetupCheckDialog::cannedDownloadNames().join(QStringLiteral(", ")) +
                                              QStringLiteral(". The offer is made up. Nothing is sent or downloaded. For checks only."),
                                          QStringLiteral("name"));
    parser.addOption(blenderOfferOption);
    QCommandLineOption windowSizeOption(QStringLiteral("window-size"),
                                        QStringLiteral("With --screenshot-window, the size of that window in pixels instead of its "
                                                       "default size, for example 1600x900."),
                                        QStringLiteral("WxH"));
    parser.addOption(windowSizeOption);
    parser.addOption(screenshotWindowOption);
    parser.addOption(panelOption);
    QCommandLineOption pageOption(QStringLiteral("page"),
                                  QStringLiteral("Show a step of the work: plan, 3d or export. For checks only."), QStringLiteral("name"));
    QCommandLineOption bottomPanelOption(QStringLiteral("bottom-panel"),
                                         QStringLiteral("Open the bottom panel on a tab: problems or build-log; terminal opens the Terminal tab of the inspector. For checks only."),
                                         QStringLiteral("tab"));
    QCommandLineOption inspectorTabOption(QStringLiteral("inspector-tab"),
                                          QStringLiteral("Show an inspector tab: selection, project, floor or terminal. For checks only."),
                                          QStringLiteral("tab"));
    QCommandLineOption inspectorOption(QStringLiteral("inspector"),
                                       QStringLiteral("Open or close the inspector, without saving it: open or closed. For checks only."),
                                       QStringLiteral("state"));
    QCommandLineOption railOption(QStringLiteral("rail"),
                                  QStringLiteral("Show the tool rail open with labels or pinned, without saving it: open or pinned. For checks only."),
                                  QStringLiteral("state"));
    QCommandLineOption railGroupOption(QStringLiteral("rail-group"),
                                       QStringLiteral("Open the menu of a tool group: select, walls, stairs, outside, lights or furniture. For checks only."),
                                       QStringLiteral("group"));
    QCommandLineOption buildMenuOption(QStringLiteral("build-menu"), QStringLiteral("Open the Build button's menu. For checks only."));
    QCommandLineOption dialogOption(QStringLiteral("dialog"),
                                    QStringLiteral("Open a dialog without waiting: scale, room-types, style, variations, change-many, "
                                                   "settings, new-project, pack or crash. For checks only."),
                                    QStringLiteral("name"));
    QCommandLineOption focusTabOption(QStringLiteral("focus-tab"),
                                      QStringLiteral("Move the keyboard focus this many times with Tab before the picture. For checks only."),
                                      QStringLiteral("count"));
    for (const QCommandLineOption* option : {&pageOption, &bottomPanelOption, &inspectorTabOption, &inspectorOption, &railOption,
                                             &railGroupOption, &buildMenuOption, &dialogOption, &focusTabOption})
        parser.addOption(*option);
    parser.addOption(screenshotOption);
#ifndef NDEBUG
    // Crashes the app on purpose so the crash file and the notice on the next start can be checked. Debug only.
    QCommandLineOption crashForCheckOption(QStringLiteral("crash-for-check"),
                                           QStringLiteral("Crash on purpose after the window shows. For checks only."));
    crashForCheckOption.setFlags(QCommandLineOption::HiddenFromHelp);
    parser.addOption(crashForCheckOption);
#endif
    parser.addOption(sizeOption);
    parser.addOption(interfaceScaleOption);
    if (!parser.parse(QApplication::arguments()))
        return kExitBadArguments;

    QSize size;
    const bool hasSize = parser.isSet(sizeOption);
    if (hasSize && !parseSize(parser.value(sizeOption), size))
        return kExitBadArguments;
    if (parser.isSet(toolOption)) {
        const QStringList names{QStringLiteral("select"), QStringLiteral("scale"), QStringLiteral("wall"),
                                QStringLiteral("opening"), QStringLiteral("room"), QStringLiteral("stair"),
                                QStringLiteral("furniture"), QStringLiteral("detect"), QStringLiteral("light"),
                                QStringLiteral("light-strip"), QStringLiteral("canopy"), QStringLiteral("deck"),
                                QStringLiteral("railing"), QStringLiteral("slat-screen"), QStringLiteral("shell"), QStringLiteral("dormer"),
                                QStringLiteral("site")};
        if (!names.contains(parser.value(toolOption).toLower()))
            return kExitBadArguments;
    }
    if (parser.isSet(viewOption)) {
        const QString view = parser.value(viewOption).toLower();
        if (view != QStringLiteral("plan") && view != QStringLiteral("3d"))
            return kExitBadArguments;
    }
    if (parser.isSet(panelOption)) {
        const QString state = parser.value(panelOption).toLower();
        if (state != QStringLiteral("open") && state != QStringLiteral("closed"))
            return kExitBadArguments;
    }
    // The check switches of the window's regions take one word from a fixed list each.
    const auto oneOf = [&parser](const QCommandLineOption& option, const QStringList& names) {
        return !parser.isSet(option) || names.contains(parser.value(option).toLower());
    };
    if (!oneOf(pageOption, {QStringLiteral("plan"), QStringLiteral("3d"), QStringLiteral("export")}) ||
        !oneOf(bottomPanelOption, {QStringLiteral("terminal"), QStringLiteral("problems"), QStringLiteral("build-log")}) ||
        !oneOf(inspectorTabOption, {QStringLiteral("selection"), QStringLiteral("project"), QStringLiteral("floor"), QStringLiteral("terminal")}) ||
        !oneOf(inspectorOption, {QStringLiteral("open"), QStringLiteral("closed")}) ||
        !oneOf(railOption, {QStringLiteral("open"), QStringLiteral("pinned")}) ||
        !oneOf(railGroupOption, {QStringLiteral("select"), QStringLiteral("walls"), QStringLiteral("stairs"),
                                 QStringLiteral("outside"), QStringLiteral("lights"), QStringLiteral("furniture")}) ||
        !oneOf(dialogOption, {QStringLiteral("scale"), QStringLiteral("room-types"), QStringLiteral("style"),
                              QStringLiteral("variations"), QStringLiteral("change-many"), QStringLiteral("settings"),
                              QStringLiteral("new-project"), QStringLiteral("pack"), QStringLiteral("crash")}))
        return kExitBadArguments;
    int focusTabs = 0;
    if (parser.isSet(focusTabOption)) {
        bool ok = false;
        focusTabs = parser.value(focusTabOption).toInt(&ok);
        if (!ok || focusTabs < 0 || focusTabs > 500)
            return kExitBadArguments;
    }
    if (parser.isSet(cameraOption)) {
        const QString camera = parser.value(cameraOption).toLower();
        if (camera != QStringLiteral("three-quarter") && camera != QStringLiteral("top"))
            return kExitBadArguments;
    }
    if (parser.isSet(wallSideOption)) {
        const QString side = parser.value(wallSideOption).toLower();
        if (side != QStringLiteral("left") && side != QStringLiteral("right"))
            return kExitBadArguments;
    }
    std::vector<plynth::Vec2> siteDraft;
    if (parser.isSet(siteDraftOption) && !parsePoints(parser.value(siteDraftOption), siteDraft))
        return kExitBadArguments;
    struct SitePlace {
        QString kind;
        QString style;
        std::vector<plynth::Vec2> points;
        bool closed = false;
    };
    QList<SitePlace> sitePlaces;
    for (const QString& value : parser.values(addSiteOption)) {
        QStringList parts = value.split(QLatin1Char(':'));
        SitePlace place;
        if (!parts.isEmpty() && parts.front().trimmed().toLower() == QStringLiteral("closed")) {
            place.closed = true;
            parts.removeFirst();
        }
        if (parts.size() == 3 && parts[0].trimmed().toLower() == QStringLiteral("fence"))
            place.style = parts.takeAt(1).trimmed().toLower();
        if (parts.size() != 2 || !parsePoints(parts[1], place.points))
            return kExitBadArguments;
        place.kind = parts[0].trimmed().toLower();
        if (place.kind == QStringLiteral("fence") && place.style.isEmpty())
            place.style = QStringLiteral("posts_rails");
        sitePlaces.append(place);
    }
    struct GatePlace {
        double offset = 0.0;
        bool sliding = false;
    };
    QList<GatePlace> gatePlaces;
    for (const QString& value : parser.values(addGateOption)) {
        const QStringList parts = value.split(QLatin1Char(','));
        bool ok = false;
        GatePlace place;
        if (parts.size() == 1 || parts.size() == 2)
            place.offset = parts[0].toDouble(&ok);
        if (parts.size() == 2)
            place.sliding = parts[1].trimmed().toLower() == QStringLiteral("slide");
        if (!ok || (parts.size() == 2 && !place.sliding))
            return kExitBadArguments;
        gatePlaces.append(place);
    }
    double furnitureX = 0.0;
    double furnitureY = 0.0;
    struct LightPlace {
        double x = 0.0;
        double y = 0.0;
        QString kind;
    };
    QList<LightPlace> lightPlaces;
    // Corners written as x,y;x,y;... in metres. False for a malformed list or fewer than the least count.
    const auto parseCorners = [](const QString& text, qsizetype least, QList<QPointF>& out) {
        out.clear();
        for (const QString& pair : text.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
            const QStringList parts = pair.split(QLatin1Char(','));
            bool okX = false;
            bool okY = false;
            if (parts.size() == 2)
                out.append(QPointF(parts[0].toDouble(&okX), parts[1].toDouble(&okY)));
            if (!okX || !okY)
                return false;
        }
        return out.size() >= least;
    };
    QList<QList<QPointF>> deckOutlines;
    for (const QString& value : parser.values(addDeckOption)) {
        QList<QPointF> corners;
        if (!parseCorners(value, 3, corners))
            return kExitBadArguments;
        deckOutlines.append(corners);
    }
    QList<QPointF> deckDraft;
    if (parser.isSet(deckDraftOption) && !parseCorners(parser.value(deckDraftOption), 1, deckDraft))
        return kExitBadArguments;
    struct StepsPlace {
        QPointF from;
        QPointF toward;
        std::optional<double> rise;
    };
    QList<StepsPlace> stepsPlaces;
    for (const QString& value : parser.values(addStepsOption)) {
        const QStringList parts = value.split(QLatin1Char(','));
        if (parts.size() != 4 && parts.size() != 5)
            return kExitBadArguments;
        double numbers[5] = {0.0, 0.0, 0.0, 0.0, 0.0};
        for (qsizetype i = 0; i < parts.size(); ++i) {
            bool ok = false;
            numbers[i] = parts[i].toDouble(&ok);
            if (!ok)
                return kExitBadArguments;
        }
        StepsPlace place;
        place.from = QPointF(numbers[0], numbers[1]);
        place.toward = QPointF(numbers[2], numbers[3]);
        if (parts.size() == 5)
            place.rise = numbers[4];
        stepsPlaces.append(place);
    }
    for (const QString& value : parser.values(addLightOption)) {
        const QStringList parts = value.split(QLatin1Char(','));
        bool okX = false;
        bool okY = false;
        LightPlace place;
        if (parts.size() == 2 || parts.size() == 3) {
            place.x = parts[0].toDouble(&okX);
            place.y = parts[1].toDouble(&okY);
            place.kind = parts.size() == 3 ? parts[2].trimmed().toLower() : QStringLiteral("ceiling");
        }
        if (!okX || !okY || (place.kind != QStringLiteral("ceiling") && place.kind != QStringLiteral("wall") &&
                             place.kind != QStringLiteral("standing")))
            return kExitBadArguments;
        lightPlaces.append(place);
    }
    // Reads places in metres written as x,y;x,y. A last part without a comma is the roof type when allowed.
    const auto readPlaces = [](const QString& value, bool allowType, std::vector<plynth::Vec2>* places,
                               QString* type) {
        const QStringList parts = value.split(QLatin1Char(';'), Qt::SkipEmptyParts);
        for (qsizetype i = 0; i < parts.size(); ++i) {
            const QStringList xy = parts[i].split(QLatin1Char(','));
            if (xy.size() == 1 && allowType && type != nullptr && i == parts.size() - 1) {
                *type = parts[i].trimmed();
                continue;
            }
            bool okX = false;
            bool okY = false;
            const double x = xy.size() == 2 ? xy[0].toDouble(&okX) : 0.0;
            const double y = xy.size() == 2 ? xy[1].toDouble(&okY) : 0.0;
            if (!okX || !okY)
                return false;
            places->push_back(plynth::Vec2{x, y});
        }
        return true;
    };
    struct CanopyPlace {
        std::vector<plynth::Vec2> outline;
        QString type;
    };
    QList<CanopyPlace> canopyPlaces;
    for (const QString& value : parser.values(addCanopyOption)) {
        CanopyPlace place;
        if (!readPlaces(value, true, &place.outline, &place.type) || place.outline.size() < 3)
            return kExitBadArguments;
        if (place.type.isEmpty())
            place.type = QStringLiteral("flat");
        canopyPlaces.append(place);
    }
    std::vector<plynth::Vec2> canopyDraft;
    if (parser.isSet(canopyDraftOption) &&
        (!readPlaces(parser.value(canopyDraftOption), false, &canopyDraft, nullptr) || canopyDraft.empty()))
        return kExitBadArguments;
    const auto parsePairs = [](const QStringList& parts, qsizetype from, std::vector<plynth::Vec2>& points) {
        if ((parts.size() - from) < 2 || (parts.size() - from) % 2 != 0)
            return false;
        for (qsizetype i = from; i + 1 < parts.size(); i += 2) {
            bool okX = false;
            bool okY = false;
            const double x = parts[i].toDouble(&okX);
            const double y = parts[i + 1].toDouble(&okY);
            if (!okX || !okY)
                return false;
            points.push_back(plynth::Vec2{x, y});
        }
        return true;
    };
    struct StripPlace {
        QString kind;
        std::vector<plynth::Vec2> points;
        QString stair;
    };
    QList<StripPlace> stripPlaces;
    for (const QString& value : parser.values(addLightStripOption)) {
        const QStringList parts = value.split(QLatin1Char(','));
        StripPlace place;
        place.kind = parts.value(0).trimmed().toLower();
        if (place.kind == QStringLiteral("step")) {
            if (parts.size() != 2 || parts[1].trimmed().isEmpty())
                return kExitBadArguments;
            place.stair = parts[1].trimmed();
        } else if (place.kind != QStringLiteral("cove") && place.kind != QStringLiteral("soffit") &&
                   place.kind != QStringLiteral("edge")) {
            return kExitBadArguments;
        } else if (!parsePairs(parts, 1, place.points) || place.points.size() < 2) {
            return kExitBadArguments;
        }
        stripPlaces.append(place);
    }
    std::vector<plynth::Vec2> stripDraft;
    if (parser.isSet(lightStripDraftOption) &&
        !parsePairs(parser.value(lightStripDraftOption).split(QLatin1Char(',')), 0, stripDraft))
        return kExitBadArguments;
    const auto parseRailingPairs = [](const QStringList& parts, qsizetype from, std::vector<plynth::Vec2>& points) {
        if ((parts.size() - from) < 4 || (parts.size() - from) % 2 != 0)
            return false;
        for (qsizetype i = from; i + 1 < parts.size(); i += 2) {
            bool okX = false;
            bool okY = false;
            const double x = parts[i].toDouble(&okX);
            const double y = parts[i + 1].toDouble(&okY);
            if (!okX || !okY)
                return false;
            points.push_back(plynth::Vec2{x, y});
        }
        return true;
    };
    struct RailingPlace {
        QString style;
        bool closed = false;
        std::vector<plynth::Vec2> points;
    };
    QList<RailingPlace> railingPlaces;
    for (const QString& value : parser.values(addRailingOption)) {
        const QStringList parts = value.split(QLatin1Char(','));
        RailingPlace place;
        place.style = parts.value(0).trimmed().toLower();
        place.closed = parts.value(1).trimmed().toLower() == QStringLiteral("closed");
        if (place.style.isEmpty() || !parseRailingPairs(parts, place.closed ? 2 : 1, place.points))
            return kExitBadArguments;
        railingPlaces.append(place);
    }
    QString deckRailingsDeck;
    QString deckRailingsStyle = QStringLiteral("posts_rails");
    if (parser.isSet(addDeckRailingsOption)) {
        const QStringList parts = parser.value(addDeckRailingsOption).split(QLatin1Char(','));
        deckRailingsDeck = parts.value(0).trimmed();
        if (parts.size() == 2)
            deckRailingsStyle = parts[1].trimmed().toLower();
        if (deckRailingsDeck.isEmpty() || parts.size() > 2 || deckRailingsStyle.isEmpty())
            return kExitBadArguments;
    }
    std::vector<plynth::Vec2> railingDraft;
    if (parser.isSet(railingDraftOption) &&
        !parseRailingPairs(parser.value(railingDraftOption).split(QLatin1Char(',')), 0, railingDraft))
        return kExitBadArguments;
    struct DormerPlace {
        double x = 0.0;
        double y = 0.0;
        QString type;
    };
    QList<DormerPlace> dormerPlaces;
    for (const QString& value : parser.values(addDormerOption)) {
        const QStringList parts = value.split(QLatin1Char(','));
        bool okX = false;
        bool okY = false;
        DormerPlace place;
        if (parts.size() == 2 || parts.size() == 3) {
            place.x = parts[0].toDouble(&okX);
            place.y = parts[1].toDouble(&okY);
            place.type = parts.size() == 3 ? parts[2].trimmed().toLower() : QStringLiteral("gable");
        }
        if (!okX || !okY || (place.type != QStringLiteral("gable") && place.type != QStringLiteral("shed")))
            return kExitBadArguments;
        dormerPlaces.append(place);
    }
    std::optional<QPointF> dormerPreview;
    if (parser.isSet(dormerPreviewOption)) {
        const QStringList parts = parser.value(dormerPreviewOption).split(QLatin1Char(','));
        bool okX = false;
        bool okY = false;
        if (parts.size() == 2)
            dormerPreview = QPointF(parts[0].toDouble(&okX), parts[1].toDouble(&okY));
        if (!okX || !okY)
            return kExitBadArguments;
    }
    struct StairPlace {
        double values[4] = {0.0, 0.0, 0.0, 0.0};
        QString type;
    };
    std::optional<StairPlace> stairPlace;
    if (parser.isSet(addStairOption)) {
        const QStringList parts = parser.value(addStairOption).split(QLatin1Char(','));
        if (parts.size() != 4 && parts.size() != 5)
            return kExitBadArguments;
        StairPlace place;
        for (int i = 0; i < 4; ++i) {
            bool ok = false;
            place.values[i] = parts[i].toDouble(&ok);
            if (!ok)
                return kExitBadArguments;
        }
        place.type = parts.size() == 5 ? parts[4].trimmed().toLower() : QStringLiteral("straight");
        stairPlace = place;
    }
    if (parser.isSet(furnitureAtOption)) {
        const QStringList parts = parser.value(furnitureAtOption).split(QLatin1Char(','));
        bool okX = false;
        bool okY = false;
        if (parts.size() == 2) {
            furnitureX = parts[0].toDouble(&okX);
            furnitureY = parts[1].toDouble(&okY);
        }
        if (!okX || !okY)
            return kExitBadArguments;
    }
    const bool wantsScreenshot = parser.isSet(screenshotOption);
    // A screenshot runs with no dialogs, no probe and nothing written.
    const bool quiet = wantsScreenshot;
    if (wantsScreenshot && parser.value(screenshotOption).isEmpty())
        return kExitBadArguments;
    if (parser.isSet(wallCheckOption) && !wantsScreenshot)
        return kExitBadArguments;
    const QString updateState = parser.value(updateStateOption).toLower();
    if (parser.isSet(updateStateOption) &&
        (!wantsScreenshot || !plynth::app::UpdateController::cannedNames().contains(updateState)))
        return kExitBadArguments;
    const QString blenderOffer = parser.value(blenderOfferOption).toLower();
    if (parser.isSet(blenderOfferOption) &&
        ((!parser.isSet(setupOption) && !parser.isSet(setupItemOption)) ||
         !plynth::app::SetupCheckDialog::cannedDownloadNames().contains(blenderOffer)))
        return kExitBadArguments;
    if (!blenderOffer.isEmpty())
        plynth::app::SetupCheckDialog::useCannedDownload(blenderOffer);
    const bool unrealCheck = parser.isSet(unrealFakeEditorOption) || parser.isSet(unrealNotOpenOption);
    if (parser.isSet(unrealFakeEditorOption) &&
        (parser.isSet(unrealNotOpenOption) || parser.value(unrealFakeEditorOption).trimmed().isEmpty()))
        return kExitBadArguments;
    // Any option at all is a check or a screenshot. Only a plain start, with at most a project, checks for updates.
    const bool checkMode = !parser.optionNames().isEmpty();

    plynth::app::Theme& theme = plynth::app::Theme::instance();
    theme.load(QStringLiteral(":/themes/ink-and-slate.json"));
    theme.loadBundledFonts();
    theme.setInterfaceScale(interfaceScale);
    theme.apply();
    plynth::app::NumberDrag::install();
    // After apply, so motion, progress bars and clocks hold still in every picture.
    theme.setScreenshotMode(quiet);

    // A packaged program marks itself running, and refuses to start while its installer replaces it.
    const plynth::Status packaged = plynth::beginPackagedRun();
    if (!packaged.ok()) {
        if (!checkMode)
            showUpdateInProgress(packaged);
        return kExitUpdateInProgress;
    }

    QStringList positional = parser.positionalArguments();

    // Words right after the value of --terminal, up to the next option, belong to the text. They are
    // left over when a shell splits a quoted argument. They are never taken as the project folder.
    QStringList terminalWords;
    {
        const QStringList raw = QApplication::arguments();
        for (qsizetype i = 1; i < raw.size(); ++i) {
            const bool inline_ = raw.at(i).startsWith(QStringLiteral("--terminal="));
            if (raw.at(i) != QStringLiteral("--terminal") && !inline_)
                continue;
            qsizetype next = inline_ ? i + 1 : i + 2;
            for (; next < raw.size() && !raw.at(next).startsWith(QLatin1Char('-')); ++next)
                terminalWords.append(raw.at(next));
            break;
        }
        if (terminalWords.size() <= positional.size() &&
            positional.mid(positional.size() - terminalWords.size()) == terminalWords)
            positional = positional.mid(0, positional.size() - terminalWords.size());
        else
            terminalWords.clear();
    }
    // The file after the id of --integration-file is its second value, never the project folder.
    QString integrationFile;
    if (parser.isSet(integrationFileOption)) {
        const QStringList raw = QApplication::arguments();
        for (qsizetype i = 1; i < raw.size(); ++i) {
            const bool inline_ = raw.at(i).startsWith(QStringLiteral("--integration-file="));
            if (raw.at(i) != QStringLiteral("--integration-file") && !inline_)
                continue;
            const qsizetype next = inline_ ? i + 1 : i + 2;
            if (next < raw.size())
                integrationFile = raw.at(next);
            break;
        }
        const qsizetype at = positional.lastIndexOf(integrationFile);
        if (integrationFile.isEmpty() || at < 0)
            return kExitBadArguments;
        positional.removeAt(at);
    }
    // The Unreal Engine check flags give the link a process list of their own before anything looks for an editor.
#ifdef _WIN32
    std::unique_ptr<plynth::app::CheckEditor> checkEditor;
    if (unrealCheck) {
        const QString pluginState = parser.isSet(unrealPluginOption) ? parser.value(unrealPluginOption).trimmed() : QStringLiteral("loaded");
        if (!QStringList{QStringLiteral("missing"), QStringLiteral("installed"), QStringLiteral("loaded")}.contains(pluginState))
            return kExitBadArguments;
        const std::string project = parser.isSet(unrealFakeEditorOption) ? parser.value(unrealFakeEditorOption).trimmed().toStdString() : std::string();
        checkEditor = std::make_unique<plynth::app::CheckEditor>(project, pluginState.toStdString());
        if (!checkEditor->ready())
            return kExitBadArguments;
    }
#else
    if (unrealCheck)
        return kExitBadArguments;
#endif
    plynth::app::MainWindow window;
    window.setScreenshotMode(quiet);
    if (hasSize)
        window.resize(size);
    else
        window.resize(1280, 800);
    QString pictureWindow;
    if (parser.isSet(screenshotWindowOption)) {
        pictureWindow = parser.value(screenshotWindowOption).toLower();
        // The build report is the Problems tab of the main window's bottom panel, so its picture is the main window.
        if (pictureWindow == QStringLiteral("build"))
            pictureWindow.clear();
        else if (!window.toolWindowNames().contains(pictureWindow))
            return kExitBadArguments;
    }
    if (parser.isSet(windowSizeOption)) {
        QSize windowSize;
        if (!parseSize(parser.value(windowSizeOption), windowSize))
            return kExitBadArguments;
        window.setScreenshotSize(windowSize);
    } else if (pictureWindow == QStringLiteral("gallery") && hasSize) {
        // The gallery is a page for checks only, so its picture takes the size asked for.
        window.setScreenshotSize(size);
    }
    if (parser.isSet(panelOption))
        window.showSidePanel(parser.value(panelOption).toLower() == QStringLiteral("open"), false);
    if (parser.isSet(inspectorOption))
        window.showSidePanel(parser.value(inspectorOption).toLower() == QStringLiteral("open"), false);

    QString loadError;
    QString loadTitle;
    bool loadFailed = false;
    const bool hasProject = !positional.isEmpty();
    // A plain start shows its window first and reads the project in the background. A check needs it at once.
    const bool openLater = hasProject && !checkMode;
    if (hasProject && !openLater) {
        loadFailed = !window.openProject(positional.first(), &loadError);
        loadTitle = QObject::tr("Cannot open project");
    }
    if (parser.isSet(createProjectOption) && !hasProject) {
        loadFailed = !window.createProjectForCheck(parser.value(createProjectOption), parser.value(imageOption));
        loadTitle = QObject::tr("Cannot create project");
        loadError = QObject::tr("The project could not be made in %1.").arg(parser.value(createProjectOption));
    } else if (parser.isSet(imageOption) && !(hasProject && loadFailed)) {
        QString imageError;
        const QString image = parser.value(imageOption);
        const bool ok = hasProject ? window.setPlanImage(image, &imageError)
                                   : window.newFromImage(image, &imageError);
        if (!ok && !loadFailed) {
            loadFailed = true;
            loadError = imageError;
            loadTitle = QObject::tr("Cannot open image");
        }
    }
    if (parser.isSet(groundFloorOption))
        window.setGroundFloorForCheck(parser.value(groundFloorOption));
    if (parser.isSet(floorOption))
        window.showFloor(parser.value(floorOption));
    if (parser.isSet(toolOption))
        window.activateToolByName(parser.value(toolOption));
    if (parser.isSet(lightToolOption))
        window.activateToolByName(QStringLiteral("light"));
    for (const LightPlace& place : lightPlaces)
        window.addLightForCheck(place.x, place.y, place.kind);
    for (const CanopyPlace& place : canopyPlaces)
        window.addCanopyForCheck(place.outline, place.type);
    for (const QString& value : parser.values(addSlatScreenOption)) {
        const QStringList parts = value.split(QLatin1Char(','));
        if (parts.size() == 2)
            window.addSlatScreenForCheck(parts[0].trimmed(), parts[1].trimmed());
    }
    for (const QString& value : parser.values(addShellOption)) {
        const QStringList parts = value.split(QLatin1Char(','));
        bool okX = false;
        bool okY = false;
        bool okR = false;
        if (parts.size() == 3) {
            const double x = parts[0].trimmed().toDouble(&okX);
            const double y = parts[1].trimmed().toDouble(&okY);
            const double radius = parts[2].trimmed().toDouble(&okR);
            if (okX && okY && okR)
                window.addShellForCheck(x, y, radius);
        }
    }
    if (!canopyDraft.empty())
        window.showCanopyDraftForCheck(canopyDraft);
    if (parser.isSet(lightStripToolOption))
        window.activateToolByName(QStringLiteral("light-strip"));
    for (const StripPlace& place : stripPlaces)
        window.addLightStripForCheck(place.kind, place.points, place.stair);
    if (!stripDraft.empty())
        window.showLightStripDraft(stripDraft);
    for (const QList<QPointF>& corners : deckOutlines)
        window.addDeckForCheck(corners);
    for (const StepsPlace& place : stepsPlaces)
        window.addStepsForCheck(place.from, place.toward, place.rise);
    if (parser.isSet(deckDraftOption))
        window.showDeckDraft(deckDraft);
    if (parser.isSet(railingToolOption))
        window.activateToolByName(QStringLiteral("railing"));
    for (const RailingPlace& place : railingPlaces)
        window.addRailingForCheck(place.style, place.points, place.closed);
    if (!deckRailingsDeck.isEmpty())
        window.addDeckRailingsForCheck(deckRailingsDeck, deckRailingsStyle);
    if (!railingDraft.empty())
        window.showRailingDraft(railingDraft);
    if (parser.isSet(dormerToolOption))
        window.activateToolByName(QStringLiteral("dormer"));
    for (const DormerPlace& place : dormerPlaces)
        window.addDormerForCheck(place.x, place.y, place.type);
    for (const SitePlace& place : sitePlaces)
        window.addSiteForCheck(place.kind, place.style, place.points, place.closed);
    for (const GatePlace& place : gatePlaces)
        window.addGateForCheck(place.offset, place.sliding);
    if (parser.isSet(siteToolOption))
        window.showSiteToolForCheck(parser.value(siteToolOption), siteDraft);
    if (stairPlace.has_value())
        window.addStairForCheck(stairPlace->values[0], stairPlace->values[1], stairPlace->values[2], stairPlace->values[3],
                                stairPlace->type);
    for (const QString& spec : parser.values(addCladdingOption))
        if (!window.addCladdingForCheck(spec))
            std::fprintf(stderr, "add-cladding refused: %s\n", qPrintable(spec));
    for (const QString& spec : parser.values(openingFillOption))
        if (!window.setOpeningFillForCheck(spec))
            std::fprintf(stderr, "opening-fill refused: %s\n", qPrintable(spec));
    if (parser.isSet(alignImageOption))
        window.setAlignImage(true);
    if (parser.isSet(roofSectionsOption))
        window.setRoofSectionsShown(true);
    if (parser.isSet(selectOption))
        window.selectById(parser.value(selectOption));
    if (parser.isSet(selectRoofOption))
        window.selectRoof(parser.value(selectRoofOption));
    if (parser.isSet(roofTypeOption))
        window.setRoofType(parser.value(roofTypeOption));
    if (dormerPreview.has_value())
        window.showDormerPreview(dormerPreview->x(), dormerPreview->y());
    if (parser.isSet(noRoofsOption))
        window.setShowRoofs3d(false);
    if (parser.isSet(cutAtFloorOption))
        window.setCutAtFloor(true);
    for (const QString& assignment : parser.values(generatorParamOption))
        window.setGeneratorParam(assignment);
    if (parser.isSet(undoOption))
        window.undoOnce();
    if (parser.isSet(wallSideOption))
        window.setWallViewSide(parser.value(wallSideOption).toLower() == QStringLiteral("left") ? plynth::WallSide::Left
                                                                                             : plynth::WallSide::Right);
    if (parser.isSet(viewOption))
        window.showView(parser.value(viewOption));
    if (parser.isSet(cameraOption))
        window.setPreviewCamera(parser.value(cameraOption));
    if (parser.isSet(catalogOption) || parser.isSet(selectAssetOption))
        window.showAssetsTab();
    if (parser.isSet(selectAssetOption)) {
        window.selectAsset(parser.value(selectAssetOption));
        if (parser.isSet(assetCategoriesOption))
            QTimer::singleShot(150, &window, [&window]() { window.showAssetCategories(); });
    }
    if (parser.isSet(materialsTabOption) || parser.isSet(selectMaterialOption))
        window.showMaterialsTab();
    if (parser.isSet(selectMaterialOption))
        window.selectMaterial(parser.value(selectMaterialOption));
    if (parser.isSet(homeOption) || (!quiet && !hasProject && !parser.isSet(imageOption) && !parser.isSet(createProjectOption)))
        window.showHome();
    // The place the window was left in, or 80 percent of the screen on the first run (issue 196).
    if (!quiet && !hasSize && !window.restorePlace())
        placeFirstWindow(window);
    window.show();
    plynth::app::installPerfProbe(&window);
    if (openLater)
        QTimer::singleShot(0, &window, [&window, folder = positional.first()]() { window.openInBackground(folder); });
    if (parser.isSet(openFromHomeOption))
        QTimer::singleShot(1500, &window, [&window, folder = parser.value(openFromHomeOption), tour = parser.isSet(speedTourOption)]() {
            window.openInBackground(folder);
            if (tour)
                window.runSpeedTour();
        });
    if (!quiet && !hasSize)
        QTimer::singleShot(0, &window, [&window]() { keepWindowOnScreen(window); });
    if (!quiet)
        QTimer::singleShot(0, &window, [&window]() { plynth::app::showCrashNotice(&window); });
#ifndef NDEBUG
    if (parser.isSet(crashForCheckOption)) {
        QTimer::singleShot(500, &window, []() {
            volatile int* nowhere = nullptr;
            *nowhere = 1;
        });
    }
#endif
    if (parser.isSet(helpPageOption)) {
        const QString page = parser.value(helpPageOption);
        QTimer::singleShot(0, &window, [&window, page]() { window.guide()->openHelp(page); });
    } else if (parser.isSet(helpSearchOption)) {
        const QString text = parser.value(helpSearchOption);
        QTimer::singleShot(0, &window, [&window, text]() { window.guide()->openSearch(text); });
    } else if (parser.isSet(aboutOption)) {
        QTimer::singleShot(0, &window, [&window]() { window.guide()->openAbout(); });
    }
    if (parser.isSet(touchBuildOption))
        window.touchBuildForCheck();
    if (parser.isSet(buildTabOption) || parser.value(screenshotWindowOption).toLower() == QStringLiteral("build"))
        window.showBuildTab();
    if (parser.isSet(pageOption)) {
        const QString page = parser.value(pageOption).toLower();
        window.showPage(page == QStringLiteral("export") ? plynth::app::Step::Export
                        : page == QStringLiteral("3d")   ? plynth::app::Step::View3d
                                                         : plynth::app::Step::Plan);
    }
    if (parser.isSet(bottomPanelOption)) {
        const QString tab = parser.value(bottomPanelOption).toLower();
        if (tab == QStringLiteral("terminal"))
            window.inspector()->openTab(plynth::app::Inspector::Tab::Terminal);
        else
            window.bottomPanel()->open(tab == QStringLiteral("build-log") ? plynth::app::BottomPanel::Tab::BuildLog
                                                                          : plynth::app::BottomPanel::Tab::Problems);
    }
    if (parser.isSet(inspectorTabOption)) {
        const QString tab = parser.value(inspectorTabOption).toLower();
        window.inspector()->setTab(tab == QStringLiteral("project")    ? plynth::app::Inspector::Tab::Project
                                   : tab == QStringLiteral("floor")    ? plynth::app::Inspector::Tab::Floor
                                   : tab == QStringLiteral("terminal") ? plynth::app::Inspector::Tab::Terminal
                                                                       : plynth::app::Inspector::Tab::Selection);
    }
    if (parser.isSet(railOption)) {
        if (parser.value(railOption).toLower() == QStringLiteral("pinned"))
            window.rail()->setPinned(true);
        else
            window.rail()->openForCheck();
    }
    if (parser.isSet(railGroupOption)) {
        const QString group = parser.value(railGroupOption).toLower();
        QTimer::singleShot(200, &window, [&window, group]() { window.rail()->openGroupForCheck(group); });
    }
    if (parser.isSet(buildMenuOption))
        QTimer::singleShot(200, &window, [&window]() { window.topBar()->openBuildMenuForCheck(); });
    if (parser.isSet(dialogOption)) {
        const QString name = parser.value(dialogOption).toLower();
        QTimer::singleShot(0, &window, [&window, name]() { window.showDialogForCheck(name); });
    }
    if (parser.isSet(checkBuildOption))
        QTimer::singleShot(0, &window, [&window]() { window.checkBuild(); });
    if (parser.isSet(exportGroupsExpandedOption))
        window.exportPanel()->setGroupsExpanded(true);
    if (parser.isSet(exportLicensesOnOption))
        window.exportPanel()->setLicensesEnabled(true);
    if (parser.isSet(exportKitOffOption))
        window.exportPanel()->setKitEnabled(false);
    if (parser.isSet(exportGameplayOnOption))
        window.exportPanel()->setGameplayEnabled(true);
    if (parser.isSet(exportTabOption) || parser.isSet(exportLicensesOnOption) || parser.isSet(exportGameplayOnOption) ||
        unrealCheck)
        window.showExportTab();
    if (parser.isSet(projectFinishOption))
        QTimer::singleShot(100, &window, [&window]() { window.showProjectFinish(); });
    if (parser.isSet(variationPreviewOption))
        QTimer::singleShot(150, &window, [&window]() { window.showVariationPreview(); });
    if (parser.isSet(variationsDialogOption))
        QTimer::singleShot(0, &window, [&window]() { window.showVariationsDialog(false); });
    if (parser.isSet(styleDialogOption))
        QTimer::singleShot(0, &window, [&window]() { window.showStyleDialog(false); });
    if (parser.isSet(changeManyDialogOption)) {
        const int kindIndex = parser.value(changeManyDialogOption).toInt();
        QTimer::singleShot(0, &window, [&window, kindIndex]() { window.showChangeManyDialog(false, kindIndex); });
    }
    if (parser.isSet(furnishRoomOption)) {
        const QStringList parts = parser.value(furnishRoomOption).split(QLatin1Char(','));
        const QString roomId = parts.value(0);
        const QString preset = parts.value(1);
        const int seed = parts.value(2).toInt();
        QTimer::singleShot(100, &window, [&window, roomId, preset, seed]() { window.furnishRoomForCheck(roomId, preset, seed); });
    }
    if (parser.isSet(settingsDialogOption) || parser.isSet(settingsSkillFolderOption)) {
        const QString skills = parser.value(settingsSkillFolderOption);
        QTimer::singleShot(0, &window, [&window, skills]() { window.showSettingsDialog(false, skills); });
    }
    if (parser.isSet(settingsPageOption)) {
        const QString page = parser.value(settingsPageOption);
        QTimer::singleShot(0, &window, [&window, page]() { window.showSettingsPageForCheck(page); });
    }
    if (parser.isSet(newProjectDialogOption)) {
        const QString name = parser.value(newProjectNameOption);
        const QString location = parser.value(newProjectLocationOption);
        QTimer::singleShot(0, &window, [&window, name, location]() { window.showNewProjectDialogForCheck(name, location); });
    }
    if (parser.isSet(floorMenuOption)) {
        const QString floor = parser.value(floorMenuOption);
        QTimer::singleShot(250, &window, [&window, floor]() { window.showFloorMenuForCheck(floor); });
    }
    if (parser.isSet(openingAssetPickerOption))
        QTimer::singleShot(250, &window, [&window]() { window.showOpeningAssetPicker(QString()); });
    if (parser.isSet(blenderKitAddressOption))
        window.setBlenderKitAddress(parser.value(blenderKitAddressOption));
    else if (parser.isSet(integrationsTabOption))
        window.showIntegrationsTab();
    if (parser.isSet(fabImportOption)) {
        const QString zip = parser.value(fabImportOption);
        QTimer::singleShot(0, &window, [&window, zip]() { window.showFabImport(zip); });
    }
    if (parser.isSet(turnCheckOption)) {
        const QString spec = parser.value(turnCheckOption);
        QTimer::singleShot(0, &window, [&window, spec]() { window.turnCheck(spec); });
    }
    if (parser.isSet(lighterCheckOption)) {
        const QString spec = parser.value(lighterCheckOption);
        QTimer::singleShot(0, &window, [&window, spec]() { window.lighterCheck(spec); });
    }
    if (parser.isSet(integrationFileOption)) {
        const QString id = parser.value(integrationFileOption);
        QTimer::singleShot(0, &window, [&window, id, integrationFile]() { window.importIntegrationFile(id, integrationFile); });
    }
    if (!pictureWindow.isEmpty()) {
        window.setPictureWindow(pictureWindow);
        window.openToolWindow(pictureWindow);
    }
    if (parser.isSet(overlayOption))
        window.setOverlay3d(true);
    if (parser.isSet(zoomOption) && parser.value(zoomOption).toLower() == QStringLiteral("actual"))
        QTimer::singleShot(100, &window, [&window]() { window.setActualSize(); });
    if (parser.isSet(buildOption))
        QTimer::singleShot(0, &window, [&window]() { window.startBuild(); });
    if (parser.isSet(swapBuildOption))
        window.swapBuildForCheck(parser.value(swapBuildOption));
    if (parser.isSet(flyCheckOption))
        window.flyForCheck(parser.value(flyCheckOption));
    if (parser.isSet(exportOption))
        QTimer::singleShot(0, &window, [&window]() { window.startExport(true, false); });
    else if (parser.isSet(exportCheckOption))
        QTimer::singleShot(0, &window, [&window]() { window.startExport(false, false); });
    if (parser.isSet(furnitureAtOption)) {
        const QString hover = parser.value(hoverAssetOption);
        QTimer::singleShot(250, &window, [&window, furnitureX, furnitureY, hover]() {
            window.showFurniturePicker(furnitureX, furnitureY, hover);
        });
    }
    if (parser.isSet(materialPickerOption)) {
        const QString target = parser.value(materialPickerOption);
        const QString hover = parser.value(hoverMaterialOption);
        const QString pick = parser.value(pickMaterialOption);
        QTimer::singleShot(250, &window, [&window, target, hover, pick]() { window.showMaterialPicker(target, hover, pick); });
    }
    if (parser.isSet(importOption))
        window.importFile(parser.value(importOption));
    if (parser.isSet(importMaterialsOption)) {
        for (const QString& source : parser.values(materialSourceOption))
            window.addMaterialSource(source);
        QTimer::singleShot(0, &window, [&window]() { window.showMaterialImport(); });
    }
    if (parser.isSet(addAssetMaterialOption)) {
        const QString both = parser.value(addAssetMaterialOption);
        QTimer::singleShot(0, &window, [&window, both]() {
            window.addAssetMaterialForCheck(both.section(QLatin1Char('/'), 0, 0), both.section(QLatin1Char('/'), 1));
        });
    }
    if (parser.isSet(addSampleGeneratorsOption))
        window.addSampleGenerators();
    if (parser.isSet(addSamplesOption))
        QTimer::singleShot(0, &window, [&window]() { window.addSampleMaterials(); });
    if (parser.isSet(packDialogOption)) {
        const QString kind = parser.value(packDialogOption);
        QTimer::singleShot(0, &window, [&window, kind]() { window.showPackDialogForCheck(kind); });
    }
    if (parser.isSet(setupOption) || parser.isSet(setupItemOption)) {
        const QString item = parser.value(setupItemOption);
        QTimer::singleShot(0, &window, [&window, item]() { window.showSetupCheck(item); });
    }
    else if (!quiet)
        QTimer::singleShot(0, &window, [&window]() { window.openSetupCheckIfNeeded(); });
    // After the setup check had its turn, so a setup check that opened is waited for.
    if (!quiet && !checkMode)
        QTimer::singleShot(0, &window, [&window]() { window.startUpdateCheck(); });
    if (!updateState.isEmpty())
        QTimer::singleShot(0, &window, [&window, updateState]() { window.showUpdateStateForCheck(updateState); });
    if (loadFailed && !quiet)
        QTimer::singleShot(0, &window, [&window, loadTitle, loadError]() { window.showError(loadTitle, loadError); });

    const bool wantsTerminal = parser.isSet(terminalOption);
    if (wantsTerminal) {
        // The words found right after the --terminal value, up to the next option, are the rest of
        // the text, in case the shell that started the app split a quoted argument into several.
        QString text = parser.value(terminalOption);
        for (const QString& word : terminalWords)
            text += QLatin1Char(' ') + word;
        QTimer::singleShot(0, &window, [&window, text]() { window.startTerminalCheck(text); });
    }

    const bool wantsBuild = parser.isSet(buildOption) || parser.isSet(exportOption) || parser.isSet(exportCheckOption);
    auto wallCheckDone = std::make_shared<bool>(!parser.isSet(wallCheckOption));
    if (parser.isSet(wallCheckOption)) {
        const QString spec = parser.value(wallCheckOption);
        const QString file = parser.value(screenshotOption);
        const QString stem = file.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive) ? file.chopped(4) : file;
        QTimer::singleShot(500, &window, [&window, spec, file, stem, wallCheckDone]() {
            window.runWallCheck(spec, file + QStringLiteral(".txt"), stem + QStringLiteral("-middle.png"));
            *wallCheckDone = true;
        });
    }
    if (wantsScreenshot) {
        const QString file = parser.value(screenshotOption);
        // The main window is saved at --size. One of the app's own windows is saved at its own size, so the
        // picture shows what a user sees when it opens.
        const QSize target = !pictureWindow.isEmpty() ? QSize() : hasSize ? size : window.size();
        QElapsedTimer waited;
        waited.start();
        auto* poll = new QTimer(&app);
        poll->setInterval(wantsTerminal ? 100 : 400);
        const bool toUnreal = parser.isSet(exportUnrealOption) || parser.isSet(unrealSendOption);
        const bool sending = parser.isSet(unrealSendOption);
        if (sending && window.exportPanel() != nullptr) {
            window.showExportTab();
            window.exportPanel()->sendToUnrealForCheck();
        }
        QObject::connect(poll, &QTimer::timeout, &app, [&window, file, target, loadFailed, wantsTerminal, wantsBuild, poll, waited, wallCheckDone, focusTabs, toUnreal, sending]() {
            if (wantsTerminal && !window.terminalPictureReady())
                return;
            if (!*wallCheckDone)
                return;
            if (!window.detectionPictureReady() && !waited.hasExpired(kDetectionWaitMs))
                return;
            if (!window.previewPictureReady() && !waited.hasExpired(wantsBuild ? kBuildWaitMs : kPreviewWaitMs))
                return;
            if ((!window.setupPictureReady() || !window.importPictureReady()) && !waited.hasExpired(kSetupWaitMs))
                return;
            if (!window.turnPictureReady() && !waited.hasExpired(kSetupWaitMs))
                return;
            if (!window.lighterPictureReady() && !waited.hasExpired(kBuildWaitMs))
                return;
            if (!window.materialsPictureReady() && !waited.hasExpired(kBuildWaitMs))
                return;
            if (!window.integrationsPictureReady() && !waited.hasExpired(kSetupWaitMs))
                return;
            if (window.exportPanel() != nullptr && !window.exportPanel()->linkPictureReady() &&
                !waited.hasExpired(sending ? kBuildWaitMs : kSetupWaitMs))
                return;
            poll->stop();
            // Panels rebuilt just before need a few passes to show and lay out their rows.
            for (int pass = 0; pass < 4; ++pass)
                QApplication::processEvents();
            if (toUnreal && window.exportPanel() != nullptr) {
                window.exportPanel()->scrollToUnrealForCheck();
                QApplication::processEvents();
            }
            // A focus order check presses Tab the asked number of times, then the picture shows where focus is.
            // Each step gives the focus to the next widget in the chain that Tab would reach, with the Tab reason, so
            // the focus ring shows as it does for a user; a widget that keeps Tab for itself is passed over.
            for (int press = 0; press < focusTabs; ++press) {
                QWidget* from = QApplication::focusWidget() != nullptr ? QApplication::focusWidget() : &window;
                QWidget* next = from->nextInFocusChain();
                while (next != nullptr && next != from &&
                       (!(next->focusPolicy() & Qt::TabFocus) || !next->isVisible() || !next->isEnabled()))
                    next = next->nextInFocusChain();
                if (next == nullptr || next == from)
                    break;
                next->setFocus(Qt::TabFocusReason);
                QApplication::processEvents();
            }
            const bool ok = saveScreenshot(window, file, target);
            const bool problem = loadFailed || window.planImageFailed();
            QApplication::exit(!ok                    ? kExitSaveFailed
                               : window.terminalFailed() ? kExitTerminalFailed
                               : problem                 ? kExitImageFailed
                                                         : kExitSaved);
        });
        poll->start();
    }
    return app.exec();
}
