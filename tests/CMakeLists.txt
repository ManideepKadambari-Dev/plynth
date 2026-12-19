find_package(Catch2 CONFIG REQUIRED)
find_package(nlohmann_json_schema_validator CONFIG REQUIRED)
find_package(Clipper2 CONFIG REQUIRED)
find_package(unofficial-sqlite3 CONFIG REQUIRED)
include(Catch)

add_executable(plynth_echo_lines tools/echo_lines/main.cpp)

add_executable(plynth_fake_blender tools/fake_blender/main.cpp tools/fake_blender/store_tasks.cpp tools/fake_blender/store_fetch_env.cpp)
target_link_libraries(plynth_fake_blender PRIVATE nlohmann_json::nlohmann_json shell32 advapi32)
set_target_properties(plynth_fake_blender PROPERTIES OUTPUT_NAME fake_blender)

add_executable(plynth_leaky_blender tools/leaky_blender/main.cpp)
target_link_libraries(plynth_leaky_blender PRIVATE nlohmann_json::nlohmann_json shell32)

add_executable(plynth_integrity_probe tools/integrity_probe/main.cpp)
target_link_libraries(plynth_integrity_probe PRIVATE advapi32)

add_executable(plynth_fake_store_helper tools/fake_store_helper/main.cpp)
target_link_libraries(plynth_fake_store_helper PRIVATE nlohmann_json::nlohmann_json ws2_32 shell32 user32)
set_target_properties(plynth_fake_store_helper PROPERTIES OUTPUT_NAME fake_store_helper)

add_executable(plynth_core_tests
    core/TestSetup.cpp
    core/VersionTests.cpp
    core/SettingsTests.cpp
    core/OpenInBlenderTests.cpp
    core/RecentProjectsTests.cpp
    core/ProcessTests.cpp
    core/BlenderTests.cpp
    core/BlenderRunTests.cpp
    core/BlenderDownloadTests.cpp
    core/BlenderJobTests.cpp
    core/SetupCheckTests.cpp
    core/ImporterTests.cpp
    core/AssetImportTests.cpp
    core/AssetOrientTests.cpp
    core/AssetMountTests.cpp
    core/LibraryTests.cpp
    core/AssetInfoTests.cpp
    core/AssetCatalogTests.cpp
    core/MaterialClassTests.cpp
    core/MaterialInfoTests.cpp
    core/MaterialCatalogTests.cpp
    core/MaterialJobsTests.cpp
    core/MaterialImportTests.cpp
    core/ItemAssetsTests.cpp
    core/ItemsTests.cpp
    core/GeneratorsTests.cpp
    core/GeneratorBuildTests.cpp
    core/GeneratorJobTests.cpp
    core/GeneratorCommandsTests.cpp
    core/SampleGeneratorsTests.cpp
    core/ItemCommandTests.cpp
    core/ItemSizeTests.cpp
    core/ItemOverrideTests.cpp
    core/StackingTests.cpp
    core/SearchTests.cpp
    core/RescanTests.cpp
    core/PlanImageTests.cpp
    core/PlanTests.cpp
    core/ProjectJsonTests.cpp
    core/MaterialsTests.cpp
    core/MaterialCommandTests.cpp
    core/SchemaTests.cpp
    core/DoorApplyTests.cpp
    core/RotatedBuildingTests.cpp
    core/OutlineEdgeCaseTests.cpp
    core/CommandTests.cpp
    core/CommandStackTests.cpp
    core/ProjectFilesTests.cpp
    core/AgentFilesTests.cpp
    core/NewProjectTests.cpp
    core/DocumentTests.cpp
    core/EditSessionTests.cpp
    core/GeometryTests.cpp
    core/OpeningShapeTests.cpp
    core/ShapeFileTests.cpp
    core/WallGeometryTests.cpp
    core/OpeningTests.cpp
    core/OpeningCommandTests.cpp
    core/BuildGeometryTests.cpp
    core/LowWallJoinTests.cpp
    core/BuildJobTests.cpp
    core/BuildTests.cpp
    core/BuildPartialTests.cpp
    core/ReuseTests.cpp
    core/BuildPreviewTests.cpp
    core/BuildPartsTests.cpp
    core/StairAssetBuildTests.cpp
    core/StairAssetTests.cpp
    core/StairsTests.cpp
    core/StairCommandTests.cpp
    core/StairFloorsTests.cpp
    core/DeckTests.cpp
    core/StairCoreTests.cpp
    core/LiftTests.cpp
    core/DeckCommandTests.cpp
    core/DeckMaterialTests.cpp
    core/RailingTests.cpp
    core/RailingAssetTests.cpp
    core/RailingCommandTests.cpp
    core/SiteTests.cpp
    core/SiteCommandTests.cpp
    core/OutsideStepsTests.cpp
    core/BasementTests.cpp
    core/FloorCommandTests.cpp
    core/CopyFloorTests.cpp
    core/StoreysTests.cpp
    core/RoofsTests.cpp
    core/RoofCommandTests.cpp
    core/RoofSkeletonTests.cpp
    core/RoofValleyTests.cpp
    core/RoofClipTests.cpp
    core/RoofTwoPitchTests.cpp
    core/RoofMoreTypesTests.cpp
    core/DormerTests.cpp
    core/DormerCommandTests.cpp
    core/CollisionTests.cpp
    core/MaterialSlotsTests.cpp
    core/ExportTests.cpp
    core/RenderTests.cpp
    core/RenderCameraTests.cpp
    core/PlanPictureTests.cpp
    core/PlanViewTests.cpp
    core/PlanSheetTests.cpp
    core/StatusTests.cpp
    core/PathLengthTests.cpp
    core/PackTests.cpp
    core/UnpackTests.cpp
    core/GapTests.cpp
    core/JobProgressTests.cpp
    core/ExportJobTests.cpp
    core/PartSlotsTests.cpp
    core/ExportMaterialsTests.cpp
    core/ExportGroupsTests.cpp
    core/ExportOptionsTests.cpp
    core/KitTests.cpp
    core/ExportEdgeCaseTests.cpp
    core/ExportEditGuardTests.cpp
    core/BuildAssetMapsTests.cpp
    core/SnappingTests.cpp
    core/RoomTypesTests.cpp
    core/WallCommandTests.cpp
    core/WallJoinTests.cpp
    core/JoinWallsTests.cpp
    core/RoomsTests.cpp
    core/RoomCommandTests.cpp
    core/DeleteCommandTests.cpp
    core/PlanObjectsTests.cpp
    core/PlanClipTests.cpp
    core/PasteCommandTests.cpp
    core/MoveObjectsTests.cpp
    core/DisplayNamesTests.cpp
    core/FakeDetector.cpp
    core/DetectionModelTests.cpp
    core/DetectionCommandTests.cpp
    core/SymbolDetectionTests.cpp
    core/SymbolLineTests.cpp
    core/SymbolCommandTests.cpp
    core/GrayImageTests.cpp
    core/OrthogonalDetectorTests.cpp
    core/DetectionPerfTests.cpp
    core/DetectionScoreTests.cpp
    core/FinishHeadersTests.cpp
    core/SeededChoiceTests.cpp
    core/AssetSupportsTests.cpp
    core/TrimProfileTests.cpp
    core/GameplayDataTests.cpp
    core/OpeningAssetsTests.cpp
    core/OpeningFitTests.cpp
    core/TrimTests.cpp
    core/ArchDetailsTests.cpp
    core/VariationTests.cpp
    core/FinishFormatTests.cpp
    core/PlanFormat8Tests.cpp
    core/PlanFormat9Tests.cpp
    core/PlanFormat10Tests.cpp
    core/LightingTests.cpp
    core/LightingBuildTests.cpp
    core/BudgetChoicesTests.cpp
    core/ExportBudgetTests.cpp
    core/ExportBudgetReportTests.cpp
    core/PerformanceReportTests.cpp
    core/QualityTargetTests.cpp
    core/QualityCheckTests.cpp
    core/FacadeTests.cpp
    core/FormatFixtureTests.cpp
    core/BuildFinishTests.cpp
    core/LightCommandTests.cpp
    core/CanopyTests.cpp
    core/RoofReviewTests.cpp
    core/CanopyCommandTests.cpp
    core/SlatScreenTests.cpp
    core/FlatTests.cpp
    core/Plan040ContractTests.cpp
    core/Plan041ContractTests.cpp
    core/PartAssetTests.cpp
    core/PartAssetKindTests.cpp
    core/PartAssetKind042Tests.cpp
    core/RoundTowerTests.cpp
    core/RuinTests.cpp
    core/RuinAssetTests.cpp
    core/ColumnTests.cpp
    core/CurtainWallTests.cpp
    core/PergolaTests.cpp
    core/AwningTests.cpp
    core/LargeFillTests.cpp
    core/FacadeTrimTests.cpp
    core/BelowGroundTests.cpp
    core/LightStripTests.cpp
    core/LightOutputTests.cpp
    core/GameplayExportTests.cpp
    core/LicenseExportTests.cpp
    core/SampleItemsTests.cpp
    core/StairRailingsTests.cpp
    core/BuildResolveTests.cpp
    core/VariationCopiesTests.cpp
    core/AssetSupportsInfoTests.cpp
    core/ZipListingTests.cpp
    core/FabZipTests.cpp
    core/FabImporterTests.cpp
    core/IntegrationsTests.cpp
    core/BlenderKitTests.cpp
    core/StoreFetchTests.cpp
    core/ImportPreviewTests.cpp
    core/StoreImportTests.cpp
    core/StoreKeyLeakTests.cpp
    core/StoreFetchScriptTests.cpp
    core/ZipSafetyTests.cpp
    core/IntegrationsFileTests.cpp
    core/FabItemWordsTests.cpp
    core/InboxMovedPathTests.cpp
    core/FabLicenseTests.cpp
    core/FabOwnZipTests.cpp
    core/FabResolutionTests.cpp
    core/FabPackTests.cpp
    core/StoreSourceTests.cpp
    core/StoreFetchFolderTests.cpp
    core/StoreFetchChoiceTests.cpp
    core/LowIntegrityProcessTests.cpp
    core/BlenderKitAddressTests.cpp
    core/OpenStoreTests.cpp
    core/IdTests.cpp
    core/IdGroupTests.cpp
    core/IdTestListener.cpp
    core/UnrealConnectionTests.cpp
    core/EngineLinkTests.cpp
    core/EngineSyncTests.cpp
    core/UnrealJobTests.cpp
    core/UnrealPluginTests.cpp
    core/UnrealLumenTests.cpp
    core/ExportAssemblyTests.cpp
    core/Sha1Tests.cpp
    core/ShellPartsTests.cpp
    core/BuildCheckTests.cpp
    core/SettingsChecksTests.cpp
    core/CatalogChecksTests.cpp
    core/MaterialRescanTests.cpp
    core/SampleItemRequestsTests.cpp
    core/ExportReadyTests.cpp
    core/StyleTests.cpp
    core/FurnishTests.cpp
    core/LightPlanTests.cpp
    core/SelectionTests.cpp
    core/BayWindowTests.cpp
    core/CornerWindowTests.cpp
    core/LookSettingsTests.cpp
    core/SurfaceUvTests.cpp
    core/Plan043ContractTests.cpp
    core/FloorVoidTests.cpp
    core/RoofCoveringTests.cpp
    core/EaveLiftTests.cpp
    core/RafterTests.cpp
    core/HalfTimberTests.cpp
    core/LogWallTests.cpp
    core/FalseCeilingTests.cpp
    core/CeilingItemTests.cpp
    core/PlanShapeTests.cpp
    core/JaliDecalTests.cpp
    core/SplitLevelTests.cpp
    core/ShellTests.cpp
    core/SlopedWallTests.cpp
    core/DoubleHeightTests.cpp
    core/WallCapTests.cpp
    core/AssetLightTests.cpp
    core/CeilingFixtureTests.cpp
    core/InteriorStyleTests.cpp
    core/InteriorStyleRoomTests.cpp
    core/SurfaceJoinTests.cpp
    core/ConeRoofTests.cpp
    core/LampLabTests.cpp
    core/Contract444Tests.cpp
    core/ImportMapsTests.cpp
    core/EngineLibraryTests.cpp
    core/MapExtrasTests.cpp
    core/Contract050Tests.cpp
    core/ExportFormatTests.cpp
    core/ExportWeightTests.cpp
    core/ImportSearchFoldersTests.cpp
    core/ImportNormalTests.cpp
    core/SourceNotesTests.cpp
    core/CrashReportTests.cpp
    core/FolderSafetyTests.cpp
    core/ProjectLockTests.cpp
)
target_link_libraries(plynth_core_tests PRIVATE
    plynth::core
    Catch2::Catch2WithMain
    Clipper2::Clipper2
    unofficial::sqlite3::sqlite3
    nlohmann_json_schema_validator::validator)
target_include_directories(plynth_core_tests PRIVATE ${PROJECT_SOURCE_DIR}/core/src)
plynth_use_pch(plynth_core_tests PchTests.h)
target_compile_definitions(plynth_core_tests PRIVATE
    PLYNTH_EXPECTED_VERSION="${PROJECT_VERSION}"
    PLYNTH_SCHEMA_DIR="${PROJECT_SOURCE_DIR}/schema"
    PLYNTH_SAMPLES_DIR="${PROJECT_SOURCE_DIR}/samples"
    PLYNTH_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/core/data"
    PLYNTH_FORMATS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data/formats"
    PLYNTH_DETECTION_SET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data/detection")

if(PLYNTH_DEV_SAMPLES STREQUAL "ON")
    set(PLYNTH_TEST_DEV_SAMPLES 1)
elseif(PLYNTH_DEV_SAMPLES STREQUAL "OFF")
    set(PLYNTH_TEST_DEV_SAMPLES 0)
else()
    set(PLYNTH_TEST_DEV_SAMPLES "$<CONFIG:Debug>")
endif()
target_compile_definitions(plynth_core_tests PRIVATE PLYNTH_DEV_SAMPLES=${PLYNTH_TEST_DEV_SAMPLES})

add_dependencies(plynth_core_tests plynth_echo_lines plynth_fake_blender plynth_leaky_blender plynth_integrity_probe
    plynth_fake_store_helper)
target_compile_definitions(plynth_core_tests PRIVATE
    PLYNTH_ECHO_LINES="$<TARGET_FILE:plynth_echo_lines>"
    PLYNTH_FAKE_BLENDER="$<TARGET_FILE:plynth_fake_blender>"
    PLYNTH_LEAKY_BLENDER="$<TARGET_FILE:plynth_leaky_blender>"
    PLYNTH_INTEGRITY_PROBE="$<TARGET_FILE:plynth_integrity_probe>"
    PLYNTH_FAKE_STORE_HELPER="$<TARGET_FILE:plynth_fake_store_helper>"
    PLYNTH_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

# Update tests make keys and signatures in memory with libsodium and serve releases on 127.0.0.1 with
# cpp-httplib. httplib is for tests only and never reaches a shipped program.
find_package(unofficial-sodium CONFIG REQUIRED)
find_package(httplib CONFIG REQUIRED)
file(GLOB PLYNTH_UPDATE_TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/core/update/*.cpp)
target_sources(plynth_core_tests PRIVATE ${PLYNTH_UPDATE_TEST_SOURCES})
target_link_libraries(plynth_core_tests PRIVATE unofficial-sodium::sodium httplib::httplib ws2_32)

# Tests of the native build engine live in core/native. They may include the engine's libraries directly, so the
# test program links them too.
find_package(manifold CONFIG REQUIRED)
find_package(fastgltf CONFIG REQUIRED)
find_package(meshoptimizer CONFIG REQUIRED)
find_package(tinyobjloader CONFIG REQUIRED)
file(GLOB PLYNTH_NATIVE_TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/core/native/*.cpp)
target_sources(plynth_core_tests PRIVATE ${PLYNTH_NATIVE_TEST_SOURCES})
find_package(OpenCV CONFIG REQUIRED COMPONENTS opencv_core opencv_imgproc opencv_imgcodecs)
target_link_libraries(plynth_core_tests PRIVATE manifold::manifold fastgltf::fastgltf meshoptimizer::meshoptimizer
    tinyobjloader::tinyobjloader plynth::xatlas plynth::ufbx opencv_core opencv_imgproc opencv_imgcodecs)

# A fake PlynthSetup.exe with a version resource of 0.2.0, and a program that starts it from inside a job.
add_executable(plynth_fake_installer tools/fake_installer/main.cpp tools/fake_installer/version.rc)
target_link_libraries(plynth_fake_installer PRIVATE nlohmann_json::nlohmann_json)
set_target_properties(plynth_fake_installer PROPERTIES OUTPUT_NAME fake_installer)
add_executable(plynth_update_launcher tools/update_launcher/main.cpp)
target_link_libraries(plynth_update_launcher PRIVATE plynth::core)
add_dependencies(plynth_core_tests plynth_fake_installer plynth_update_launcher)
target_compile_definitions(plynth_core_tests PRIVATE
    PLYNTH_FAKE_INSTALLER="$<TARGET_FILE:plynth_fake_installer>"
    PLYNTH_UPDATE_LAUNCHER="$<TARGET_FILE:plynth_update_launcher>")

# The end to end update driver links core's private test hooks. It is never staged, and it is built only
# when asked for, by the update test on GitHub.
option(PLYNTH_UPDATE_DRIVER "Build the end to end update test driver" OFF)
if(PLYNTH_UPDATE_DRIVER)
    add_subdirectory(tools/update_driver)
endif()

# Release programs no longer know the source tree, so the tests name the Blender scripts folder themselves.
# About 120 cases a batch. The turned building sweeps take minutes each, so they run on their own.
set(PLYNTH_CORE_TEST_SHARDS 32)
plynth_add_catch_tests(plynth_core_tests TAGS_AS_LABELS SHARDS ${PLYNTH_CORE_TEST_SHARDS}
    ALONE "*at every degree*"
    PROPERTIES ENVIRONMENT_MODIFICATION "PLYNTH_BLENDER_SCRIPTS=set:${PROJECT_SOURCE_DIR}/blender")

add_subdirectory(guide)
