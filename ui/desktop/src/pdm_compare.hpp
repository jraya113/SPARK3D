#pragma once

#include "pdm_session.hpp"
#include "spark3d/services/pdm/items.hpp"

#include <QWidget>

#include <vector>

class QComboBox;
class QLabel;
class QPushButton;
class QTreeWidget;

namespace spark3d::ui::desktop {

/// What changed in the parts of an assembly between two of its versions.
class PdmCompareList final : public QWidget {
    Q_OBJECT

public:
    /// With `mayStore`, parts that nobody has counted yet are counted, and the vault keeps the result.
    PdmCompareList(PdmSession& session, services::pdm::Id assembly, bool mayStore, QWidget* parent);
    void Start(); // Reads the versions, the first time

private:
    void Offer(const std::vector<services::pdm::VersionInfo>& versions);
    void Compare();
    void Show(const std::vector<services::pdm::Difference>& differences);
    void Fail(const PdmSession::Problem& problem);
    void Export();

    PdmSession& session_;
    services::pdm::Id assembly_;
    bool mayStore_;
    bool isStarted_ = false;
    int visit_ = 0; // An answer to an earlier choice comes too late.
    QComboBox* before_ = nullptr;
    QComboBox* after_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QPushButton* export_ = nullptr;
    QLabel* state_ = nullptr;
};

} // namespace spark3d::ui::desktop
