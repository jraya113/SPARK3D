#include "spark3d/machining/mill_check.hpp"

#include "swept_tool.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <thread>
#include <utility>

namespace spark3d::machining {

namespace {

constexpr int kTile = 16;
constexpr double kTouch = 0.01; // Less than this is no contact, but rounding
constexpr std::size_t kMostIssues = 100;

const char* MessageOf(IssueKind kind) {
    switch (kind) {
    case IssueKind::CutsPart:
        return "The tool cuts into the finished part.";
    case IssueKind::FastThroughMaterial:
        return "The tool goes through material at full speed.";
    case IssueKind::SpindleOff:
        return "The tool goes into material while the spindle stands still.";
    case IssueKind::ShankTouches:
        return "The cut is deeper than the edges of the tool are long.";
    case IssueKind::HolderTouches:
        return "The holder of the tool touches the block.";
    case IssueKind::CutsTable:
        return "The tool goes too deep below the block and can cut into the table.";
    case IssueKind::UnknownTool:
        return "The program does not say which of the tools cuts here.";
    default:
        return "";
    }
}

Issue IssueAt(IssueKind kind, int line, const kernel::Vec3& at) {
    Issue issue;
    issue.kind = kind;
    issue.line = line;
    issue.message = MessageOf(kind);
    issue.at = at;
    issue.hasPlace = true;
    return issue;
}

/// Some rows of the block. Each core works on its own.
class Band {
public:
    Band(MillJob& job, int firstRow, int endRow);

    void Cut(const Piece& piece);
    [[nodiscard]] std::vector<Issue>& Issues() noexcept { return issues_; }

private:
    [[nodiscard]] bool Reaches(const Piece& piece, const Swept& body);
    [[nodiscard]] float HighestOf(int tileColumn, int tileRow) const;
    void CutRow(const Piece& piece, const Swept& body, int row);
    void CheckHolder(const Piece& piece);
    void Tell(IssueKind kind, const Piece& piece, double x, double y, double z);

    MillJob& job_;
    int firstRow_;
    int endRow_;
    int tileColumns_;
    std::vector<float> highest_; // Of each square of fields. Can be too high, because cutting does not update it
    std::vector<bool> isOld_;
    std::array<int, 32> toldLine_{};
    std::vector<Issue> issues_;
};

Band::Band(MillJob& job, int firstRow, int endRow)
    : job_(job), firstRow_(firstRow), endRow_(endRow), tileColumns_((job.stock.grid.columns + kTile - 1) / kTile) {
    const int tileRows = (endRow - firstRow + kTile - 1) / kTile;
    for (int row = 0; row < tileRows; ++row) {
        for (int column = 0; column < tileColumns_; ++column) {
            highest_.push_back(HighestOf(column, row));
        }
    }
    isOld_.resize(highest_.size(), false);
}

float Band::HighestOf(int tileColumn, int tileRow) const {
    const auto& stock = job_.stock;
    float out = kNoHeight;
    const int endRow = std::min(firstRow_ + (tileRow + 1) * kTile, endRow_);
    const int endColumn = std::min((tileColumn + 1) * kTile, stock.grid.columns);
    for (int row = firstRow_ + tileRow * kTile; row < endRow; ++row) {
        for (int column = tileColumn * kTile; column < endColumn; ++column) {
            const auto at = stock.grid.At(column, row);
            if (stock.top[at] > stock.bottom[at]) {
                out = std::max(out, stock.top[at]);
            }
        }
    }
    return out;
}

/// Whether there is material anywhere near that is higher than the body gets
bool Band::Reaches(const Piece& piece, const Swept& body) {
    const auto& grid = job_.stock.grid;
    const double height = piece.lowest + body.above;
    const auto rows = RowsUnder(piece, body.radius, grid);
    const int first = std::max(rows.first, firstRow_);
    const int end = std::min(rows.end, endRow_);
    for (int row = first; row < end; row += kTile - (row - firstRow_) % kTile) {
        const double endX = piece.from.x + piece.alongX * piece.length;
        const double low = std::min(piece.from.x, endX) - body.radius;
        const double high = std::max(piece.from.x, endX) + body.radius;
        const int lastColumn = static_cast<int>(std::clamp((high - grid.left) / grid.stepX, -1.0, grid.columns - 1.0));
        for (int column = static_cast<int>(std::clamp((low - grid.left) / grid.stepX, 0.0, grid.columns * 1.0)) / kTile;
             column * kTile <= lastColumn; ++column) {
            const int tileRow = (row - firstRow_) / kTile;
            const auto tile = static_cast<std::size_t>(tileRow * tileColumns_ + column);
            if (highest_[tile] > height && isOld_[tile]) {
                highest_[tile] = HighestOf(column, tileRow);
                isOld_[tile] = false;
            }
            if (highest_[tile] > height) {
                return true;
            }
        }
    }
    return false;
}

void Band::Tell(IssueKind kind, const Piece& piece, double x, double y, double z) {
    auto& told = toldLine_[static_cast<std::size_t>(kind)];
    if (told == piece.motion->line || issues_.size() >= kMostIssues) {
        return;
    }
    told = piece.motion->line;
    issues_.push_back(IssueAt(kind, piece.motion->line, {x, y, z}));
}

void Band::CutRow(const Piece& piece, const Swept& body, int row) {
    auto& stock = job_.stock;
    const auto& grid = stock.grid;
    const auto columns = ColumnsUnder(piece, body.radius, grid, row);
    const double y = grid.Y(row);
    for (int column = columns.first; column < columns.end; ++column) {
        const auto at = grid.At(column, row);
        const double top = stock.top[at];
        if (top <= piece.lowest || top <= stock.bottom[at]) {
            continue;
        }
        const double x = grid.X(column);
        const double height = LowestOver(piece, body, x, y);
        if (height >= top) {
            continue;
        }
        if (top - height > kTouch) {
            if (piece.motion->rapid) {
                Tell(IssueKind::FastThroughMaterial, piece, x, y, height);
            }
            if (!piece.motion->on) {
                Tell(IssueKind::SpindleOff, piece, x, y, height);
            }
            if (top > height + piece.tool->cutLength + kTouch) {
                Tell(IssueKind::ShankTouches, piece, x, y, top);
            }
        }
        if (!job_.part.empty() && height < job_.part[at] - job_.tolerance) {
            Tell(IssueKind::CutsPart, piece, x, y, height);
        }
        stock.top[at] = static_cast<float>(height);
        const int tileRow = (row - firstRow_) / kTile;
        isOld_[static_cast<std::size_t>(tileRow * tileColumns_ + column / kTile)] = true;
    }
}

void Band::CheckHolder(const Piece& piece) {
    const Swept holder{piece.tool->holder / 2.0, 0.0, piece.tool->reach + kTouch};
    if (toldLine_[static_cast<std::size_t>(IssueKind::HolderTouches)] == piece.motion->line || !Reaches(piece, holder)) {
        return;
    }
    const auto& stock = job_.stock;
    const auto rows = RowsUnder(piece, holder.radius, stock.grid);
    for (int row = std::max(rows.first, firstRow_); row < std::min(rows.end, endRow_); ++row) {
        const auto columns = ColumnsUnder(piece, holder.radius, stock.grid, row);
        for (int column = columns.first; column < columns.end; ++column) {
            const auto at = stock.grid.At(column, row);
            const double x = stock.grid.X(column);
            const double y = stock.grid.Y(row);
            if (stock.top[at] > stock.bottom[at] && stock.top[at] > LowestOver(piece, holder, x, y)) {
                Tell(IssueKind::HolderTouches, piece, x, y, stock.top[at]);
                return;
            }
        }
    }
}

void Band::Cut(const Piece& piece) {
    CheckHolder(piece);
    const Swept body{piece.tool->Radius(), piece.tool->CornerRadius(), 0.0};
    if (!Reaches(piece, body)) {
        return;
    }
    const auto rows = RowsUnder(piece, body.radius, job_.stock.grid);
    for (int row = std::max(rows.first, firstRow_); row < std::min(rows.end, endRow_); ++row) {
        CutRow(piece, body, row);
    }
}

const Tool* ToolOf(const Motion& motion, const std::vector<Tool>& tools) {
    if (motion.tool == 0 && tools.size() == 1) {
        return &tools.front();
    }
    const auto found = std::find_if(tools.begin(), tools.end(), [&](const Tool& tool) { return tool.number == motion.tool; });
    return found == tools.end() ? nullptr : &*found;
}

std::vector<Piece> PiecesOf(const Program& program, std::size_t first, std::size_t end, const MillJob& job,
                            std::vector<Issue>& issues) {
    std::vector<Piece> pieces;
    for (std::size_t i = first; i < end; ++i) {
        const auto& motion = program.motions[i];
        const auto* tool = ToolOf(motion, job.tools);
        if (tool == nullptr || !ProblemOf(*tool).empty()) {
            issues.push_back(IssueAt(IssueKind::UnknownTool, motion.line, motion.from));
            continue;
        }
        if (std::min(motion.from.z, motion.to.z) < job.lowest - 1.0e-6) {
            issues.push_back(IssueAt(IssueKind::CutsTable, motion.line, motion.to));
        }
        AddPieces(motion, *tool, pieces);
    }
    return pieces;
}

/// In the order of the program, each kind once for a line
void Tidy(std::vector<Issue>& issues) {
    const auto key = [](const Issue& issue) { return std::pair(issue.line, static_cast<int>(issue.kind)); };
    std::stable_sort(issues.begin(), issues.end(), [&](const Issue& a, const Issue& b) { return key(a) < key(b); });
    const auto same = [&](const Issue& a, const Issue& b) { return key(a) == key(b); };
    issues.erase(std::unique(issues.begin(), issues.end(), same), issues.end());
    if (issues.size() > kMostIssues) {
        issues.erase(issues.begin() + kMostIssues, issues.end());
    }
}

std::vector<Band> BandsOf(MillJob& job) {
    const int rows = job.stock.grid.rows;
    const int cores = static_cast<int>(std::clamp(std::thread::hardware_concurrency(), 1U, 16U));
    // More bands than cores, because the tool often stays in one part of the block
    const int each = std::max((rows / (cores * 4) + kTile - 1) / kTile, 1) * kTile;
    std::vector<Band> bands;
    for (int row = 0; row < rows; row += each) {
        bands.emplace_back(job, row, std::min(row + each, rows));
    }
    return bands;
}

void CutAll(std::vector<Band>& bands, const std::vector<Piece>& pieces, const std::atomic<bool>* cancel) {
    std::atomic<std::size_t> next{0};
    const auto work = [&]() {
        for (std::size_t band = next++; band < bands.size(); band = next++) {
            for (const auto& piece : pieces) {
                if (cancel != nullptr && *cancel) {
                    return;
                }
                bands[band].Cut(piece);
            }
        }
    };
    const std::size_t cores = std::clamp<std::size_t>(std::thread::hardware_concurrency(), 1, 16);
    std::vector<std::thread> threads;
    for (std::size_t i = 1; i < std::min(cores, bands.size()); ++i) {
        threads.emplace_back(work);
    }
    work();
    for (auto& thread : threads) {
        thread.join();
    }
}

} // namespace

MillSimulation::MillSimulation(MillJob job) : job_(std::move(job)) {
    if (job_.part.size() != job_.stock.top.size()) {
        job_.part.clear();
    }
}

void MillSimulation::AdvanceTo(const Program& program, std::size_t motion, const std::atomic<bool>* cancel) {
    constexpr std::size_t kAtOnce = 20'000;
    const std::size_t end = std::min(motion, program.motions.size());
    if (next_ >= end) {
        return;
    }
    auto bands = BandsOf(job_);
    while (next_ < end && !(cancel != nullptr && *cancel)) {
        const std::size_t stop = std::min(next_ + kAtOnce, end);
        CutAll(bands, PiecesOf(program, next_, stop, job_, issues_), cancel);
        next_ = stop;
    }
    for (auto& band : bands) {
        issues_.insert(issues_.end(), band.Issues().begin(), band.Issues().end());
    }
    Tidy(issues_);
}

double MillSimulation::MostLeft() const noexcept {
    if (job_.part.empty()) {
        return 0.0;
    }
    const auto& grid = job_.stock.grid;
    // Close to a wall, a hundredth of a mm beside it would count as its whole height. So the highest place around counts.
    const auto partAt = [&](int column, int row) {
        float high = kNoHeight;
        for (int r = std::max(row - 1, 0); r <= std::min(row + 1, grid.rows - 1); ++r) {
            for (int c = std::max(column - 1, 0); c <= std::min(column + 1, grid.columns - 1); ++c) {
                high = std::max(high, job_.part[grid.At(c, r)]);
            }
        }
        return high;
    };
    double most = 0.0;
    for (int row = 0; row < grid.rows; ++row) {
        for (int column = 0; column < grid.columns; ++column) {
            const auto at = grid.At(column, row);
            if (job_.part[at] != kNoHeight && job_.stock.top[at] > job_.stock.bottom[at] && job_.stock.top[at] - job_.part[at] > most) {
                most = std::max(most, static_cast<double>(job_.stock.top[at] - partAt(column, row)));
            }
        }
    }
    return most;
}

bool MillReview::IsBlocked() const noexcept {
    return std::any_of(issues.begin(), issues.end(), [](const Issue& issue) { return issue.blocks; });
}

MillReview ReviewMillPrograms(const std::vector<ProgramFile>& files, const Machine& machine, const MillJob& job,
                              const std::atomic<bool>* cancel) {
    MillReview out;
    out.stock = job.stock;
    for (std::size_t i = 0; i < files.size(); ++i) {
        const auto program = Read(files[i].text, machine);
        MillJob next = job;
        next.stock = std::move(out.stock);
        std::erase_if(next.tools, [&](const Tool& tool) {
            return std::find(files[i].tools.begin(), files[i].tools.end(), tool.number) == files[i].tools.end();
        });
        MillSimulation simulation(std::move(next));
        simulation.AdvanceTo(program, program.motions.size(), cancel);
        for (const auto* found : {&program.issues, &simulation.Issues()}) {
            out.issues.insert(out.issues.end(), found->begin(), found->end());
        }
        out.files.resize(out.issues.size(), static_cast<int>(i));
        out.seconds += program.seconds;
        out.mostLeft = simulation.MostLeft();
        out.stock = simulation.Block();
    }
    return out;
}

} // namespace spark3d::machining
