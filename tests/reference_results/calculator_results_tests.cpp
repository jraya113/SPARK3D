#include "reference_results.hpp"

#include "spark3d/calculators/calculators.hpp"

#include <gtest/gtest.h>

#include <map>
#include <string>

namespace {

using namespace spark3d::calculators;

TEST(ReferenceResultsTest, CalculatorsWithTheirUsualValues) {
    spark3d::tests::ReferenceResults saved("calculators");
    for (const auto& calculator : Calculators()) {
        const auto answer = Calculate(calculator, UsualValues(calculator));
        ASSERT_TRUE(answer) << calculator.id << ": " << answer.error;
        std::map<std::string, int> times; // Some labels come more than once
        for (const auto& output : answer.value.outputs) {
            if (output.text.empty()) {
                const int time = ++times[output.label];
                saved.Check(calculator.id + ": " + output.label + (time > 1 ? " " + std::to_string(time) : ""), output.value);
            }
        }
    }
}

} // namespace
