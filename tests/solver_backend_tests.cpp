#include "spark3d/solvers/solver_backend.hpp"

#include <gtest/gtest.h>

#include <filesystem>

namespace {

using namespace spark3d::solvers;

/// Calculates nothing. It only shows that the registry passes a job on as it is.
class Listener final : public ISolverBackend {
public:
    explicit Listener(std::string id) : id_(std::move(id)) {}
    [[nodiscard]] std::string_view Id() const noexcept override { return id_; }
    [[nodiscard]] std::string_view Name() const noexcept override { return "Listener"; }
    [[nodiscard]] bool IsInstalled() const override { return true; }
    [[nodiscard]] SolverRunResult Run(const SolverJob& job) const override {
        SolverRunResult result;
        result.logText = id_ + " got " + job.name;
        result.cancelled = job.cancelToken && job.cancelToken->load();
        if (job.onLogLine) {
            job.onLogLine(result.logText);
        }
        return result;
    }

private:
    std::string id_;
};

TEST(SolverRegistryTest, KnowsCalculixAndOpenFoam) {
    const auto& all = SolverRegistry::Standard();
    ASSERT_EQ(all.All().size(), 2U);
    ASSERT_NE(all.Find(kCalculixId), nullptr);
    ASSERT_NE(all.Find(kOpenFoamId), nullptr);
    EXPECT_EQ(all.Find(kCalculixId)->Name(), "CalculiX");
    EXPECT_EQ(all.Find("nastran"), nullptr);
}

TEST(SolverRegistryTest, PassesAJobToTheSolverWithItsId) {
    SolverRegistry registry;
    EXPECT_TRUE(registry.Add(std::make_unique<Listener>("a")));
    EXPECT_TRUE(registry.Add(std::make_unique<Listener>("b")));
    EXPECT_FALSE(registry.Add(std::make_unique<Listener>("a"))) << "an ID stands for one solver";
    EXPECT_FALSE(registry.Add(nullptr));

    std::string line;
    std::atomic<bool> cancel{true};
    SolverJob job;
    job.name = "plate";
    job.onLogLine = [&line](const std::string& text) { line = text; };
    job.cancelToken = &cancel;
    EXPECT_TRUE(registry.Run("b", job).cancelled);
    EXPECT_EQ(line, "b got plate");
}

TEST(SolverRegistryTest, SaysThatASolverIsUnknown) {
    const auto result = SolverRegistry::Standard().Run("nastran", {});
    EXPECT_FALSE(result.ok);
    EXPECT_NE(result.error.find("nastran"), std::string::npos) << result.error;
}

TEST(SolverRegistryTest, AProgramThatIsNotThereFailsWithAReason) {
    SolverJob job;
    job.name = "plate";
    job.workDir = std::filesystem::temp_directory_path();
    job.executable = job.workDir / "spark3d-no-such-solver" / "ccx";
    const auto result = SolverRegistry::Standard().Run(kCalculixId, job);
    EXPECT_FALSE(result.ok);
    EXPECT_FALSE(result.cancelled);
    EXPECT_FALSE(result.error.empty());
}

} // namespace
