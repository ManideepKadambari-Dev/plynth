#include "plynth/core/native/NativeBuild.h"
#include "plynth/core/native/NativeChecks.h"

namespace plynth {

namespace {

// Runs the quality checks on the finished scene and files what they find as build problems. The export reads the
// full answers from runNativeQualityChecks; this step never stops the export.
class ChecksStep final : public NativeStep {
public:
    std::string_view id() const override { return "checks"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 900; }

    Status run(NativeBuildContext& context) const override {
        NativeCheckParams params;
        params.lightmapUvs = context.input && context.input->lightmapUvs;
        for (const auto& result : runNativeQualityChecks(context.scene, params)) {
            if (result.status != QualityStatus::Fail && result.status != QualityStatus::Warning)
                continue;
            for (const auto& finding : result.findings) {
                BuildProblem problem;
                problem.code = "quality_" + result.id;
                problem.severity = result.status == QualityStatus::Fail ? BuildSeverity::Error : BuildSeverity::Warning;
                problem.message = finding.message;
                problem.object = finding.planId;
                problem.step = std::string(id());
                context.problems.push_back(std::move(problem));
            }
        }
        return Status{};
    }
};

const NativeStepRegistrar registrar(std::make_unique<ChecksStep>());

}

}
