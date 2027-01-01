#include "document_session_impl.hpp"

#include "parameter_sheet_text.hpp"
#include "spark3d/document/component.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::document {

void DocumentSession::Impl::KeepConfiguration() {
    std::erase_if(configurations.parameters, [&](const std::string& name) {
        const bool gone = !globalParams.GetExpression(name);
        for (auto& row : configurations.rows) {
            if (gone) {
                row.parameters.erase(name);
            }
        }
        return gone;
    });
    std::erase_if(configurations.features, [&](const std::string& id) {
        const bool gone = !FindFeature(id);
        for (auto& row : configurations.rows) {
            if (gone) {
                row.suppressed.erase(id);
            }
        }
        return gone;
    });
    std::erase_if(configurations.components, [&](const std::string& id) {
        const auto* f = FindFeature(id);
        const bool gone = !f || f->componentFile.empty();
        for (auto& row : configurations.rows) {
            if (gone) {
                row.versions.erase(id);
            }
        }
        return gone;
    });
    if (auto* row = configurations.Find(configurations.active)) {
        for (const auto& id : configurations.components) {
            row->versions[id] = FindFeature(id)->componentConfiguration;
        }
        for (const auto& name : configurations.parameters) {
            row->parameters[name] = *globalParams.GetExpression(name);
        }
        for (const auto& id : configurations.features) {
            if (const FeatureNode& f = *FindFeature(id); !IsLeftOut(f) || !row->suppressed.contains(id)) {
                row->suppressed[id] = f.suppressed && !IsLeftOut(f);
            }
        }
    }
}

void DocumentSession::Impl::RenameInConfigurations(std::string_view name, std::string_view newName) {
    std::replace(configurations.parameters.begin(), configurations.parameters.end(), std::string(name),
                 std::string(newName));
    for (auto& row : configurations.rows) {
        if (auto cell = row.parameters.extract(std::string(name))) {
            cell.key() = std::string(newName);
            row.parameters.insert(std::move(cell));
        }
        for (auto& [parameter, formula] : row.parameters) {
            formula = RenameInFormula(formula, name, newName);
        }
    }
}

std::string DocumentSession::Impl::Complete(ConfigurationTable& table) const {
    if (table.rows.empty()) {
        table = {};
        return {};
    }
    if (auto error = CheckConfigurationNames(table); !error.empty()) {
        return error;
    }
    std::set<std::string> columns;
    for (const auto& name : table.parameters) {
        if (!globalParams.GetExpression(name)) {
            return "There is no parameter '" + name + "'";
        }
        if (auto locked = Locked(name); !locked.empty()) {
            return locked;
        }
        if (!columns.insert(name).second) {
            return "The table has two columns for " + name;
        }
    }
    for (const auto& id : table.features) {
        const auto* feature = FindFeature(id);
        if (!feature) {
            return "Feature not found: '" + id + "'";
        }
        if (!columns.insert("/" + id).second) {
            return "The table has two columns for " + NameOf(*feature);
        }
    }
    for (const auto& name : table.properties) {
        if (Trimmed(name).empty() || !columns.insert("=" + ToLower(name)).second) {
            return "The table cannot have the column '" + name + "'";
        }
    }
    for (const auto& id : table.components) {
        const auto* feature = FindFeature(id);
        if (!feature || feature->componentFile.empty()) {
            return "'" + id + "' is no part from a file";
        }
        if (!columns.insert("@" + id).second) {
            return "The table has two columns for " + NameOf(*feature);
        }
    }
    if (!table.Find(table.active)) {
        table.active = table.rows.front().name;
    }
    for (auto& row : table.rows) {
        Configuration full;
        full.name = row.name;
        std::vector<ParameterInput> values;
        for (const auto& name : table.parameters) {
            const auto cell = row.parameters.find(name);
            const bool given = cell != row.parameters.end() && !cell->second.empty();
            full.parameters[name] = given ? cell->second : *globalParams.GetExpression(name);
            values.push_back({name, full.parameters[name]});
        }
        for (const auto& id : table.features) {
            const auto cell = row.suppressed.find(id);
            full.suppressed[id] = cell == row.suppressed.end() ? FindFeature(id)->suppressed : cell->second;
        }
        for (const auto& name : table.properties) {
            const auto cell = row.properties.find(name);
            full.properties[name] = cell == row.properties.end() ? std::string() : cell->second;
        }
        for (const auto& id : table.components) {
            const auto cell = row.versions.find(id);
            full.versions[id] = cell == row.versions.end() ? FindFeature(id)->componentConfiguration : cell->second;
        }
        // Finds a formula that cannot work now, and not only when the configuration is used.
        ParameterTable trial = globalParams;
        std::string error;
        if (!values.empty() && !trial.SetExpressions(values, &error)) {
            return row.name + ": " + error;
        }
        row = std::move(full);
    }
    return {};
}

bool DocumentSession::Impl::Uses(const FeatureNode& f, const FeatureNode& maker) {
    const std::string part = "/" + maker.id + "/";
    const auto isHis = [&](const std::string& id) { return id == maker.id || id.find(part) != std::string::npos; };
    const auto anyIsHis = [&](const auto& ids) { return std::any_of(ids.begin(), ids.end(), isHis); };
    // The body is gone only without the feature that made it.
    const auto isHisBody = [&](const std::string& id) {
        return !id.empty() && ((id == maker.outputBodyId && id != maker.targetBodyId) || id.starts_with(maker.id + "_copy"));
    };
    const auto isOnHisBody = [&](const std::string& id) { return isHisBody(id.substr(0, id.find('/'))); };
    return std::any_of(f.targetFaceIds.begin(), f.targetFaceIds.end(), isOnHisBody) ||
           isHis(f.referenceFeatureId) || isHis(f.toolFaceId) || isHis(f.targetFaceId) ||
           anyIsHis(f.referenceFeatureIds) || anyIsHis(f.targetEdgeIds) || anyIsHis(f.targetFaceIds) ||
           anyIsHis(f.toolEdgeIds) ||
           isHisBody(f.targetBodyId) || isHisBody(f.toolBodyId) ||
           std::any_of(f.toolBodyIds.begin(), f.toolBodyIds.end(), isHisBody);
}

CommandResult DocumentSession::Impl::ApplyConfiguration() {
    const auto* row = configurations.Find(configurations.active);
    if (!row) {
        return CommandResult::Success("Configuration");
    }
    const auto failed = [&](const std::string& error) {
        return CommandResult::Failure("Configuration", "The configuration " + row->name + " does not work: " + error);
    };
    std::vector<ParameterInput> values;
    for (const auto& name : configurations.parameters) {
        values.push_back({name, row->parameters.at(name)});
    }
    std::string error;
    if (!values.empty() && !globalParams.SetExpressions(values, &error)) {
        return failed(error);
    }
    bool changed = false;
    ComponentLibrary own;
    for (const auto& id : configurations.components) {
        FeatureNode& f = *FindFeature(id);
        const auto& version = row->versions.at(id);
        if (f.componentConfiguration == version) {
            continue;
        }
        auto part = loadPart ? loadPart(f.componentFile, version) : own.Load(f.componentFile, version);
        if (!part || !IsUsable(*part)) {
            return failed(part ? part->error : f.componentFile);
        }
        f.componentConfiguration = version;
        f.component = std::move(part);
        f.componentCopy.clear();
        changed = true;
    }
    if (changed) {
        if (error = TakeAllSources(); !error.empty()) {
            return failed(error);
        }
    }
    for (auto& f : features) {
        if (error = ApplyFormulas(f, &changed); !error.empty()) {
            return failed(error);
        }
    }
    for (const auto& id : configurations.features) {
        const bool suppress = row->suppressed.at(id);
        FeatureNode& f = *FindFeature(id);
        if (f.suppressed == suppress || IsLeftOut(f)) {
            continue;
        }
        changed = true;
        Suppress(f, suppress, row->suppressed);
    }
    if (auto ruled = RunRules(changed); !ruled.ok) {
        return failed(ruled.error);
    }
    auto result = changed ? RebuildWithSuppressed() : CommandResult::Success("Configuration");
    if (!result.ok) {
        result.error = failed(result.error).error;
    }
    return result;
}

CommandResult DocumentSession::Impl::RebuildWithSuppressed() {
    auto result = RebuildAllBodies(LaterFailures::Keep);
    if (const auto real = SuppressDependents(result); !real.empty()) {
        return Failed(real);
    }
    return result;
}

std::vector<std::string> DocumentSession::Impl::SuppressDependents(CommandResult& result) {
    std::vector<std::string> real;
    for (const auto& id : result.failedFeatureIds) {
        FeatureNode& f = *FindFeature(id);
        const auto maker = std::find_if(features.begin(), features.end(),
                                        [&](const FeatureNode& other) { return other.suppressed && Uses(f, other); });
        if (maker == features.end()) {
            real.push_back(id);
            continue;
        }
        f.error.clear();
        f.suppressed = true;
        f.suppressedWith = maker->suppressedWith.empty() ? maker->id : maker->suppressedWith;
    }
    result.failedFeatureIds = real;
    return real;
}

bool DocumentSession::Impl::IsLeftOut(const FeatureNode& f) const {
    const FeatureNode* maker = f.suppressedWith.empty() ? nullptr : FindFeature(f.suppressedWith);
    return f.notLoaded || (maker && maker->notLoaded);
}

void DocumentSession::Impl::Suppress(FeatureNode& f, bool suppress, const std::map<std::string, bool>& decided) {
    f.suppressed = suppress;
    f.suppressedWith.clear();
    for (auto& other : features) {
        if (!suppress && other.suppressedWith == f.id && !decided.contains(other.id)) {
            other.suppressed = false;
            other.suppressedWith.clear();
        }
    }
}

CommandResult DocumentSession::Impl::RunRules(bool& changed) {
    constexpr int kMostPasses = 20;
    auto result = CommandResult::Success("Rules");
    for (int pass = 0; pass < kMostPasses; ++pass) {
        bool settled = true;
        result.notes.clear();
        for (const auto& rule : rules) {
            if (!rule.enabled) {
                continue;
            }
            auto outcome = RunRule(rule, globalParams, features);
            if (!outcome) {
                return CommandResult::Failure("Rules", outcome.error);
            }
            result.notes.insert(result.notes.end(), outcome.value.notes.begin(), outcome.value.notes.end());
            std::string error;
            for (const auto& p : outcome.value.parameters) {
                if (error = Locked(p.name); !error.empty()) {
                    return CommandResult::Failure("Rules", "Rule " + rule.name + ": " + error);
                }
            }
            if (!outcome.value.parameters.empty()) {
                settled = false;
                if (!globalParams.SetExpressions(outcome.value.parameters, &error)) {
                    return CommandResult::Failure("Rules", "Rule " + rule.name + ": " + error);
                }
            }
            for (const auto& [id, include] : outcome.value.included) {
                if (FeatureNode& f = *FindFeature(id); f.suppressed == include && !IsLeftOut(f)) {
                    // One that lacks what it is made from cannot come back.
                    if (include && !f.suppressedWith.empty() && FindFeature(f.suppressedWith)) {
                        continue;
                    }
                    settled = false;
                    changed = true;
                    Suppress(f, !include, outcome.value.included);
                }
            }
        }
        if (settled) {
            for (auto& f : features) {
                if (auto error = ApplyFormulas(f, &changed); !error.empty()) {
                    return CommandResult::Failure("Rules", std::move(error));
                }
            }
            return result;
        }
    }
    return CommandResult::Failure("Rules", "The rules never agree with each other");
}

CommandResult DocumentSession::Impl::EnforceRules() {
    if (std::none_of(rules.begin(), rules.end(), [](const auto& rule) { return rule.enabled; })) {
        return CommandResult::Success("Rules");
    }
    bool changed = false;
    auto ruled = RunRules(changed);
    if (!ruled.ok || !changed) {
        return ruled;
    }
    auto result = RebuildWithSuppressed();
    result.notes = std::move(ruled.notes);
    return result;
}

ConfigurationTable DocumentSession::Configurations() const {
    return impl_->configurations;
}

CommandResult DocumentSession::SetConfigurations(ConfigurationTable table) {
    return ExecuteTransaction("SetConfigurations", [&]() -> CommandResult {
        if (auto error = impl_->Complete(table); !error.empty()) {
            return CommandResult::Failure("SetConfigurations", std::move(error));
        }
        impl_->configurations = std::move(table);
        return impl_->ApplyConfiguration();
    });
}

CommandResult DocumentSession::ActivateConfiguration(std::string_view name) {
    return ExecuteTransaction("ActivateConfiguration:" + std::string(name), [&]() -> CommandResult {
        const auto* row = impl_->configurations.Find(name);
        if (!row) {
            return CommandResult::Failure("ActivateConfiguration", "There is no configuration '" + std::string(name) + "'");
        }
        impl_->configurations.active = row->name;
        return impl_->ApplyConfiguration();
    });
}

std::vector<DesignRule> DocumentSession::Rules() const {
    return impl_->rules;
}

CommandResult DocumentSession::SetRules(std::vector<DesignRule> rules) {
    return ExecuteTransaction("SetRules", [&]() -> CommandResult {
        std::set<std::string> names;
        for (const auto& rule : rules) {
            if (rule.name.empty() || !names.insert(ToLower(rule.name)).second) {
                return CommandResult::Failure(
                    "SetRules", rule.name.empty() ? "Every rule needs a name" : "Two rules are called '" + rule.name + "'");
            }
        }
        impl_->rules = std::move(rules);
        return CommandResult::Success("SetRules"); // They run at the end of every command.
    });
}

} // namespace spark3d::document
