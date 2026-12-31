find_package(Catch2 CONFIG REQUIRED)
find_package(nlohmann_json_schema_validator CONFIG REQUIRED)
include(Catch)

add_executable(plynth_cli_tests
    CliTests.cpp
    ProjectCliTests.cpp
    SessionCliTests.cpp
    ConcurrentEditCliTests.cpp
    WallCliTests.cpp
    RoomCliTests.cpp
    DetectCliTests.cpp
    OpeningCliTests.cpp
    CurvedCliTests.cpp
    OpeningEditCliTests.cpp
    OpeningFitCliTests.cpp
    SettingsCliTests.cpp
    UpdateCliTests.cpp
    AssetCliTests.cpp
    AssetOrientCliTests.cpp
    AssetMountCliTests.cpp
    LampCliTests.cpp
    SourceNotesCliTests.cpp
    LibraryCliTests.cpp
    DoctorCliTests.cpp
    ImportCliTests.cpp
    ItemCliTests.cpp
    GeneratorCliTests.cpp
    GeneratorBuildCliTests.cpp
    BuildCliTests.cpp
    FloorCliTests.cpp
    StairCliTests.cpp
    StairAssetCliTests.cpp
    PartAssetCliTests.cpp
    DeckCliTests.cpp
    RailingCliTests.cpp
    BasementCliTests.cpp
    RoofCliTests.cpp
    CanopyCliTests.cpp
    SlatScreenCliTests.cpp
    ColumnCliTests.cpp
    AwningCliTests.cpp
    RuinCliTests.cpp
    ShapeCliTests.cpp
    BelowGroundCliTests.cpp
    FacadeTrimCliTests.cpp
    PergolaCliTests.cpp
    StairCoreCliTests.cpp
    CurtainLiftCliTests.cpp
    FlatCliTests.cpp
    ItemLookCliTests.cpp
    PlanToolsCliTests.cpp
    DetectSymbolsCliTests.cpp
    DormerCliTests.cpp
    ExportCliTests.cpp
    BudgetChoiceCliTests.cpp
    ExportBudgetCliTests.cpp
    QualityCliTests.cpp
    ExportRoomsCliTests.cpp
    ExportSheetsCliTests.cpp
    ExportGroupsCliTests.cpp
    MaterialCliTests.cpp
    MaterialCatalogCliTests.cpp
    MaterialImportCliTests.cpp
    StoreImportCliTests.cpp
    StoreFailureCliTests.cpp
    StoreSourceCliTests.cpp
    BlenderOptionCliTests.cpp
    BlenderGetCliTests.cpp
    RecentCliTests.cpp
    EnvironmentCliTests.cpp
    ErrorListTests.cpp
    RenderCliTests.cpp
    RenderProcessTests.cpp
    PlanRenderCliTests.cpp
    SheetCliTests.cpp
    GapCliTests.cpp
    PackCliTests.cpp
    SessionKeeperTests.cpp
    WholeCliTests.cpp
    GuideTests.cpp
    GuideCliTests.cpp
    AgentGuideCliTests.cpp
    IdCliTests.cpp
    FormatCliTests.cpp
    LightCliTests.cpp
    LightPlanCliTests.cpp
    LightStripCliTests.cpp
    LightingCliTests.cpp
    LookCliTests.cpp
    SiteCliTests.cpp
    TrimCliTests.cpp
    DetailCliTests.cpp
    FacadeCliTests.cpp
    FinishCliTests.cpp
    VariationCliTests.cpp
    GameplayCliTests.cpp
    LinkCliTests.cpp
    TowerCliTests.cpp
    BayWindowCliTests.cpp
    CornerWindowCliTests.cpp
    SurfaceCliTests.cpp
    ObjectsCliTests.cpp
    RoofCoveringCliTests.cpp
    WallFinishCliTests.cpp
    InteriorCliTests.cpp
    InteriorStyleCliTests.cpp
    StyleCliTests.cpp
    ExportFormatCliTests.cpp
    NativeEngineCliTests.cpp
    LighterCliTests.cpp
    ExportOptionsCliTests.cpp
    IdTestListener.cpp
    TestSetup.cpp
    TestSupport.cpp
)
target_link_libraries(plynth_cli_tests PRIVATE plynth::cli Catch2::Catch2WithMain
    nlohmann_json::nlohmann_json nlohmann_json_schema_validator::validator)
plynth_use_pch(plynth_cli_tests PchTests.h)
target_compile_definitions(plynth_cli_tests PRIVATE
    PLYNTH_EXPECTED_VERSION="${PROJECT_VERSION}"
    PLYNTH_SCHEMA_DIR="${PROJECT_SOURCE_DIR}/schema"
    PLYNTH_TEST_GENERATORS="${PROJECT_SOURCE_DIR}/tests/core/data/generators"
    PLYNTH_SAMPLES_DIR="${PROJECT_SOURCE_DIR}/samples"
    PLYNTH_SAMPLE_PLAN="${PROJECT_SOURCE_DIR}/samples/plans/apartment-01.png"
    PLYNTH_SAMPLE_CHAIR_FOLDER="${PROJECT_SOURCE_DIR}/samples/models/chair"
    PLYNTH_RENDER_FIXTURES="${PROJECT_SOURCE_DIR}/tests/data/render"
    PLYNTH_FORMATS_DIR="${PROJECT_SOURCE_DIR}/tests/data/formats"
    PLYNTH_DOCS_DIR="${PROJECT_SOURCE_DIR}/docs"
    PLYNTH_BLENDER_DOWNLOAD_DATA="${PROJECT_SOURCE_DIR}/tests/core/data/blender-download"
    PLYNTH_FAKE_BLENDER="$<TARGET_FILE:plynth_fake_blender>"
    PLYNTH_LEAKY_BLENDER="$<TARGET_FILE:plynth_leaky_blender>")
add_dependencies(plynth_cli_tests plynth_fake_blender plynth_leaky_blender)

# Release programs no longer know the source tree, so the tests name the Blender scripts folder themselves.
# Fewer cases a batch than for core, since many cases here start programs and take seconds each.
set(PLYNTH_CLI_TEST_SHARDS 16)
plynth_add_catch_tests(plynth_cli_tests SHARDS ${PLYNTH_CLI_TEST_SHARDS}
    PROPERTIES ENVIRONMENT_MODIFICATION "PLYNTH_BLENDER_SCRIPTS=set:${PROJECT_SOURCE_DIR}/blender")
