#include "document_session_impl.hpp"

#include "parameter_sheet_text.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/curve_equation.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/input_form.hpp"
#include "spark3d/document/parameter_notes.hpp"
#include "spark3d/document/sheet_metal_style.hpp"
#include "spark3d/document/sketch_sizes.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::document {

namespace {

/// Whether the formula is a number and nothing else.
bool IsNumber(std::string_view formula) {
    if (!formula.empty() && (formula.front() == '-' || formula.front() == '+')) {
        formula.remove_prefix(1);
    }
    const auto digits = std::count_if(formula.begin(), formula.end(), [](char c) { return c >= '0' && c <= '9'; });
    const auto points = std::count(formula.begin(), formula.end(), '.');
    return digits > 0 && points <= 1 && digits + points == static_cast<std::ptrdiff_t>(formula.size());
}

} // namespace

const FeatureNode* DocumentSession::Impl::SourceOf(std::string_view parameter) const {
    const auto found = std::find_if(features.begin(), features.end(), [&](const auto& f) {
        return f.type == FeatureType::DerivedParameters && !f.suppressed && f.derivedParameters.contains(std::string(parameter));
    });
    return found == features.end() ? nullptr : &*found;
}

std::string DocumentSession::Impl::Locked(std::string_view parameter) const {
    const auto* source = SourceOf(parameter);
    return source ? "'" + std::string(parameter) + "' comes from " + (source->component ? source->component->name : source->componentFile) +
                        ". Change it there, or delete " + NameOf(*source) + " first"
                  : std::string();
}

std::string DocumentSession::Impl::TakeSource(FeatureNode& f, bool* parametersChanged) {
    if (!f.component || !IsDerived(f)) {
        return {};
    }
    if (f.type == FeatureType::Sketch) {
        const auto& all = f.component->sketches;
        const auto found = std::find_if(all.begin(), all.end(), [&](const auto& s) { return s.id == f.sourceId; });
        if (found != all.end()) {
            f.sketch = found->sketch;
            f.plane = found->plane;
            f.parameters[param::kPlane] = static_cast<double>(StandardPlane::Free);
        }
        return {};
    }
    std::vector<ParameterInput> values;
    for (const auto& [name, source] : f.derivedParameters) {
        const auto* other = SourceOf(name);
        const bool isHere = globalParams.GetExpression(name).has_value();
        if (isHere && (!other || other->id != f.id)) {
            return "There is already a parameter '" + name + "'";
        }
        const auto value = f.component->parameters.find(source);
        if (value == f.component->parameters.end() || (isHere && globalParams.GetValue(name) == value->second)) {
            continue;
        }
        std::array<char, 40> text{};
        const auto end = std::to_chars(text.data(), text.data() + text.size(), value->second).ptr;
        values.push_back({name, std::string(text.data(), end)});
    }
    std::string error;
    if (!values.empty() && !globalParams.SetExpressions(values, &error)) {
        return error;
    }
    if (parametersChanged && !values.empty()) {
        *parametersChanged = true;
    }
    return {};
}

void DocumentSession::Impl::Claim(const std::string& bodyId) {
    if (bodyId == "body_" + std::to_string(nextBodyNum)) {
        ++nextBodyNum;
    }
}

std::string DocumentSession::Impl::ApplySizes(FeatureNode& f, bool* changed) const {
    SpaceSketch sketch = *f.space;
    bool moved = false;
    for (auto& c : sketch.constraints) {
        if (c.formula.empty()) {
            continue;
        }
        const auto value = globalParams.Evaluate(c.formula);
        if (!value) {
            return value.error;
        }
        moved = moved || c.value != value.value;
        c.value = value.value;
    }
    if (!moved) {
        return {};
    }
    std::string error = CheckSpaceSketch(sketch);
    if (error.empty()) {
        error = solveSpace ? solveSpace(sketch) : "This build cannot change the dimensions of a sketch";
    }
    if (!error.empty()) {
        return "The dimensions of " + NameOf(f) + " do not fit together: " + error;
    }
    f.space = std::make_shared<const SpaceSketch>(std::move(sketch));
    if (changed) {
        *changed = true;
    }
    return {};
}

FormulaValue DocumentSession::Impl::FormulaValues() const {
    return [this](const std::string& formula) -> std::optional<double> {
        const auto result = globalParams.Evaluate(formula);
        return result ? std::optional(result.value) : std::nullopt;
    };
}

void DocumentSession::Impl::Take(FeatureNode& f, const SheetFollower& follower) {
    f.parameters[follower.parameter] = follower.value.value;
    if (follower.value.formula.empty()) {
        f.formulas.erase(follower.parameter);
    } else {
        f.formulas[follower.parameter] = follower.value.formula;
    }
}

void DocumentSession::Impl::FoldsFollow(const FeatureNode& before, const FeatureNode& after, const SheetRule& rule) {
    for (const auto& fold : FoldsThatFollow(features, before, after, rule, rule, FormulaValues())) {
        Take(*FindFeature(fold.featureId), fold);
    }
}

std::string DocumentSession::Impl::ApplyFormulas(FeatureNode& f, bool* changed) const {
    for (const auto& [name, formula] : f.formulas) {
        const auto value = globalParams.Evaluate(formula);
        if (!value) {
            return value.error;
        }
        const auto [it, added] = f.parameters.try_emplace(name, value.value);
        if (changed && (added || it->second != value.value)) {
            *changed = true;
        }
        it->second = value.value;
    }
    if (f.space) {
        if (auto error = ApplySizes(f, changed); !error.empty()) {
            return error;
        }
    }
    if (!f.sketch) {
        return {};
    }
    SketchData sketch = *f.sketch;
    bool moved = false;
    if (auto error = UpdateSizes(sketch, globalParams, moved); !error.empty()) {
        return error;
    }
    for (const auto& curve : f.sketch->curves) {
        if (curve.equation.Empty()) {
            continue;
        }
        const auto places = PlacesOf(curve.equation, globalParams);
        if (!places) {
            return places.error;
        }
        const auto before = GeometryOf(sketch, curve).points;
        const bool isSame = before.size() == places.value.size() &&
                            std::equal(before.begin(), before.end(), places.value.begin(),
                                       [](const auto& a, const auto& b) { return a.u == b.u && a.v == b.v; });
        if (!isSame) {
            SetCurvePlaces(sketch, curve.id, places.value);
            moved = true;
        }
    }
    if (moved) {
        if (!solveSketch) {
            return "This build cannot change the dimensions of a sketch";
        }
        for (int round = 0; moved && round < 20; ++round) { // A formula can use a size that is only measured.
            if (auto error = solveSketch(sketch); !error.empty()) {
                return "The dimensions of " + NameOf(f) + " do not fit together: " + error;
            }
            moved = false;
            if (auto error = UpdateSizes(sketch, globalParams, moved); !error.empty()) {
                return error;
            }
        }
        if (moved) {
            return "The dimensions of " + NameOf(f) + " keep changing each other";
        }
        f.sketch = std::make_shared<const SketchData>(std::move(sketch));
        if (changed) {
            *changed = true;
        }
    }
    return {};
}

std::string DocumentSession::Impl::ApplyAllFormulas() {
    for (auto& f : features) {
        if (auto error = ApplyFormulas(f); !error.empty()) {
            return error;
        }
    }
    return {};
}

std::string DocumentSession::Impl::TakeAllSources() {
    bool parametersChanged = false;
    for (auto& f : features) {
        if (auto error = f.suppressed ? std::string() : TakeSource(f, &parametersChanged); !error.empty()) {
            return NameOf(f) + ": " + error;
        }
    }
    return parametersChanged ? ApplyAllFormulas() : std::string();
}

CommandResult DocumentSession::Impl::ParametersChanged() {
    bool changed = false;
    for (auto& f : features) {
        if (auto error = ApplyFormulas(f, &changed); !error.empty()) {
            return CommandResult::Failure("Parameters", std::move(error));
        }
    }
    if (auto ruled = RunRules(changed); !ruled.ok) {
        return ruled;
    }
    return changed ? RebuildWithSuppressed() : CommandResult::Success("Parameters");
}

template <typename Visit>
void DocumentSession::Impl::ForEachEquation(const Visit& visit) {
    for (auto& f : features) {
        if (!f.sketch || std::all_of(f.sketch->curves.begin(), f.sketch->curves.end(),
                                     [](const auto& c) { return c.equation.Empty(); })) {
            continue;
        }
        SketchData sketch = *f.sketch;
        for (auto& c : sketch.curves) {
            if (!c.equation.Empty()) {
                visit(f, c.equation);
            }
        }
        f.sketch = std::make_shared<const SketchData>(std::move(sketch));
    }
}

std::string* DocumentSession::Impl::FormulaOf(FeatureNode& f, const std::string& parameter) {
    if (!parameter.starts_with(kDimensionPrefix)) {
        return UnknownParameterError(f.type, parameter).empty() ? &f.formulas[parameter] : nullptr;
    }
    if (!f.sketch || IsDerived(f)) {
        return nullptr;
    }
    auto sketch = std::make_shared<SketchData>(*f.sketch);
    const std::string id = parameter.substr(std::string_view(kDimensionPrefix).size());
    const auto c = std::find_if(sketch->constraints.begin(), sketch->constraints.end(), [&](const auto& each) {
        return std::to_string(each.id) == id && IsDimension(each.kind) && !each.driven;
    });
    if (c == sketch->constraints.end()) {
        return nullptr;
    }
    f.sketch = sketch;
    return &c->formula;
}

template <typename Visit>
void DocumentSession::Impl::ForEachFormula(const Visit& visit) {
    for (auto& f : features) {
        for (auto& entry : f.formulas) {
            visit(f, entry.second);
        }
        if (f.space) {
            SpaceSketch sketch = *f.space;
            for (auto& c : sketch.constraints) {
                if (!c.formula.empty()) {
                    visit(f, c.formula);
                }
            }
            f.space = std::make_shared<const SpaceSketch>(std::move(sketch));
        }
        if (!f.sketch || std::none_of(f.sketch->constraints.begin(), f.sketch->constraints.end(),
                                      [](const auto& c) { return !c.formula.empty(); })) {
            continue;
        }
        SketchData sketch = *f.sketch;
        for (auto& c : sketch.constraints) {
            if (!c.formula.empty()) {
                visit(f, c.formula);
            }
        }
        f.sketch = std::make_shared<const SketchData>(std::move(sketch));
    }
}

CommandResult DocumentSession::SetGlobalParameter(
    std::string_view name,
    std::string_view expression) {
    return ExecuteTransaction("SetGlobalParameter:" + std::string(name), [&]() -> CommandResult {
        std::string err;
        if (auto locked = impl_->Locked(name); !locked.empty()) {
            return CommandResult::Failure("SetGlobalParameter", std::move(locked));
        }
        if (!impl_->globalParams.SetExpression(name, expression, &err)) {
            return CommandResult::Failure("SetGlobalParameter", err);
        }
        return impl_->ParametersChanged();
    });
}

CommandResult DocumentSession::SetGlobalParameters(const std::vector<ParameterInput>& parameters) {
    return ChangeParameters({parameters, {}, {}});
}

CommandResult DocumentSession::ChangeParameters(const ParameterChange& change) {
    const auto& parameters = change.parameters;
    return ExecuteTransaction("SetGlobalParameters", [&]() -> CommandResult {
        std::string error;
        for (const auto& p : parameters) {
            if (impl_->globalParams.GetExpression(p.name) == p.expression) {
                continue;
            }
            if (auto locked = impl_->Locked(p.name); !locked.empty()) {
                return CommandResult::Failure("SetGlobalParameters", std::move(locked));
            }
        }
        if (!impl_->globalParams.SetExpressions(parameters, &error)) {
            return CommandResult::Failure("SetGlobalParameters", error);
        }
        for (const auto& [name, text] : change.records) {
            impl_->records.insert_or_assign(name, std::make_shared<const std::string>(text));
        }
        for (const auto& link : change.links) {
            auto* f = impl_->FindFeature(link.featureId);
            if (!f) {
                return CommandResult::Failure("SetGlobalParameters", "Feature not found: '" + link.featureId + "'");
            }
            std::string* formula = impl_->FormulaOf(*f, link.parameter);
            if (!formula) {
                return CommandResult::Failure("SetGlobalParameters", NameOf(*f) + " has no value '" + link.parameter + "'");
            }
            *formula = link.formula;
        }
        auto result = impl_->ParametersChanged();
        for (const auto& link : change.links) {
            auto* f = impl_->FindFeature(link.featureId);
            if (!f || !IsNumber(link.formula)) {
                continue;
            }
            if (link.parameter.starts_with(kDimensionPrefix)) {
                impl_->FormulaOf(*f, link.parameter)->clear();
            } else {
                f->formulas.erase(link.parameter);
            }
        }
        return result;
    });
}

CommandResult DocumentSession::RemoveGlobalParameter(std::string_view name) {
    return ExecuteTransaction("RemoveGlobalParameter:" + std::string(name), [&]() -> CommandResult {
        std::string error;
        if (auto locked = impl_->Locked(name); !locked.empty()) {
            return CommandResult::Failure("RemoveGlobalParameter", std::move(locked));
        }
        if (!impl_->globalParams.Remove(name)) {
            error = "there is no such parameter";
        } else if (impl_->globalParams.EvaluateAll(&error)) {
            error.clear();
            impl_->ForEachFormula([&](const FeatureNode& f, const std::string& formula) {
                if (error.empty() && !(f.sketch ? EvaluateInSketch(*f.sketch, impl_->globalParams, formula) : impl_->globalParams.Evaluate(formula))) {
                    error = NameOf(f) + " uses it";
                }
            });
            impl_->ForEachEquation([&](const FeatureNode& f, const CurveEquation& equation) {
                if (error.empty() && !PlacesOf(equation, impl_->globalParams)) {
                    error = NameOf(f) + " uses it";
                }
            });
        }
        return error.empty() ? CommandResult::Success("RemoveGlobalParameter")
                             : CommandResult::Failure("RemoveGlobalParameter", "'" + std::string(name) +
                                                                                   "' cannot be deleted: " + error);
    });
}

CommandResult DocumentSession::RenameGlobalParameter(std::string_view name, std::string_view newName) {
    return ExecuteTransaction("RenameGlobalParameter:" + std::string(name), [&]() -> CommandResult {
        ParameterTable renamed;
        auto waiting = impl_->globalParams.List();
        if (!impl_->globalParams.GetExpression(name) || impl_->globalParams.GetExpression(newName)) {
            return CommandResult::Failure(
                "RenameGlobalParameter", impl_->globalParams.GetExpression(newName)
                                             ? "There is already a parameter '" + std::string(newName) + "'"
                                             : "Parameter not found: '" + std::string(name) + "'");
        }
        std::string error;
        for (bool progress = true; progress && !waiting.empty();) {
            progress = std::erase_if(waiting, [&](const GlobalParameter& p) {
                return renamed.SetExpression(p.name == name ? newName : std::string_view(p.name),
                                             RenameInFormula(p.expression, name, newName), &error);
            }) > 0;
        }
        if (!waiting.empty()) {
            return CommandResult::Failure("RenameGlobalParameter", error);
        }
        impl_->globalParams = std::move(renamed);
        impl_->RenameInConfigurations(name, newName);
        for (auto& f : impl_->features) {
            if (auto entry = f.derivedParameters.extract(std::string(name))) {
                entry.key() = std::string(newName);
                f.derivedParameters.insert(std::move(entry));
            }
        }
        if (const auto record = impl_->records.find(std::string(kParameterNotesRecord)); record != impl_->records.end()) {
            auto notes = ParseParameterNotes(*record->second);
            if (auto entry = notes.extract(std::string(name))) {
                entry.key() = std::string(newName);
                notes.insert(std::move(entry));
                record->second = std::make_shared<const std::string>(ParameterNotesText(notes));
            }
        }
        if (const auto record = impl_->records.find(std::string(kFormsRecord)); record != impl_->records.end()) {
            auto forms = ParseForms(*record->second);
            for (auto& form : forms) {
                for (auto& item : form.items) {
                    if (item.target == name && item.kind != FormItem::Kind::Property && item.kind != FormItem::Kind::Include) {
                        item.target = newName;
                    }
                    for (auto& setting : item.set) {
                        setting.name = setting.name == name ? std::string(newName) : setting.name;
                        setting.expression = RenameInFormula(setting.expression, name, newName);
                    }
                }
            }
            record->second = std::make_shared<const std::string>(FormsText(forms));
        }
        for (auto& rule : impl_->rules) {
            rule.text = RenameInFormula(rule.text, name, newName);
        }
        for (auto& action : impl_->animation.actions) {
            if (action.kind == AnimationAction::Kind::Parameter && action.target == name) {
                action.target = newName;
            }
        }
        impl_->ForEachFormula([&](const FeatureNode&, std::string& formula) {
            formula = RenameInFormula(formula, name, newName);
        });
        impl_->ForEachEquation([&](const FeatureNode&, CurveEquation& equation) {
            equation.from = RenameInFormula(equation.from, name, newName);
            equation.to = RenameInFormula(equation.to, name, newName);
            if (name != VariableOf(equation)) { // There, the running value hides the parameter.
                equation.first = RenameInFormula(equation.first, name, newName);
                equation.second = RenameInFormula(equation.second, name, newName);
            }
        });
        return impl_->ParametersChanged();
    });
}

kernel::Result<double> DocumentSession::EvaluateFormula(std::string_view formula) const {
    return impl_->globalParams.Evaluate(formula);
}

kernel::Result<std::vector<kernel::Vec2>> DocumentSession::EvaluateCurve(const CurveEquation& equation) const {
    return PlacesOf(equation, impl_->globalParams);
}

CommandResult DocumentSession::BindFeatureParameter(
    std::string_view featureId,
    std::string_view paramName,
    std::string_view formula) {
    auto feature = GetFeature(featureId);
    if (!feature) {
        return CommandResult::Failure(
            "BindFeatureParameter", "Feature not found: '" + std::string(featureId) + "'", false);
    }
    feature->formulas[std::string(paramName)] = std::string(formula);
    return UpdateFeature(*feature);
}

std::optional<double> DocumentSession::GetGlobalParameterValue(std::string_view name) const {
    return impl_->globalParams.GetValue(name);
}

std::vector<GlobalParameter> DocumentSession::ListGlobalParameters() const {
    return impl_->globalParams.List();
}

} // namespace spark3d::document
