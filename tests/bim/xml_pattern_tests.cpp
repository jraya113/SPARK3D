#include "xml_pattern.hpp"

#include <gtest/gtest.h>

#include <string>

using spark3d::bim_engines::XmlPattern;

namespace {

bool Fits(const std::string& pattern, const std::string& text) {
    const auto read = XmlPattern::Read(pattern);
    EXPECT_TRUE(read) << pattern;
    return read && read->Fits(text);
}

} // namespace

TEST(XmlPattern, FollowsTheRulesOfXmlSchema) {
    EXPECT_TRUE(Fits("REI (60|90|120)", "REI 90"));
    EXPECT_FALSE(Fits("REI (60|90|120)", "REI 900")); // The whole text counts.
    EXPECT_TRUE(Fits("[A-Z]{2}-[0-9]{2,3}", "AB-123"));
    EXPECT_FALSE(Fits("[A-Z]{2}-[0-9]{2,3}", "AB-1"));
    EXPECT_FALSE(Fits("[A-Z]{2}-[0-9]{2,3}", "AB-1234"));
    EXPECT_TRUE(Fits("a{2,}b?", "aaaa"));
    EXPECT_FALSE(Fits("a{2,}b?", "ab"));
    EXPECT_TRUE(Fits("", ""));
    EXPECT_TRUE(Fits("a||b", ""));
    EXPECT_TRUE(Fits("^a$", "^a$")); // Letters like all others
    EXPECT_TRUE(Fits("[^0-9-]+", "wall"));
    EXPECT_FALSE(Fits("[^0-9-]+", "a-b"));
    EXPECT_TRUE(Fits("[a-z-[aeiou]]+", "bcd"));
    EXPECT_FALSE(Fits("[a-z-[aeiou]]+", "bad"));
    EXPECT_TRUE(Fits("\\i\\c*", "Pset_WallCommon.1"));
    EXPECT_FALSE(Fits("\\i\\c*", "1Pset"));
    EXPECT_TRUE(Fits("\\w+\\s\\d\\.\\d", "T\xC3\xBCr 1.5"));
    EXPECT_FALSE(Fits("\\w+", "a_b")); // Unlike in other languages
    EXPECT_TRUE(Fits("T.r", "T\xC3\xBCr"));
    EXPECT_FALSE(Fits("a.b", "a\nb"));
    EXPECT_TRUE(Fits("(a*)*b", "aaab"));
}

TEST(XmlPattern, RefusesWhatIsNoPattern) {
    for (const char* text : {"(", ")", "a)", "[", "[]", "[z-a]", "*a", "a**", "a{2", "a{3,2}", "a{,2}", "\\q", "\\", "\\p{Lu}", "a{999999999999}", "(a{100}){100}",
                             "(((){2000}){2000}){2000}"}) {
        EXPECT_FALSE(XmlPattern::Read(text)) << text;
    }
    EXPECT_FALSE(XmlPattern::Read(std::string(100'000, '(')));
    EXPECT_FALSE(XmlPattern::Read(std::string(100'000, 'a')));
}

TEST(XmlPattern, ManyWaysThroughAPatternTakeNoTime) {
    // A matcher that tries one way after the other would need longer than the universe is old.
    const std::string many(500, 'a');
    EXPECT_FALSE(Fits("(a+)+b", many));
    EXPECT_TRUE(Fits("(a+)+b", many + "b"));
    EXPECT_FALSE(Fits("(a|a)*(a|aa)+b", many));
    EXPECT_FALSE(Fits("(a?){500}b", many));
    EXPECT_FALSE(Fits("a*", std::string(1'000'000, 'a'))); // Longer than any value of a part
}
