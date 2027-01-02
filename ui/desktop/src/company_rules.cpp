#include "company_rules.hpp"

#include "annotation_rule_store.hpp"
#include "pdm_page.hpp"

#include <QObject>

#include <algorithm>
#include <memory>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using Texts = std::vector<std::string>;

/// Changes the sets that can be read. One from a newer version stays as it is.
Texts Replace(PdmSession::Access& access, const std::vector<mbd::RuleSet>& before, const std::vector<mbd::RuleSet>& after) {
    const auto now = access.client->AnnotationRules();
    std::vector<mbd::RuleSet> known;
    Texts texts;
    for (const auto& text : now) {
        if (auto read = mbd::ParseRules(text)) {
            known.push_back(std::move(read.value));
        } else {
            texts.push_back(text);
        }
    }
    std::sort(known.begin(), known.end(), [](const auto& a, const auto& b) { return a.name < b.name; }); // As `before` is
    if (known != before) {
        throw PdmSession::Problem(PdmPage::tr("Someone else has changed the rules of the company. Close this window and open it again to see them.").toStdString());
    }
    for (const auto& each : after) {
        texts.push_back(mbd::Serialize(each));
    }
    access.client->ChangeAnnotationRules(now, texts);
    return texts;
}

} // namespace

RuleSharing SharingWith(PdmPage* page) {
    RuleSharing out;
    if (!page || !page->IsConnected()) {
        return out;
    }
    out.isAllowed = page->Can(PdmCommand::VaultSettings);
    out.vault = page->VaultName();
    out.send = [page](const std::vector<mbd::RuleSet>& before, const std::vector<mbd::RuleSet>& after) {
        using Out = kernel::Result<Texts>;
        Texts texts;
        const auto problem = page->Wait(PdmPage::tr("Sharing the rules for annotations"), [&](PdmSession::Access& access) { texts = Replace(access, before, after); });
        return problem ? Out::Failure(problem->toStdString()) : Out::Success(std::move(texts));
    };
    return out;
}

void FollowCompanyRules(PdmPage& page) {
    QObject::connect(&page, &PdmPage::VaultRead, &page, [&page]() {
        const auto texts = std::make_shared<Texts>();
        page.Ask(
            [texts](PdmSession::Access& access) {
                *texts = access.client->AnnotationRules();
                return std::string();
            },
            [texts, vault = page.VaultName()](const std::string&) { KeepCompanyRules(vault, *texts); },
            [](const QString&) {}); // A server from before there were such rules
    });
}

} // namespace spark3d::ui::desktop
