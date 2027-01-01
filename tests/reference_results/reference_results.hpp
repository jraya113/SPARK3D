#pragma once

#include <map>
#include <string>

namespace spark3d::tests {

/// Results that the program calculated before, to notice when one of them changes. They don't say that a result is
/// right: other tests compare with textbooks and measurements. tests/README.md says how to use and renew them.
///
///     ReferenceResults saved("rocket_mass");
///     saved.Check("mass_kg", mass);
///
/// The end of the test complains about saved results that were not checked.
class ReferenceResults {
public:
    /// How far a result may be off on another computer, as a share of the saved one.
    static constexpr double kFormula = 1.0e-9;    // A few formulas
    static constexpr double kSimulated = 1.0e-5;  // Many small steps after each other
    static constexpr double kGeometry = 1.0e-6;   // Areas, volumes and places from Open CASCADE
    static constexpr double kMeshed = 5.0e-3;     // A solver on a mesh, which is not the same with every compiler

    explicit ReferenceResults(std::string name, double tolerance = kFormula);
    ~ReferenceResults();
    ReferenceResults(const ReferenceResults&) = delete;
    ReferenceResults& operator=(const ReferenceResults&) = delete;

    /// Results closer to each other than `nothing` are the same, for values that should be 0.
    void Check(const std::string& what, double now, double nothing = 1.0e-9);

private:
    [[nodiscard]] std::string File() const;
    void Read();
    void Write() const;

    std::string name_;
    double tolerance_;
    bool writes_ = false;
    bool exact_ = false;
    std::map<std::string, double> saved_;
    std::map<std::string, double> now_;
};

} // namespace spark3d::tests
