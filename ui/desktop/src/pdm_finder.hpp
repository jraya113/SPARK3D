#pragma once

#include "spark3d/services/pdm/file_search.hpp"
#include "spark3d/services/pdm/vault_client.hpp"

#include <QCoreApplication>
#include <QString>

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class QWidget;

namespace spark3d::ui::desktop {

class PdmPage;

/// What the list of the vault shows after Find, Same Shape or a click on a saved search. PdmPage asks it for the files.
class PdmFinder {
    Q_DECLARE_TR_FUNCTIONS(PdmFinder)

public:
    using Id = services::pdm::Id;
    using Question = std::function<std::vector<services::pdm::FileInfo>(services::pdm::VaultClient&)>;
    /// Lines of the tree at the left, with ids below 0 that are neither folders nor its other lines
    static constexpr Id kFound = -10;

    explicit PdmFinder(PdmPage& page) : page_(page) {}

    /// Asks what to look for. Returns whether there is something new to show.
    bool Ask(QWidget* parent);
    bool AskSameShape(std::optional<services::pdm::FileInfo> wanted, QWidget* parent);
    /// The saved searches, and what was found last when it is none of them.
    [[nodiscard]] std::vector<std::pair<Id, QString>> Lines() const;
    /// Takes the search of one of these lines.
    void Choose(Id line);
    [[nodiscard]] Id Line() const;
    [[nodiscard]] const Question& Files() const { return question_; }
    void Clear(); // For another vault

private:
    void Use(services::pdm::FileSearch search);

    PdmPage& page_;
    services::pdm::FileSearch last_;
    Question question_;
    QString title_; // Empty for a saved search
};

} // namespace spark3d::ui::desktop
