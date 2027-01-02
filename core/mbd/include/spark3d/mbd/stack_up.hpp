#pragma once

#include "spark3d/document/length_unit.hpp"
#include "spark3d/mbd/annotations.hpp"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::mbd {

/// How often the values between the limits of a tolerance come up when many parts are made.
enum class Spread { Normal,   // Mostly near the middle
                    Triangle, // Less so
                    Even };   // All equally often

/// A question about how far a distance or an angle may be off: from one face or hole to another, through all
/// sizes and touching parts between them.
struct StackUp {
    int id = 0;
    std::string name;
    bool isAngle = false; // All values are degrees then, and the smaller one of the two angles is meant.
    Reference from;
    Reference to;
    std::optional<double> lowest; // What the distance or angle must keep to
    std::optional<double> highest;
    Spread spread = Spread::Normal;
    double capability = 1.0; // Cp of the sizes with a normal spread: at 1, a tolerance is 6 standard deviations wide
    /// Plus and minus this much instead of the tolerance in the model, by Contributor::key. To try things out.
    std::map<std::string, double> tried;
};

/// All stack-ups of a document. The document keeps them as the record kStackUpsRecord.
struct StackUpSet {
    int nextId = 1;
    std::vector<StackUp> items;

    [[nodiscard]] const StackUp* Find(int id) const;
};
inline constexpr const char* kStackUpsRecord = "stackUps";

[[nodiscard]] std::string Serialize(const StackUpSet& set);
/// An empty text gives an empty set.
[[nodiscard]] kernel::Result<StackUpSet> ParseStackUps(std::string_view text);

/// One step on the way from the first face to the second one.
struct Contributor {
    enum class Kind { Size,       // Written on the model
                      Geometric,  // A tolerance of position or profile, and for angles of direction too
                      Model,      // Taken from the model, with the general tolerance when there is one
                      Clearance,  // How far a shaft can move or tilt in its hole
                      Contact };  // Two parts touch. Adds nothing
    Kind kind = Kind::Size;
    std::string key; // Stays the same while the model changes
    std::string name;
    double nominal = 0.0; // Along the way, so it can be negative
    Limits limits;        // Added to `nominal`
    double factor = 1.0;  // Less than 1 for a size at an angle to the distance. `nominal` and `limits` have it already
    Spread spread = Spread::Normal;
    bool open = false; // Nothing says how far it may be off
    int annotation = 0; // Of this document. 0 when there is none, or when it is in the file of a part
    std::vector<Reference> on;
    double worstShare = 0.0;       // Of the width in the worst case, from 0 to 1
    double statisticalShare = 0.0; // Of the variance
};

struct StackResult {
    std::string problem; // Why there is no result. The rest is empty then
    std::vector<Contributor> chain;
    std::vector<std::string> notes; // What to know about the result
    double nominal = 0.0;
    double lowest = 0.0; // When everything is off to the same side
    double highest = 0.0;
    double mean = 0.0;
    double deviation = 0.0; // Standard deviation
    double statisticalLowest = 0.0; // Three standard deviations from the mean
    double statisticalHighest = 0.0;

    // From many parts put together by chance. The limits leave out as many as three standard deviations would.
    double simulatedLowest = 0.0;
    double simulatedHighest = 0.0;
    double histogramFrom = 0.0;
    double histogramTo = 0.0;
    std::vector<int> histogram;

    // Only when the stack-up says what to keep to
    std::optional<double> rejected;          // Share outside, from 0 to 1, by the normal distribution
    std::optional<double> simulatedRejected; // The same, counted
    std::optional<double> cp;                // Only with both limits
    std::optional<double> cpk;
    bool fitsWorst = true;
    bool fitsStatistical = true;
    double shift = 0.0; // Added to the nominal, it puts the worst case in the middle of both limits
    std::optional<double> scale; // All tolerances times this just fit in the worst case, as the nominal is now
};

/// The sizes, tolerances and touching parts of a document as it is now. Does not notice later changes.
/// `part` must outlive it.
class StackModel {
public:
    StackModel(const document::ICommandSession& session, const PartFeatures& part, const AnnotationSet& set);
    ~StackModel();
    StackModel(const StackModel&) = delete;
    StackModel& operator=(const StackModel&) = delete;

    /// Finds the shortest chain and works out what it comes to. The same input always gives the same result.
    [[nodiscard]] StackResult Solve(const StackUp& stack) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Whether the two can only have an angle, no distance: they are not parallel.
[[nodiscard]] bool HaveOnlyAnAngle(const PartFeatures& part, const Reference& from, const Reference& to);

/// A table of the chain and the results, as text for a spreadsheet.
[[nodiscard]] std::string ReportCsv(const StackUp& stack, const StackResult& result,
                                    document::LengthUnit unit = document::LengthUnit::Millimeter);

} // namespace spark3d::mbd
