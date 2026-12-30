#pragma once

#include "spark3d/machining/machine.hpp"
#include "spark3d/machining/program_reader.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace spark3d::machining {

/// A number with at most this many decimals and without needless zeros, with a point in every language
[[nodiscard]] std::string NumberText(double value, int decimals);

/// Only signs that every machine can show
[[nodiscard]] std::string PlainText(std::string_view text);

/// Builds up a program line by line, and leaves out what the machine still knows from the line before.
class ProgramText {
public:
    explicit ProgramText(const Machine& machine) : machine_(machine) {}

    void Remark(std::string_view text);
    void Line(std::string_view text);
    void Pause(double seconds);
    /// Units, the zero point and everything else that an earlier program can have left behind
    void Start(std::string_view name, int zeroPoint);
    /// Straight up or down, from a place that the program does not know
    void FastHeight(double z);
    void Fast(double x, double y);
    void Go(const Motion& motion);
    /// For machines that stay at one height
    void LeaveOutHeights() noexcept { hasHeights_ = false; }
    /// The next moves name everything again
    void Forget();

    [[nodiscard]] const std::string& Text() const noexcept { return text_; }

private:
    void Put(char letter, double value, std::optional<double>& last, std::string& line) const;
    void Way(int code, std::string& line);
    void Arc(const Motion& motion, double start, double end);

    const Machine& machine_;
    std::string text_;
    bool hasHeights_ = true;
    int way_ = -1;
    std::optional<double> x_;
    std::optional<double> y_;
    std::optional<double> z_;
    std::optional<double> feed_;
};

} // namespace spark3d::machining
