#include "spark3d/generators/bar_nesting.hpp"

#include <gtest/gtest.h>

#include <map>

namespace {

using namespace spark3d::generators;

BarPiece Piece(double length, int quantity, int item = 0, const std::string& section = "SHS 40x40x3") {
    return {section, length, quantity, item};
}

int Bars(const BarPlan& plan) {
    int count = 0;
    for (const auto& bar : plan.bars) {
        count += bar.count;
    }
    return count;
}

/// Every piece is cut once, and each bar is long enough for what is cut from it.
void ExpectSound(const std::vector<BarPiece>& pieces, const BarStock& stock, const BarPlan& plan) {
    std::map<int, int> wanted;
    for (const auto& piece : pieces) {
        wanted[piece.item] += piece.quantity;
    }
    for (const auto& piece : plan.tooLong) {
        wanted[piece.item] -= piece.quantity;
    }
    for (const auto& bar : plan.bars) {
        double used = stock.trim > 0.0 ? stock.trim + stock.blade : 0.0;
        int count = 0;
        for (const auto& piece : bar.pieces) {
            EXPECT_EQ(piece.section, bar.section);
            wanted[piece.item] -= piece.quantity * bar.count;
            used += piece.quantity * piece.length;
            count += piece.quantity;
        }
        used += (count - 1) * stock.blade;
        EXPECT_LE(used, bar.length + 1.0e-6);
        EXPECT_NEAR(bar.left, std::max(0.0, bar.length - used - stock.blade), 1.0e-6);
    }
    for (const auto& [item, missing] : wanted) {
        EXPECT_EQ(missing, 0) << "item " << item;
    }
}

} // namespace

TEST(BarNestingTest, EachCutTakesTheWidthOfTheBlade) {
    BarStock stock;
    const std::vector<BarPiece> pieces{Piece(1000.0, 6)};
    auto plan = NestBars(pieces, stock);
    ExpectSound(pieces, stock, plan);
    EXPECT_EQ(Bars(plan), 2) << "Six pieces of a sixth of the bar leave no room for the blade";
    stock.blade = 0.0;
    plan = NestBars(pieces, stock);
    ExpectSound(pieces, stock, plan);
    EXPECT_EQ(Bars(plan), 1);
    EXPECT_DOUBLE_EQ(plan.bars.at(0).left, 0.0);
}

TEST(BarNestingTest, NoCutIsNeededWhereTheBarEnds) {
    BarStock stock;
    const std::vector<BarPiece> pieces{Piece(2998.5, 2)};
    const auto plan = NestBars(pieces, stock); // 2 x 2998.5 + 3 = 6000
    ExpectSound(pieces, stock, plan);
    ASSERT_EQ(Bars(plan), 1);
    EXPECT_NEAR(plan.bars[0].left, 0.0, 1.0e-9);
    EXPECT_EQ(Bars(NestBars({Piece(6000.0, 1)}, stock)), 1);
}

TEST(BarNestingTest, TheEndOfABarCanBeTrimmed) {
    BarStock stock;
    stock.trim = 10.0;
    const std::vector<BarPiece> pieces{Piece(6000.0, 1, 1), Piece(5987.0, 1, 2)};
    const auto plan = NestBars(pieces, stock);
    ExpectSound(pieces, stock, plan);
    EXPECT_EQ(Bars(plan), 1);
    ASSERT_EQ(plan.tooLong.size(), 1U);
    EXPECT_EQ(plan.tooLong[0].item, 1);
}

TEST(BarNestingTest, FullBarsNeedFewerThanTheLongestFirst) {
    BarStock stock;
    stock.length = 100.0;
    stock.blade = 0.0;
    // The longest piece first gives 40+35, 30+30+30 and 30.
    const std::vector<BarPiece> pieces{Piece(40, 1, 1), Piece(35, 1, 2), Piece(30, 4, 3)};
    const auto plan = NestBars(pieces, stock);
    ExpectSound(pieces, stock, plan);
    EXPECT_EQ(Bars(plan), 2);
}

TEST(BarNestingTest, SectionsDoNotShareBarsAndHaveTheirOwnLengths) {
    BarStock stock;
    stock.lengths["Pipe DN 50"] = 3000.0;
    const std::vector<BarPiece> pieces{Piece(1400, 2, 1), Piece(1400, 3, 2, "Pipe DN 50"), Piece(3500, 1, 3, "Pipe DN 50")};
    const auto plan = NestBars(pieces, stock);
    ExpectSound(pieces, stock, plan);
    EXPECT_EQ(plan.CountOf("SHS 40x40x3"), 1);
    EXPECT_EQ(plan.CountOf("Pipe DN 50"), 2);
    ASSERT_EQ(plan.tooLong.size(), 1U);
    EXPECT_EQ(plan.tooLong[0].item, 3);
}

TEST(BarNestingTest, EqualBarsAreOneLine) {
    const std::vector<BarPiece> pieces{Piece(1900, 30)};
    const auto plan = NestBars(pieces, {});
    ExpectSound(pieces, {}, plan);
    ASSERT_EQ(plan.bars.size(), 1U);
    EXPECT_EQ(plan.bars[0].count, 10);
    EXPECT_EQ(plan.bars[0].pieces.at(0).quantity, 3);
    EXPECT_NEAR(plan.bars[0].left, 6000.0 - 3 * 1903.0, 1.0e-9);
}

TEST(BarNestingTest, NothingToCut) {
    EXPECT_TRUE(NestBars({}, {}).bars.empty());
    EXPECT_TRUE(NestBars({Piece(0, 4), Piece(100, 0)}, {}).bars.empty());
}

TEST(BarNestingTest, ManyDifferentPiecesDoNotTakeLong) {
    std::vector<BarPiece> pieces;
    double total = 0.0;
    for (int i = 0; i < 200; ++i) {
        pieces.push_back(Piece(300.0 + (i * 7919) % 2500, 1 + i % 5, i));
        total += pieces.back().quantity * (pieces.back().length + 3.0);
    }
    const auto plan = NestBars(pieces, {});
    ExpectSound(pieces, {}, plan);
    EXPECT_LE(Bars(plan), static_cast<int>(total / 6003.0 * 1.03) + 1);
}
