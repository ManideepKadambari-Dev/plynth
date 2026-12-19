find_package(nlohmann_json CONFIG REQUIRED)

add_library(plynth_core STATIC
    src/Version.cpp
    src/PlanImage.cpp
    src/Status.cpp
    src/Settings.cpp
    src/Library.cpp
    src/Blender.cpp
    src/BlenderJob.cpp
    src/SetupCheck.cpp
    src/catalog/AssetJobs.cpp
    src/catalog/Importer.cpp
    src/catalog/Staging.cpp
    src/catalog/AssetImport.cpp
    src/catalog/AssetInfo.cpp
    src/catalog/AssetLight.cpp
    src/catalog/AssetMount.cpp
    src/catalog/SourceNotes.cpp
    src/catalog/ItemOverrides.cpp
    src/catalog/StairAssetInfo.cpp
    src/catalog/CatalogNames.cpp
    src/catalog/AssetCatalog.cpp
    src/catalog/MaterialClass.cpp
    src/catalog/MaterialInfo.cpp
    src/catalog/MaterialCatalog.cpp
    src/catalog/MaterialJobs.cpp
    src/catalog/MaterialImport.cpp
    src/catalog/MaterialImporterRegistry.cpp
    src/catalog/ItemAssets.cpp
    src/catalog/LampReport.cpp
    src/catalog/AssetMaterials.cpp
    src/catalog/BuiltInCatalog.cpp
    src/catalog/Database.cpp
    src/IdSource.cpp
    src/Plan.cpp
    src/Project.cpp
    src/ProjectJson.cpp
    src/Command.cpp
    src/CommandStack.cpp
    src/ProjectFiles.cpp
    src/AgentFiles.cpp
    src/NewProject.cpp
    src/Document.cpp
    src/EditSession.cpp
    src/FileIo.cpp
    src/ProjectLock.cpp
    src/Geometry.cpp
    src/Snapping.cpp
    src/Items.cpp
    src/Stacking.cpp
    src/Generators.cpp
    src/GeneratorBuild.cpp
    src/RoomTypes.cpp
    src/Rooms.cpp
    src/WallGeometry.cpp
    src/WallSlope.cpp
    src/Openings.cpp
    src/BuildGeometry.cpp
    src/BuildJob.cpp
    src/PathLength.cpp
    src/Build.cpp
    src/BuildPartial.cpp
    src/JobProgress.cpp
    src/MaterialDefaults.cpp
    src/Materials.cpp
    src/StairAssets.cpp
    src/Stairs.cpp
    src/Decks.cpp
    src/Site.cpp
    src/Storeys.cpp
    src/SplitLevels.cpp
    src/DoubleHeight.cpp
    src/WallCap.cpp
    src/Roofs.cpp
    src/roofs/Valleys.cpp
    src/roofs/Skeleton.cpp
    src/Canopies.cpp
    src/Shells.cpp
    src/SlatScreens.cpp
    src/StairCores.cpp
    src/Flats.cpp
    src/Columns.cpp
    src/Pergolas.cpp
    src/Awnings.cpp
    src/FacadeTrim.cpp
    src/BelowGround.cpp
    src/BuildPreview.cpp
    src/parts/PartMakers.cpp
    src/parts/RoofCuts.cpp
    src/railings/Railings.cpp
    src/railings/RailingSupport.cpp
    src/parts/DormerShape.cpp
    src/Dormers.cpp
    src/railings/RailingPlace.cpp
    src/railings/RailingAssets.cpp
    src/Facade.cpp
    src/JaliPatterns.cpp
    src/Decals.cpp
    src/Collision.cpp
    src/MaterialSlots.cpp
    src/Exporter.cpp
    src/PlanSheet.cpp
    src/PlanSheetExport.cpp
    src/ExportJob.cpp
    src/PartSlots.cpp
    src/ExportMaterials.cpp
    src/Export.cpp
    src/Render.cpp
    src/PlanPicture.cpp
    src/PlanView.cpp
    src/PackContents.cpp
    src/PackManifest.cpp
    src/PackPolicy.cpp
    src/PackRead.cpp
    src/PackWrite.cpp
    src/ExportGroups.cpp
    src/ExportEditGuard.cpp
    src/Kit.cpp
    src/export/ExportAssembly.cpp
    src/export/MakeAssembly.cpp
    src/openings/OpeningShapes.cpp
    src/openings/ShapeFiles.cpp
    src/commands/FloorCommands.cpp
    src/commands/PointCommands.cpp
    src/commands/WallCommands.cpp
    src/commands/LightingCommands.cpp
    src/commands/SettingsCommands.cpp
    src/commands/RoomCommands.cpp
    src/commands/RuinCommands.cpp
    src/commands/DeleteCommands.cpp
    src/commands/OpeningCommands.cpp
    src/commands/ItemCommands.cpp
    src/commands/ItemSizeCommands.cpp
    src/commands/ItemOverrideCommands.cpp
    src/commands/GeneratorCommands.cpp
    src/commands/StackCommands.cpp
    src/commands/MaterialCommands.cpp
    src/commands/StairAssetCommands.cpp
    src/commands/StairCommands.cpp
    src/commands/DeckCommands.cpp
    src/commands/RailingCommands.cpp
    src/commands/SiteCommands.cpp
    src/commands/GroundCommands.cpp
    src/commands/RoofCommands.cpp
    src/commands/DormerCommands.cpp
    src/commands/DetectionCommands.cpp
    src/commands/FacadeCommands.cpp
    src/commands/StyleCommands.cpp
    src/Styles.cpp
    src/Furnish.cpp
    src/commands/FurnishCommands.cpp
    src/Selection.cpp
    src/commands/SelectionCommands.cpp
    src/PlanObjects.cpp
    src/PlanClip.cpp
    src/DisplayNames.cpp
    src/commands/ClipboardCommands.cpp
    src/commands/MoveObjectsCommands.cpp
    src/detection/Detection.cpp
    src/detection/PlanSymbols.cpp
    src/detection/SymbolDetect.cpp
    src/detection/SymbolMatch.cpp
    src/detection/SymbolLines.cpp
    src/commands/SymbolCommands.cpp
    src/catalog/SymbolAssets.cpp
    src/detection/Detector.cpp
    src/detection/GrayImage.cpp
    src/detection/OrthogonalDetection.cpp
    src/detection/OpeningClassify.cpp
    src/guide/Resources.cpp
    src/guide/HelpPages.cpp
    src/guide/About.cpp
    src/guide/SponsorList.cpp
    src/guide/Samples.cpp
    src/guide/LicenseReport.cpp
    src/catalog/LicensedItems.cpp
    src/catalog/SampleItems.cpp
    src/SeededChoice.cpp
    src/FinishSettings.cpp
    src/Lighting.cpp
    src/BudgetChoices.cpp
    src/ExportBudget.cpp
    src/ExportBudgetReport.cpp
    src/PerformanceReport.cpp
    src/commands/ExportBudgetCommands.cpp
    src/catalog/AssetSupports.cpp
    src/trim/TrimProfiles.cpp
    src/GameplayData.cpp
    src/LightBudgetPlan.cpp
    src/LightOutput.cpp
    src/LightReach.cpp
    src/ies/IesProfiles.cpp
    src/lightplan/LightFixtures.cpp
    src/lightplan/LightPlan.cpp
    src/commands/LightPlanCommands.cpp
    src/OpeningAssets.cpp
    src/trim/Trim.cpp
    src/details/ArchDetails.cpp
    src/details/TrimAssets.cpp
    src/Variation.cpp
    src/BuildFinish.cpp
    src/commands/LightCommands.cpp
    src/commands/CanopyCommands.cpp
    src/commands/SlatScreenCommands.cpp
    src/commands/StairCoreCommands.cpp
    src/commands/FlatCommands.cpp
    src/commands/ColumnCommands.cpp
    src/commands/PergolaCommands.cpp
    src/commands/AwningCommands.cpp
    src/commands/BandCommands.cpp
    src/commands/FrameCommands.cpp
    src/commands/LightWellCommands.cpp
    src/commands/LightStripCommands.cpp
    src/LightStrips.cpp
    src/commands/FinishCommands.cpp
    src/commands/DetailCommands.cpp
    src/commands/OpeningFitCommands.cpp
    src/trim/StairRailings.cpp
    src/BuildResolve.cpp
    src/catalog/BuildChoices.cpp
    src/VariationCopies.cpp
    src/links/EngineLink.cpp
    src/links/EngineSync.cpp
    src/links/unreal/UnrealJob.cpp
    src/links/unreal/UnrealLumen.cpp
    src/links/unreal/UnrealPlugin.cpp
    src/BuildCheck.cpp
    src/SettingsChecks.cpp
    src/ExportReady.cpp
    src/catalog/CatalogChecks.cpp
    src/catalog/MaterialRescan.cpp
    src/RecentProjects.cpp
    src/PartAssets.cpp
    src/commands/PartAssetCommands.cpp
    src/RoundTowers.cpp
    src/CurtainWalls.cpp
    src/BayWindows.cpp
    src/Ruins.cpp
    src/QualityTargets.cpp
    src/QualityCheck.cpp
    src/LookSettings.cpp
    src/commands/LookSettingsCommands.cpp
    src/SurfaceUvs.cpp
    src/commands/BayWindowCommands.cpp
    src/FloorVoids.cpp
    src/commands/FloorVoidCommands.cpp
    src/PlanShapes.cpp
    src/commands/ShapeCommands.cpp
    src/RoofCoverings.cpp
    src/EaveLift.cpp
    src/Rafters.cpp
    src/HalfTimber.cpp
    src/LogWalls.cpp
    src/FalseCeilings.cpp
    src/CeilingFixtures.cpp
    src/commands/CeilingFixtureCommands.cpp
    src/InteriorStyleLinks.cpp
    src/InteriorStyles.cpp
    src/commands/InteriorStyleCommands.cpp
    src/commands/RoofCoveringCommands.cpp
    src/commands/RoofEaveCommands.cpp
    src/commands/WallFinishCommands.cpp
    src/commands/FalseCeilingCommands.cpp
    src/LibraryRef.cpp
    src/MaterialDescription.cpp
    src/links/EngineLibrary.cpp
    src/ExportFormat.cpp
    src/CrashReport.cpp
)
if(WIN32)
    target_sources(plynth_core PRIVATE src/Process_win.cpp)
    target_sources(plynth_core PRIVATE src/OpenInBlender_win.cpp)
    target_sources(plynth_core PRIVATE src/BlenderDiscovery_win.cpp)
    target_sources(plynth_core PRIVATE src/blender/BlenderDownload.cpp)
    target_sources(plynth_core PRIVATE src/links/unreal/UnrealConnection_win.cpp)
    target_link_libraries(plynth_core PUBLIC shell32 ole32 advapi32 ws2_32)
    target_link_libraries(plynth_core PRIVATE bcrypt)
endif()
add_library(plynth::core ALIAS plynth_core)

target_include_directories(plynth_core PUBLIC include)
target_compile_features(plynth_core PUBLIC cxx_std_20)
target_link_libraries(plynth_core PUBLIC nlohmann_json::nlohmann_json)
plynth_use_pch(plynth_core PchCore.h)
# AUTO looks for the samples in the source tree in Debug builds only. ON or OFF forces it for every build type.
set(PLYNTH_DEV_SAMPLES AUTO CACHE STRING "Find samples through the source path: AUTO (Debug only), ON or OFF")
set_property(CACHE PLYNTH_DEV_SAMPLES PROPERTY STRINGS AUTO ON OFF)
if(PLYNTH_DEV_SAMPLES STREQUAL "ON")
    set(PLYNTH_DEV_SAMPLES_VALUE 1)
elseif(PLYNTH_DEV_SAMPLES STREQUAL "OFF")
    set(PLYNTH_DEV_SAMPLES_VALUE 0)
else()
    set(PLYNTH_DEV_SAMPLES_VALUE "$<CONFIG:Debug>")
endif()
# The source blender/ path is compiled in only when the same switch allows it, so Release builds carry no build path.
if(PLYNTH_DEV_SAMPLES STREQUAL "ON")
    set(PLYNTH_SOURCE_BLENDER_DEFINE "PLYNTH_SOURCE_BLENDER_DIR=\"${PROJECT_SOURCE_DIR}/blender\"")
elseif(PLYNTH_DEV_SAMPLES STREQUAL "OFF")
    set(PLYNTH_SOURCE_BLENDER_DEFINE "")
else()
    set(PLYNTH_SOURCE_BLENDER_DEFINE "$<$<CONFIG:Debug>:PLYNTH_SOURCE_BLENDER_DIR=\"${PROJECT_SOURCE_DIR}/blender\">")
endif()
set_source_files_properties(src/Blender.cpp PROPERTIES
    COMPILE_DEFINITIONS "${PLYNTH_SOURCE_BLENDER_DEFINE}")
# The source engines/unreal/ path follows the same switch, so a developer build finds the Unreal scripts.
if(PLYNTH_DEV_SAMPLES STREQUAL "ON")
    set(PLYNTH_SOURCE_UNREAL_DEFINE "PLYNTH_SOURCE_UNREAL_DIR=\"${PROJECT_SOURCE_DIR}/engines/unreal\"")
elseif(PLYNTH_DEV_SAMPLES STREQUAL "OFF")
    set(PLYNTH_SOURCE_UNREAL_DEFINE "")
else()
    set(PLYNTH_SOURCE_UNREAL_DEFINE "$<$<CONFIG:Debug>:PLYNTH_SOURCE_UNREAL_DIR=\"${PROJECT_SOURCE_DIR}/engines/unreal\">")
endif()
set_source_files_properties(src/links/unreal/UnrealJob.cpp PROPERTIES
    COMPILE_DEFINITIONS "${PLYNTH_SOURCE_UNREAL_DEFINE}")
set_source_files_properties(src/Library.cpp src/guide/Resources.cpp PROPERTIES
    COMPILE_DEFINITIONS PLYNTH_DEV_SAMPLES=${PLYNTH_DEV_SAMPLES_VALUE})
set_source_files_properties(src/Version.cpp PROPERTIES
    COMPILE_DEFINITIONS PLYNTH_VERSION_STRING="${PROJECT_VERSION}")
find_package(unofficial-sqlite3 CONFIG REQUIRED)
target_link_libraries(plynth_core PRIVATE unofficial::sqlite3::sqlite3)

# The SQL files in schema/ are the one source of the table layouts. They are turned into a header at configure
# time so the built program carries them.
file(READ ${PROJECT_SOURCE_DIR}/schema/assets-db.sql PLYNTH_ASSETS_DB_SQL)
file(READ ${PROJECT_SOURCE_DIR}/schema/materials-db.sql PLYNTH_MATERIALS_DB_SQL)
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/generated/PlynthSql.h @ONLY CONTENT
"#pragma once
inline constexpr const char* kAssetsDbSql = R\"PLYNTHSQL(@PLYNTH_ASSETS_DB_SQL@)PLYNTHSQL\";
inline constexpr const char* kMaterialsDbSql = R\"PLYNTHSQL(@PLYNTH_MATERIALS_DB_SQL@)PLYNTHSQL\";
")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${PROJECT_SOURCE_DIR}/schema/assets-db.sql ${PROJECT_SOURCE_DIR}/schema/materials-db.sql)
target_include_directories(plynth_core PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated src)

find_package(Clipper2 CONFIG REQUIRED)
target_link_libraries(plynth_core PRIVATE Clipper2::Clipper2)
find_package(OpenCV CONFIG REQUIRED COMPONENTS opencv_core opencv_imgproc opencv_imgcodecs)
target_link_libraries(plynth_core PRIVATE opencv_core opencv_imgproc opencv_imgcodecs)

# The native build engine. Its geometry, glTF, mesh reduction and OBJ code comes from vcpkg, the unwrapper and the
# FBX reader from third_party. Public headers expose none of them, so every link is private.
find_package(manifold CONFIG REQUIRED)
find_package(TBB CONFIG REQUIRED)
find_package(fastgltf CONFIG REQUIRED)
find_package(meshoptimizer CONFIG REQUIRED)
find_package(tinyobjloader CONFIG REQUIRED)
set(PLYNTH_NATIVE_LIBS manifold::manifold TBB::tbb fastgltf::fastgltf meshoptimizer::meshoptimizer
    tinyobjloader::tinyobjloader plynth::xatlas plynth::ufbx)
target_link_libraries(plynth_core PRIVATE ${PLYNTH_NATIVE_LIBS})
file(GLOB PLYNTH_NATIVE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/native/*.cpp)
target_sources(plynth_core PRIVATE ${PLYNTH_NATIVE_SOURCES})

# Build steps and asset converters register themselves, so each folder is an object library like the part makers.
# A file added to either folder needs no CMake change.
foreach(folder steps converters)
    file(GLOB PLYNTH_NATIVE_${folder}_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/native/${folder}/*.cpp)
    if(PLYNTH_NATIVE_${folder}_SOURCES)
        add_library(plynth_native_${folder} OBJECT ${PLYNTH_NATIVE_${folder}_SOURCES})
        target_include_directories(plynth_native_${folder} PRIVATE include src)
        target_compile_features(plynth_native_${folder} PUBLIC cxx_std_20)
        target_link_libraries(plynth_native_${folder} PRIVATE nlohmann_json::nlohmann_json Clipper2::Clipper2
            ${PLYNTH_NATIVE_LIBS} opencv_core opencv_imgproc opencv_imgcodecs)
        target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_native_${folder}>)
    endif()
endforeach()

# Detectors register themselves from namespace scope objects. A static library drops object files nobody
# references, so detector files are built as an object library and their objects are added to every program
# that links core.
file(GLOB PLYNTH_DETECTOR_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/detection/detectors/*.cpp)
if(PLYNTH_DETECTOR_SOURCES)
    add_library(plynth_detectors OBJECT ${PLYNTH_DETECTOR_SOURCES})
    target_include_directories(plynth_detectors PRIVATE include src src/detection)
    target_link_libraries(plynth_detectors PRIVATE nlohmann_json::nlohmann_json Clipper2::Clipper2 opencv_core opencv_imgproc opencv_imgcodecs)
    target_compile_features(plynth_detectors PUBLIC cxx_std_20)
    plynth_use_pch(plynth_detectors PchCore.h)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_detectors>)
endif()

# Update check, signature check and installer start. Signatures are checked with libsodium and HTTPS goes
# through Windows' own WinHTTP, so core gets no Qt and no TLS library.
file(GLOB PLYNTH_UPDATE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/update/*.cpp)
target_sources(plynth_core PRIVATE ${PLYNTH_UPDATE_SOURCES})
find_package(unofficial-sodium CONFIG REQUIRED)
target_link_libraries(plynth_core PRIVATE unofficial-sodium::sodium)
if(WIN32)
    target_link_libraries(plynth_core PRIVATE winhttp version)
endif()

# The trusted public keys are compiled in from one text file. An empty file leaves updating switched off.
set(PLYNTH_TRUSTED_KEYS_FILE ${CMAKE_CURRENT_SOURCE_DIR}/src/update/trusted-keys.txt)
if(EXISTS ${PLYNTH_TRUSTED_KEYS_FILE})
    file(READ ${PLYNTH_TRUSTED_KEYS_FILE} PLYNTH_TRUSTED_KEYS_TEXT)
else()
    set(PLYNTH_TRUSTED_KEYS_TEXT "")
endif()
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/generated/PlynthTrustedKeys.h @ONLY CONTENT
"#pragma once
inline constexpr const char* kTrustedKeysText = R\"PLYNTHKEYS(@PLYNTH_TRUSTED_KEYS_TEXT@)PLYNTHKEYS\";
")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${PLYNTH_TRUSTED_KEYS_FILE})

# Store, zip and integration code.
file(GLOB PLYNTH_STORE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/stores/*.cpp)
target_sources(plynth_core PRIVATE ${PLYNTH_STORE_SOURCES})

# Opening shapes register themselves the same way, so they are built as an object library too.
file(GLOB PLYNTH_SHAPE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/openings/shapes/*.cpp)
if(PLYNTH_SHAPE_SOURCES)
    add_library(plynth_opening_shapes OBJECT ${PLYNTH_SHAPE_SOURCES})
    target_include_directories(plynth_opening_shapes PRIVATE include src)
    target_compile_features(plynth_opening_shapes PUBLIC cxx_std_20)
    target_link_libraries(plynth_opening_shapes PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_opening_shapes>)
endif()

# Importers register themselves the same way, so they are built as an object library too.
file(GLOB PLYNTH_IMPORTER_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/catalog/importers/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/catalog/material_importers/*.cpp)
if(PLYNTH_IMPORTER_SOURCES)
    add_library(plynth_importers OBJECT ${PLYNTH_IMPORTER_SOURCES})
    target_include_directories(plynth_importers PRIVATE include src)
    target_compile_features(plynth_importers PUBLIC cxx_std_20)
    plynth_use_pch(plynth_importers PchCore.h)
    target_link_libraries(plynth_importers PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_importers>)
endif()

# Stair types and roof types register themselves the same way, so each set is an object library too.
file(GLOB PLYNTH_STAIR_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/stairs/types/*.cpp)
if(PLYNTH_STAIR_SOURCES)
    add_library(plynth_stair_types OBJECT ${PLYNTH_STAIR_SOURCES})
    target_include_directories(plynth_stair_types PRIVATE include src)
    target_compile_features(plynth_stair_types PUBLIC cxx_std_20)
    target_link_libraries(plynth_stair_types PRIVATE nlohmann_json::nlohmann_json Clipper2::Clipper2)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_stair_types>)
endif()

file(GLOB PLYNTH_ROOF_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/roofs/types/*.cpp)
if(PLYNTH_ROOF_SOURCES)
    add_library(plynth_roof_types OBJECT ${PLYNTH_ROOF_SOURCES})
    target_include_directories(plynth_roof_types PRIVATE include src)
    target_compile_features(plynth_roof_types PUBLIC cxx_std_20)
    target_link_libraries(plynth_roof_types PRIVATE nlohmann_json::nlohmann_json Clipper2::Clipper2)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_roof_types>)
endif()

# Part makers (BuildParts.h) register themselves the same way: one file each in src/parts/makers/.
file(GLOB PLYNTH_PART_MAKER_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/parts/makers/*.cpp)
if(PLYNTH_PART_MAKER_SOURCES)
    add_library(plynth_part_makers OBJECT ${PLYNTH_PART_MAKER_SOURCES})
    target_include_directories(plynth_part_makers PRIVATE include src)
    target_compile_features(plynth_part_makers PUBLIC cxx_std_20)
    target_link_libraries(plynth_part_makers PRIVATE nlohmann_json::nlohmann_json Clipper2::Clipper2)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_part_makers>)
endif()

# Part asset hosts (PartAssets.h) register themselves the same way: one file each in src/parts/hosts/.
file(GLOB PLYNTH_PART_ASSET_HOST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/parts/hosts/*.cpp)
if(PLYNTH_PART_ASSET_HOST_SOURCES)
    add_library(plynth_part_asset_hosts OBJECT ${PLYNTH_PART_ASSET_HOST_SOURCES})
    target_include_directories(plynth_part_asset_hosts PRIVATE include src)
    target_compile_features(plynth_part_asset_hosts PUBLIC cxx_std_20)
    target_link_libraries(plynth_part_asset_hosts PRIVATE nlohmann_json::nlohmann_json Clipper2::Clipper2)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_part_asset_hosts>)
endif()

# Bay shapes (BayWindows.h) register themselves the same way: one file each in src/bays/shapes/.
file(GLOB PLYNTH_BAY_SHAPE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/bays/shapes/*.cpp)
if(PLYNTH_BAY_SHAPE_SOURCES)
    add_library(plynth_bay_shapes OBJECT ${PLYNTH_BAY_SHAPE_SOURCES})
    target_include_directories(plynth_bay_shapes PRIVATE include src)
    target_compile_features(plynth_bay_shapes PUBLIC cxx_std_20)
    target_link_libraries(plynth_bay_shapes PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_bay_shapes>)
endif()

# Shell types (Shells.h) register themselves the same way: one file each in src/shells/types/.
file(GLOB PLYNTH_SHELL_TYPE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/shells/types/*.cpp)
if(PLYNTH_SHELL_TYPE_SOURCES)
    add_library(plynth_shell_types OBJECT ${PLYNTH_SHELL_TYPE_SOURCES})
    target_include_directories(plynth_shell_types PRIVATE include src)
    target_compile_features(plynth_shell_types PUBLIC cxx_std_20)
    target_link_libraries(plynth_shell_types PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_shell_types>)
endif()

# Quality targets (QualityTargets.h) register themselves the same way: one file each in src/quality/targets/.
file(GLOB PLYNTH_QUALITY_TARGET_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/quality/targets/*.cpp)
if(PLYNTH_QUALITY_TARGET_SOURCES)
    add_library(plynth_quality_targets OBJECT ${PLYNTH_QUALITY_TARGET_SOURCES})
    target_include_directories(plynth_quality_targets PRIVATE include src)
    target_compile_features(plynth_quality_targets PUBLIC cxx_std_20)
    target_link_libraries(plynth_quality_targets PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_quality_targets>)
endif()

# Column shapes (Columns.h) register themselves the same way: one file each in src/columns/shapes/.
file(GLOB PLYNTH_COLUMN_SHAPE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/columns/shapes/*.cpp)
if(PLYNTH_COLUMN_SHAPE_SOURCES)
    add_library(plynth_column_shapes OBJECT ${PLYNTH_COLUMN_SHAPE_SOURCES})
    target_include_directories(plynth_column_shapes PRIVATE include src)
    target_compile_features(plynth_column_shapes PUBLIC cxx_std_20)
    target_link_libraries(plynth_column_shapes PRIVATE nlohmann_json::nlohmann_json Clipper2::Clipper2)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_column_shapes>)
endif()

# Railing styles (Railings.h) register themselves the same way: one file each in src/railings/styles/.
file(GLOB PLYNTH_RAILING_STYLE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/railings/styles/*.cpp)
if(PLYNTH_RAILING_STYLE_SOURCES)
    add_library(plynth_railing_styles OBJECT ${PLYNTH_RAILING_STYLE_SOURCES})
    target_include_directories(plynth_railing_styles PRIVATE include src)
    target_compile_features(plynth_railing_styles PUBLIC cxx_std_20)
    target_link_libraries(plynth_railing_styles PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_railing_styles>)
endif()

# Awning styles (Awnings.h) register themselves the same way: one file each in src/awnings/styles/.
file(GLOB PLYNTH_AWNING_STYLE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/awnings/styles/*.cpp)
if(PLYNTH_AWNING_STYLE_SOURCES)
    add_library(plynth_awning_styles OBJECT ${PLYNTH_AWNING_STYLE_SOURCES})
    target_include_directories(plynth_awning_styles PRIVATE include src)
    target_compile_features(plynth_awning_styles PUBLIC cxx_std_20)
    target_link_libraries(plynth_awning_styles PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_awning_styles>)
endif()

# Opening fills (Facade.h) register themselves the same way: one file each in src/fills/.
file(GLOB PLYNTH_FILL_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/fills/*.cpp)
if(PLYNTH_FILL_SOURCES)
    add_library(plynth_opening_fills OBJECT ${PLYNTH_FILL_SOURCES})
    target_include_directories(plynth_opening_fills PRIVATE include src)
    target_compile_features(plynth_opening_fills PUBLIC cxx_std_20)
    target_link_libraries(plynth_opening_fills PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_opening_fills>)
endif()

# Jali patterns (JaliPatterns.h) register themselves the same way: one file each in src/jali/patterns/.
file(GLOB PLYNTH_JALI_PATTERN_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/jali/patterns/*.cpp)
if(PLYNTH_JALI_PATTERN_SOURCES)
    add_library(plynth_jali_patterns OBJECT ${PLYNTH_JALI_PATTERN_SOURCES})
    target_include_directories(plynth_jali_patterns PRIVATE include src)
    target_compile_features(plynth_jali_patterns PUBLIC cxx_std_20)
    target_link_libraries(plynth_jali_patterns PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_jali_patterns>)
endif()

# Decal library entries and placement rules (Decals.h) register themselves the same way: one file each in
# src/decals/entries/ and src/decals/rules/.
file(GLOB PLYNTH_DECAL_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/decals/entries/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/decals/rules/*.cpp)
if(PLYNTH_DECAL_SOURCES)
    add_library(plynth_decals OBJECT ${PLYNTH_DECAL_SOURCES})
    target_include_directories(plynth_decals PRIVATE include src)
    target_compile_features(plynth_decals PUBLIC cxx_std_20)
    target_link_libraries(plynth_decals PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_decals>)
endif()

# Exporters register themselves the same way, so they are built as an object library too.
file(GLOB PLYNTH_EXPORTER_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/exporters/*.cpp)
if(PLYNTH_EXPORTER_SOURCES)
    add_library(plynth_exporters OBJECT ${PLYNTH_EXPORTER_SOURCES})
    target_include_directories(plynth_exporters PRIVATE include src)
    target_compile_features(plynth_exporters PUBLIC cxx_std_20)
    plynth_use_pch(plynth_exporters PchCore.h)
    target_link_libraries(plynth_exporters PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_exporters>)
endif()

# Plan sheet formats (PlanSheet.h) register themselves the same way, so they are built as an object library too.
file(GLOB PLYNTH_SHEET_FORMAT_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/sheets/*.cpp)
if(PLYNTH_SHEET_FORMAT_SOURCES)
    add_library(plynth_sheet_formats OBJECT ${PLYNTH_SHEET_FORMAT_SOURCES})
    target_include_directories(plynth_sheet_formats PRIVATE include src)
    target_compile_features(plynth_sheet_formats PUBLIC cxx_std_20)
    target_link_libraries(plynth_sheet_formats PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_sheet_formats>)
endif()

# Engine links register themselves the same way, so they are built as an object library too.
file(GLOB PLYNTH_ENGINE_LINK_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/links/engines/*.cpp)
if(PLYNTH_ENGINE_LINK_SOURCES)
    add_library(plynth_engine_links OBJECT ${PLYNTH_ENGINE_LINK_SOURCES})
    target_include_directories(plynth_engine_links PRIVATE include src)
    target_compile_features(plynth_engine_links PUBLIC cxx_std_20)
    target_link_libraries(plynth_engine_links PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_engine_links>)
endif()

# Trim profiles register themselves the same way, so they are an object library too.
file(GLOB PLYNTH_PROFILE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/trim/profiles/*.cpp)
if(PLYNTH_PROFILE_SOURCES)
    add_library(plynth_trim_profiles OBJECT ${PLYNTH_PROFILE_SOURCES})
    target_include_directories(plynth_trim_profiles PRIVATE include src)
    target_compile_features(plynth_trim_profiles PUBLIC cxx_std_20)
    target_link_libraries(plynth_trim_profiles PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_trim_profiles>)
endif()

# Furnish presets (Furnish.h) register themselves the same way: one file each in src/furnish/presets/.
file(GLOB PLYNTH_FURNISH_PRESET_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/furnish/presets/*.cpp)
if(PLYNTH_FURNISH_PRESET_SOURCES)
    add_library(plynth_furnish_presets OBJECT ${PLYNTH_FURNISH_PRESET_SOURCES})
    target_include_directories(plynth_furnish_presets PRIVATE include src)
    target_compile_features(plynth_furnish_presets PUBLIC cxx_std_20)
    target_link_libraries(plynth_furnish_presets PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_furnish_presets>)
endif()

# Roof coverings (RoofCoverings.h) register themselves the same way: one file each in src/roofs/coverings/.
file(GLOB PLYNTH_ROOF_COVERING_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/roofs/coverings/*.cpp)
if(PLYNTH_ROOF_COVERING_SOURCES)
    add_library(plynth_roof_coverings OBJECT ${PLYNTH_ROOF_COVERING_SOURCES})
    target_include_directories(plynth_roof_coverings PRIVATE include src)
    target_compile_features(plynth_roof_coverings PUBLIC cxx_std_20)
    target_link_libraries(plynth_roof_coverings PRIVATE nlohmann_json::nlohmann_json Clipper2::Clipper2)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_roof_coverings>)
endif()

# Half-timber patterns (HalfTimber.h) register themselves the same way: one file each in src/walls/timber/.
file(GLOB PLYNTH_TIMBER_PATTERN_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/walls/timber/*.cpp)
if(PLYNTH_TIMBER_PATTERN_SOURCES)
    add_library(plynth_timber_patterns OBJECT ${PLYNTH_TIMBER_PATTERN_SOURCES})
    target_include_directories(plynth_timber_patterns PRIVATE include src)
    target_compile_features(plynth_timber_patterns PUBLIC cxx_std_20)
    target_link_libraries(plynth_timber_patterns PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_timber_patterns>)
endif()

# Log profiles and notches (LogWalls.h) register themselves the same way: one file each in src/walls/logs/.
file(GLOB PLYNTH_LOG_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/walls/logs/*.cpp)
if(PLYNTH_LOG_SOURCES)
    add_library(plynth_log_parts OBJECT ${PLYNTH_LOG_SOURCES})
    target_include_directories(plynth_log_parts PRIVATE include src)
    target_compile_features(plynth_log_parts PUBLIC cxx_std_20)
    target_link_libraries(plynth_log_parts PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_log_parts>)
endif()

# False ceiling styles (FalseCeilings.h) register themselves the same way: one file each in src/ceilings/.
file(GLOB PLYNTH_FALSE_CEILING_STYLE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/ceilings/*.cpp)
if(PLYNTH_FALSE_CEILING_STYLE_SOURCES)
    add_library(plynth_false_ceiling_styles OBJECT ${PLYNTH_FALSE_CEILING_STYLE_SOURCES})
    target_include_directories(plynth_false_ceiling_styles PRIVATE include src)
    target_compile_features(plynth_false_ceiling_styles PUBLIC cxx_std_20)
    target_link_libraries(plynth_false_ceiling_styles PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_false_ceiling_styles>)
endif()

# Light fixture types (LightFixtures.h) and light plan rules (LightPlan.h) register themselves the same way: one file each in
# src/lightplan/fixtures/ and src/lightplan/rules/.
file(GLOB PLYNTH_LIGHT_FIXTURE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/lightplan/fixtures/*.cpp)
if(PLYNTH_LIGHT_FIXTURE_SOURCES)
    add_library(plynth_light_fixtures OBJECT ${PLYNTH_LIGHT_FIXTURE_SOURCES})
    target_include_directories(plynth_light_fixtures PRIVATE include src)
    target_compile_features(plynth_light_fixtures PUBLIC cxx_std_20)
    target_link_libraries(plynth_light_fixtures PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_light_fixtures>)
endif()

file(GLOB PLYNTH_LIGHT_RULE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/lightplan/rules/*.cpp)
if(PLYNTH_LIGHT_RULE_SOURCES)
    add_library(plynth_light_rules OBJECT ${PLYNTH_LIGHT_RULE_SOURCES})
    target_include_directories(plynth_light_rules PRIVATE include src)
    target_compile_features(plynth_light_rules PUBLIC cxx_std_20)
    target_link_libraries(plynth_light_rules PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_light_rules>)
endif()

# Ceiling fixture kinds (CeilingFixtures.h) register themselves the same way: one file each in src/ceilings/fixtures/.
file(GLOB PLYNTH_FIXTURE_KIND_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/ceilings/fixtures/*.cpp)
if(PLYNTH_FIXTURE_KIND_SOURCES)
    add_library(plynth_fixture_kinds OBJECT ${PLYNTH_FIXTURE_KIND_SOURCES})
    target_include_directories(plynth_fixture_kinds PRIVATE include src)
    target_compile_features(plynth_fixture_kinds PUBLIC cxx_std_20)
    target_link_libraries(plynth_fixture_kinds PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_fixture_kinds>)
endif()

# Export file formats (ExportFormat.h) register themselves the same way: one file each in src/exportformats/.
file(GLOB PLYNTH_EXPORT_FORMAT_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/exportformats/*.cpp)
if(PLYNTH_EXPORT_FORMAT_SOURCES)
    add_library(plynth_export_formats OBJECT ${PLYNTH_EXPORT_FORMAT_SOURCES})
    target_include_directories(plynth_export_formats PRIVATE include src)
    target_compile_features(plynth_export_formats PUBLIC cxx_std_20)
    target_link_libraries(plynth_export_formats PRIVATE nlohmann_json::nlohmann_json)
    target_sources(plynth_core INTERFACE $<TARGET_OBJECTS:plynth_export_formats>)
endif()
if(WIN32)
    target_sources(plynth_core PRIVATE src/CrashReport_win.cpp)
endif()
