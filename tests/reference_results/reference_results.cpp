#include "reference_results.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <utility>

namespace spark3d::tests {
namespace {

std::string Setting(const char* name) {
#ifdef _MSC_VER
#pragma warning(suppress : 4996) // Nothing here changes the environment meanwhile.
#endif
    const char* value = std::getenv(name);
    return value != nullptr ? value : "";
}

} // namespace

ReferenceResults::ReferenceResults(std::string name, double tolerance)
    : name_(std::move(name)),
      tolerance_(tolerance),
      writes_(Setting("SPARK3D_REFERENCE_RESULTS") == "write"),
      exact_(Setting("SPARK3D_REFERENCE_RESULTS") == "exact") {
    if (!writes_) {
        Read();
    }
}

ReferenceResults::~ReferenceResults() {
    if (::testing::Test::HasFatalFailure() || ::testing::Test::IsSkipped()) {
        return; // The test ended before it came to the others.
    }
    if (writes_) {
        Write();
        return;
    }
    for (const auto& [what, value] : saved_) {
        EXPECT_TRUE(now_.contains(what)) << name_ << ": " << what << " is saved as " << value << ", but was not calculated";
    }
}

void ReferenceResults::Check(const std::string& what, double now, double nothing) {
    EXPECT_TRUE(std::isfinite(now)) << name_ << ": " << what;
    EXPECT_TRUE(now_.emplace(what, now).second) << name_ << ": " << what << " comes twice";
    if (writes_) {
        return;
    }
    const auto before = saved_.find(what);
    if (before == saved_.end()) {
        ADD_FAILURE() << name_ << ": " << what << " is " << now << ", but nothing is saved for it";
        return;
    }
    const double allowed = exact_ ? 0.0 : std::max(nothing, tolerance_ * std::abs(before->second));
    EXPECT_NEAR(now, before->second, allowed) << name_ << ": " << what << " has changed";
}

std::string ReferenceResults::File() const {
    const std::string other = Setting("SPARK3D_REFERENCE_FOLDER");
    return (std::filesystem::path(other.empty() ? SPARK3D_REFERENCE_FOLDER : other) / (name_ + ".json")).string();
}

void ReferenceResults::Read() {
    std::ifstream in(File(), std::ios::binary);
    const auto json = nlohmann::json::parse(in, nullptr, false);
    if (!json.is_object()) {
        ADD_FAILURE() << "Cannot read " << File();
        return;
    }
    for (const auto& [what, value] : json.items()) {
        saved_[what] = value.get<double>();
    }
}

void ReferenceResults::Write() const {
    std::ofstream out(File(), std::ios::binary);
    out << nlohmann::json(now_).dump(2) << "\n";
    EXPECT_TRUE(out.good()) << "Cannot write " << File();
}

} // namespace spark3d::tests
