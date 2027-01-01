#include "motor_site.hpp"
#include "spark3d/services/motors/thrustcurve.hpp"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>

#include <gtest/gtest.h>

namespace {

using namespace spark3d::services::motors;
using spark3d::test::kMotorDownload;
using spark3d::test::kMotorSearch;
using spark3d::test::MotorSite;

/// Handles events until `done` or for 10 seconds.
template <typename Done>
bool WaitFor(Done&& done) {
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < 10000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

TEST(MotorLookup, ReadsWhatTheUserTypes) {
    const auto query = ReadQuery("Estes  c6-5");
    ASSERT_TRUE(query);
    EXPECT_EQ(query->name, "C6");
    EXPECT_EQ(query->words, std::vector<std::string>{"estes"});
    EXPECT_EQ(ReadQuery("H128W-14A")->name, "H128");
    EXPECT_EQ(ReadQuery("1/2a3")->name, "1/2A3");
    EXPECT_EQ(ReadQuery("aerotech h")->impulseClass, "H");
    EXPECT_EQ(ReadQuery("1/4A")->impulseClass, "A");
    EXPECT_FALSE(ReadQuery("Estes"));
    EXPECT_FALSE(ReadQuery("  "));
    EXPECT_FALSE(ReadQuery("1/3A3"));
}

TEST(MotorLookup, ListsMotorsWithAThrustCurve) {
    const auto all = ReadSearch(kMotorSearch, *ReadQuery("C6"));
    EXPECT_TRUE(all.error.empty());
    ASSERT_EQ(all.motors.size(), 3U);
    const auto& first = all.motors[0];
    EXPECT_EQ(first.id, "a1");
    EXPECT_EQ(first.motor.name, "C6");
    EXPECT_EQ(first.motor.manufacturer, "TestCo");
    EXPECT_DOUBLE_EQ(first.motor.diameter, 0.018);
    EXPECT_DOUBLE_EQ(first.motor.totalMass, 0.024);
    EXPECT_EQ(first.motor.delays, (std::vector<double>{0.0, 3.0, 5.0, 7.0}));
    EXPECT_TRUE(first.isSold);
    EXPECT_FALSE(all.motors[1].isSold);
    EXPECT_EQ(ReadSearch(kMotorSearch, *ReadQuery("other C6")).motors.size(), 1U);
}

TEST(MotorLookup, TakesTheFirstUsableThrustCurve) {
    const auto listed = ReadSearch(kMotorSearch, *ReadQuery("C6")).motors[0];
    const auto found = ReadDownload(kMotorDownload, listed);
    ASSERT_TRUE(found.motor) << found.error;
    EXPECT_DOUBLE_EQ(found.motor->PeakThrust(), 12.0);
    EXPECT_DOUBLE_EQ(found.motor->BurnTime(), 1.8);
    EXPECT_EQ(found.motor->curve.front().time, 0.0);
    EXPECT_EQ(found.motor->ImpulseClass(), "C");
}

TEST(MotorLookup, BadAnswersAreReported) {
    const auto query = *ReadQuery("C6");
    const auto listed = ReadSearch(kMotorSearch, query).motors[0];
    for (const char* text : {"", "[]", "<html>", "{\"results\": 3}", "{\"results\": [3, null, {}]}",
                             "{\"results\": [{\"samples\": [{\"time\": \"x\", \"thrust\": 1}]}]}"}) {
        EXPECT_TRUE(ReadSearch(text, query).motors.empty()) << text;
        const auto found = ReadDownload(text, listed);
        EXPECT_FALSE(found.motor) << text;
        EXPECT_FALSE(found.error.empty()) << text;
    }
    EXPECT_NE(ReadSearch("{\"error\": \"Unknown class\"}", query).error.find("Unknown class"), std::string::npos);
}

TEST(MotorLookup, SearchesAndDownloadsWithoutHurry) {
    MotorSite site;
    ThrustCurveClient client(site.Address());
    std::optional<MotorList> list;
    client.Search(*ReadQuery("testco C6"), [&](MotorList l) { list = std::move(l); });
    ASSERT_TRUE(WaitFor([&] { return list.has_value(); }));
    ASSERT_EQ(list->motors.size(), 1U) << list->error;
    ASSERT_EQ(site.requests.size(), 1U);
    EXPECT_NE(site.requests[0].find("GET /api/v1/search.json?commonName=C6&maxResults=0 "), std::string::npos) << site.requests[0];
    EXPECT_NE(site.requests[0].find("User-Agent: Spark Designer\r\n"), std::string::npos) << site.requests[0];

    QElapsedTimer timer;
    timer.start();
    std::optional<FoundMotor> found;
    client.Download(list->motors[0], [&](FoundMotor f) { found = std::move(f); });
    ASSERT_TRUE(WaitFor([&] { return found.has_value(); }));
    EXPECT_TRUE(found->motor) << found->error;
    EXPECT_GT(timer.elapsed(), 800); // One request a second at most
    EXPECT_NE(site.requests[1].find("motorId=a1"), std::string::npos) << site.requests[1];

    list.reset(); // The same search again is answered from memory.
    client.Search(*ReadQuery("C6"), [&](MotorList l) { list = std::move(l); });
    ASSERT_TRUE(WaitFor([&] { return list.has_value(); }));
    EXPECT_EQ(list->motors.size(), 3U);
    EXPECT_EQ(site.requests.size(), 2U);
}

TEST(MotorLookup, ReportsABusyOrMissingSite) {
    MotorSite busy(429);
    std::optional<MotorList> list;
    const auto keep = [&](MotorList l) { list = std::move(l); };
    ThrustCurveClient first(busy.Address());
    first.Search(*ReadQuery("C6"), keep);
    ASSERT_TRUE(WaitFor([&] { return list.has_value(); }));
    EXPECT_NE(list->error.find("too many requests"), std::string::npos) << list->error;

    list.reset();
    ThrustCurveClient second(QUrl("http://127.0.0.1:1/"));
    second.Search(*ReadQuery("C6"), keep);
    ASSERT_TRUE(WaitFor([&] { return list.has_value(); }));
    EXPECT_NE(list->error.find("can't be reached"), std::string::npos) << list->error;
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
