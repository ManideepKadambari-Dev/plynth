find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Quick QuickWidgets Quick3D)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

add_executable(plynth WIN32
    src/main.cpp
    src/building/BuildController.h
    src/building/BuildController.cpp
    src/building/BuildPanel.h
    src/building/BuildPanel.cpp
    src/building/ExportController.h
    src/building/ExportController.cpp
    src/building/OutsideJobWatch.h
    src/building/OutsideJobWatch.cpp
    src/building/ProblemMark.h
    src/catalog/FabImportDialog.h
    src/catalog/FabImportDialog.cpp
    src/catalog/ImportQueue.h
    src/catalog/ImportQueue.cpp
    src/catalog/ImportOptionsDialog.h
    src/catalog/ImportOptionsDialog.cpp
    src/catalog/TurnUpright.h
    src/catalog/TurnUpright.cpp
    src/catalog/LibraryHost.h
    src/catalog/LibraryHost.cpp
    src/catalog/LibraryWatcher.h
    src/catalog/LibraryWatcher.cpp
    src/catalog/StoreImports.h
    src/catalog/StoreImports.cpp
    src/canvas/Compass.h
    src/canvas/Compass.cpp
    src/canvas/OpeningPaint.h
    src/canvas/OpeningPaint.cpp
    src/canvas/LightPaint.h
    src/canvas/LightPaint.cpp
    src/canvas/RailingPaint.h
    src/canvas/RailingPaint.cpp
    src/canvas/PlanCanvasSite.cpp
    src/canvas/SitePaint.h
    src/canvas/SitePaint.cpp
    src/canvas/StairPaint.h
    src/canvas/StairPaint.cpp
    src/canvas/OverlayBuilder.h
    src/canvas/OverlayBuilder.cpp
    src/canvas/OverlayOpenings.cpp
    src/canvas/PlanCanvas.h
    src/canvas/PlanCanvas.cpp
    src/detection/DetectionRunner.h
    src/guide/GuideHost.h
    src/guide/GuideHost.cpp
    src/detection/DetectionRunner.cpp
    src/detection/DetectionSession.h
    src/detection/DetectionSession.cpp
    src/detection/SymbolSession.h
    src/detection/SymbolSession.cpp
    src/home/HomeScreen.h
    src/home/HomeScreen.cpp
    src/home/ProjectThumbnail.h
    src/home/ProjectThumbnail.cpp
    src/materials/MaterialImportQueue.h
    src/materials/MaterialImportQueue.cpp
    src/materials/MaterialImportScreen.h
    src/materials/MaterialImportScreen.cpp
    src/materials/MaterialPicker.h
    src/materials/MaterialPicker.cpp
    src/materials/MaterialPreview.h
    src/materials/MaterialPreview.cpp
    src/materials/MaterialRefresher.h
    src/materials/MaterialRefresher.cpp
    src/materials/MaterialRow.h
    src/materials/MaterialRow.cpp
    src/furniture/AssetPreview.h
    src/furniture/AssetPreview.cpp
    src/furniture/GeneratorPreview.h
    src/furniture/GeneratorPreview.cpp
    src/furniture/FurniturePicker.h
    src/furniture/FurniturePicker.cpp
    src/dialogs/ChangeManyDialog.h
    src/dialogs/ChangeManyDialog.cpp
    src/dialogs/StyleDialog.h
    src/dialogs/StyleDialog.cpp
    src/dialogs/NewProjectDialog.h
    src/dialogs/NewProjectDialog.cpp
    src/dialogs/PackDialog.h
    src/dialogs/PackDialog.cpp
    src/dialogs/RoomTypesDialog.h
    src/dialogs/RoomTypesDialog.cpp
    src/dialogs/ScaleDialog.h
    src/dialogs/ScaleDialog.cpp
    src/dialogs/SettingsDialog.h
    src/dialogs/SettingsDialog.cpp
    src/dialogs/VariationsDialog.h
    src/dialogs/VariationsDialog.cpp
    src/document/FloorFocus.h
    src/document/FloorFocus.cpp
    src/document/Selection.h
    src/document/Selection.cpp
    src/document/DocumentBridge.h
    src/document/DocumentBridge.cpp
    src/document/ProjectWatcher.h
    src/document/ProjectWatcher.cpp
    src/preview/AssetStage.h
    src/preview/AssetStage.cpp
    src/preview/OverlayRenderer.h
    src/preview/OverlayRenderer.cpp
    src/preview/GraphicsProbe.h
    src/preview/GraphicsProbe.cpp
    src/preview/ModelView.h
    src/preview/ModelView.cpp
    src/preview/PreviewView.h
    src/preview/PreviewView.cpp
    src/preview/RenderHost.h
    src/preview/RenderHost.cpp
    src/preview/ThemeQml.h
    src/preview/ThemeQml.cpp
    src/panels/AssetsPanel.h
    src/panels/AssetsPanel.cpp
    src/panels/ExportPanel.h
    src/panels/ExportPanel.cpp
    src/panels/ExportBudgetGroup.h
    src/panels/ExportBudgetGroup.cpp
    src/panels/ExportSlotsList.h
    src/panels/ExportSlotsList.cpp
    src/panels/ExportGroupsList.h
    src/panels/ExportGroupsList.cpp
    src/panels/MaterialsPanel.h
    src/panels/MaterialsPanel.cpp
    src/panels/ImportQueueView.h
    src/panels/ImportQueueView.cpp
    src/panels/FacadeGroups.h
    src/panels/FacadeGroups.cpp
    src/panels/FinishGroups.h
    src/panels/FinishGroups.cpp
    src/panels/LightingGroup.h
    src/panels/LightingGroup.cpp
    src/panels/FurnishGroup.h
    src/panels/FurnishGroup.cpp
    src/panels/FlatsGroup.h
    src/panels/FlatsGroup.cpp
    src/panels/SlatScreenGroup.h
    src/panels/SlatScreenGroup.cpp
    src/panels/StairCoreGroup.h
    src/panels/StairCoreGroup.cpp
    src/panels/OpeningFitGroup.h
    src/panels/OpeningFitGroup.cpp
    src/panels/CanopyGroup.h
    src/panels/CanopyGroup.cpp
    src/panels/SymbolGroup.h
    src/panels/SymbolGroup.cpp
    src/panels/SiteGroup.h
    src/panels/SiteGroup.cpp
    src/panels/OpeningAssetPicker.h
    src/panels/OpeningAssetPicker.cpp
    src/panels/IntegrationsPanel.h
    src/panels/IntegrationsPanel.cpp
    src/panels/PropertiesPanel.h
    src/panels/PropertiesPanel.cpp
    src/panels/ItemLookGroup.h
    src/panels/ItemLookGroup.cpp
    src/panels/RailingGroup.h
    src/panels/RailingGroup.cpp
    src/panels/StairAssetGroup.h
    src/panels/StairAssetGroup.cpp
    src/panels/RightPanel.h
    src/panels/RightPanel.cpp
    src/panels/ToolStrip.h
    src/panels/ToolStrip.cpp
    src/tools/FurnitureTool.h
    src/tools/FurnitureTool.cpp
    src/tools/SlatScreenTool.h
    src/tools/SlatScreenTool.cpp
    src/tools/CanopyTool.h
    src/tools/CanopyTool.cpp
    src/tools/DeckTool.h
    src/tools/DeckTool.cpp
    src/tools/DetectTool.h
    src/tools/DetectTool.cpp
    src/tools/DormerTool.h
    src/tools/DormerTool.cpp
    src/tools/LightTool.h
    src/tools/LightTool.cpp
    src/tools/LightStripTool.h
    src/tools/LightStripTool.cpp
    src/tools/SiteTool.h
    src/tools/SiteTool.cpp
    src/tools/OpeningTool.h
    src/tools/OpeningTool.cpp
    src/tools/RailingTool.h
    src/tools/RailingTool.cpp
    src/tools/RoomTool.h
    src/tools/RoomTool.cpp
    src/tools/SnapGuides.h
    src/tools/SnapGuides.cpp
    src/tools/ScaleTool.h
    src/tools/ScaleTool.cpp
    src/tools/StairTool.h
    src/tools/StairTool.cpp
    src/tools/SelectTool.h
    src/tools/SelectTool.cpp
    src/tools/SelectRoomMenu.cpp
    src/tools/Tool.h
    src/tools/ToolController.h
    src/tools/ToolController.cpp
    src/tools/ToolControllerFurnish.cpp
    src/tools/WallTool.h
    src/tools/WallTool.cpp
    src/setup/SetupCheckDialog.h
    src/setup/SetupCheckDialog.cpp
    src/update/UpdateBar.h
    src/update/UpdateBar.cpp
    src/update/UpdateController.h
    src/update/UpdateController.cpp
    src/update/UpdateDialog.h
    src/update/UpdateDialog.cpp
    src/terminal/TerminalDock.h
    src/terminal/TerminalDock.cpp
    src/terminal/TerminalWidgets.h
    src/terminal/TerminalWidgets.cpp
    src/theme/Theme.h
    src/theme/Theme.cpp
    src/wallview/WallFaceView.h
    src/wallview/WallFaceView.cpp
    src/wallview/WallView.h
    src/wallview/WallView.cpp
    src/wallview/WallViewData.h
    src/wallview/WallViewData.cpp
    src/window/FloorTabs.h
    src/window/FloorTabs.cpp
    src/window/BuildBar.h
    src/window/BuildBar.cpp
    src/window/MainWindow.h
    src/window/MainWindow.cpp
    src/window/MainWindowBuild.cpp
    src/window/MainWindowExport.cpp
    src/window/MainWindowFacade.cpp
    src/window/MainWindowPack.cpp
    src/window/MainWindowUpdate.cpp
    src/window/MainWindowWallCheck.cpp
    src/window/ReadOnlyBanner.h
    src/window/ReadOnlyBanner.cpp
    src/window/StatusBar.h
    src/window/StatusBar.cpp
    src/window/ToolWindow.h
    src/window/ToolWindow.cpp
    src/window/TitleBar.h
    src/window/TitleBar.cpp
    resources/app.qrc
    resources/plynth.rc
)

# The engine links of the Export window, the Unreal Engine link first.
target_sources(plynth PRIVATE
    src/links/LinkRunner.h
    src/links/LinkRunner.cpp
    src/links/UnrealLinkSection.h
    src/links/UnrealLinkSection.cpp)
if(WIN32)
    # The stand in Unreal editor of the screenshot check flags.
    target_sources(plynth PRIVATE
        src/links/CheckEditor.h
        src/links/CheckEditor_win.cpp)
endif()

if(WIN32)
    target_sources(plynth PRIVATE
        src/window/FramelessWindow_win.h
        src/window/FramelessWindow_win.cpp)
    target_link_libraries(plynth PRIVATE dwmapi user32 d3d11 dxgi)
endif()

target_include_directories(plynth PRIVATE src)
target_link_libraries(plynth PRIVATE plynth::core plynth::cli plynth::terminal plynth::guide_ui Qt6::Widgets Qt6::Quick Qt6::QuickWidgets Qt6::Quick3D)
plynth_use_pch(plynth PchApp.h)

# Copy the Qt DLLs and plugins next to plynth.exe so it runs from the build folder.
get_target_property(PLYNTH_QMAKE Qt6::qmake IMPORTED_LOCATION)
get_filename_component(PLYNTH_QT_BIN "${PLYNTH_QMAKE}" DIRECTORY)
find_program(PLYNTH_WINDEPLOYQT windeployqt HINTS "${PLYNTH_QT_BIN}" NO_DEFAULT_PATH)
if(PLYNTH_WINDEPLOYQT)
    add_custom_command(TARGET plynth POST_BUILD
        COMMAND "${PLYNTH_WINDEPLOYQT}"
            $<IF:$<CONFIG:Debug>,--debug,--release>
            --no-translations --no-compiler-runtime --no-system-d3d-compiler
            --no-opengl-sw --qmldir "${CMAKE_CURRENT_SOURCE_DIR}/qml" --dir "$<TARGET_FILE_DIR:plynth>"
            "$<TARGET_FILE:plynth>"
        COMMENT "Running windeployqt"
    )
else()
    message(WARNING "windeployqt not found, plynth.exe will need Qt on PATH")
endif()
