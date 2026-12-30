#include "spark3d/machining/program_writer.hpp"

#include "program_text.hpp"

#include <algorithm>
#include <memory>

namespace spark3d::machining {

namespace {

const char* NameOf(OperationKind kind) {
    switch (kind) {
    case OperationKind::Roughing:
        return "Roughing";
    case OperationKind::Waterline:
        return "Waterline";
    case OperationKind::Raster:
        return "Raster";
    }
    return "";
}

std::string Describe(const Tool& tool) {
    std::string out = "Tool " + std::to_string(tool.number) + ", " + NumberText(tool.diameter, 3) + " mm ";
    out += tool.shape == ToolShape::Ball ? "ball" : tool.shape == ToolShape::Bull ? "bull nose" : "flat";
    if (tool.shape == ToolShape::Bull) {
        out += ", corner " + NumberText(tool.corner, 3);
    }
    return out;
}

class MillWriter {
public:
    MillWriter(const Machine& machine, const WriterOptions& options) : machine_(machine), options_(options) {}

    std::vector<ProgramFile> files;

    void Add(const OperationPath& path, const Operation& operation, const Tool& tool) {
        const bool isOther = files.empty() || files.back().tools.back() != tool.number;
        if (files.empty() || (isOther && !machine_.changesTools)) {
            Close();
            Open(tool);
        }
        if (isOther) {
            TakeTool(tool, operation);
        } else if (operation.spindle != spindle_) {
            Spin(operation);
        }
        text_->Remark(NameOf(operation.kind));
        const auto& first = path.motions.front().from;
        text_->FastHeight(first.z);
        text_->Fast(first.x, first.y);
        for (const auto& motion : path.motions) {
            text_->Go(motion);
        }
    }

    void Close() {
        if (text_ != nullptr) {
            text_->Line("M5");
            text_->Line("M30");
            files.back().text = text_->Text();
            text_.reset();
        }
    }

private:
    void Open(const Tool& tool) {
        auto& file = files.emplace_back();
        file.name = PlainText(options_.name.empty() ? "Program" : options_.name);
        if (!machine_.changesTools) {
            file.name += "_" + std::to_string(files.size()) + "_T" + std::to_string(tool.number);
        }
        text_ = std::make_unique<ProgramText>(machine_);
        text_->Start(options_.name, options_.zeroPoint);
    }

    void TakeTool(const Tool& tool, const Operation& operation) {
        auto& tools = files.back().tools;
        text_->Remark(Describe(tool));
        if (machine_.changesTools) {
            if (!tools.empty()) {
                text_->Line("M5");
            }
            const auto number = std::to_string(tool.number);
            text_->Line("T" + number + " M6");
            text_->Line("G43 H" + number);
            text_->Forget();
        }
        tools.push_back(tool.number);
        Spin(operation);
    }

    void Spin(const Operation& operation) {
        spindle_ = operation.spindle;
        text_->Line("S" + NumberText(spindle_, 0) + " M3");
        text_->Pause(options_.spinUp);
    }

    const Machine& machine_;
    const WriterOptions& options_;
    std::unique_ptr<ProgramText> text_;
    double spindle_ = 0.0;
};

} // namespace

std::vector<ProgramFile> WriteMillPrograms(const std::vector<OperationPath>& paths, const std::vector<Operation>& operations,
                                           const std::vector<Tool>& tools, const Machine& machine,
                                           const WriterOptions& options) {
    MillWriter writer(machine, options);
    for (const auto& path : paths) {
        if (path.motions.empty() || path.operation >= operations.size()) {
            continue;
        }
        const auto& operation = operations[path.operation];
        const auto tool = std::find_if(tools.begin(), tools.end(), [&](const Tool& t) { return t.number == operation.tool; });
        if (tool != tools.end()) {
            writer.Add(path, operation, *tool);
        }
    }
    writer.Close();
    return std::move(writer.files);
}

} // namespace spark3d::machining
