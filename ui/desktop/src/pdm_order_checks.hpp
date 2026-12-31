#pragma once

#include "pdm_session.hpp"
#include "release_checks.hpp"
#include "spark3d/services/pdm/change_orders.hpp"

#include <QWidget>

#include <atomic>
#include <memory>
#include <vector>

class QLabel;
class QPushButton;
class QTableWidget;

namespace spark3d::ui::desktop {

/// Checks the files of a change order and lists what should be looked at before their release. Nothing of it is stored.
class PdmOrderChecks final : public QWidget {
    Q_OBJECT

public:
    PdmOrderChecks(PdmSession& session, QWidget* parent);
    ~PdmOrderChecks() override;

    /// Keeps the findings when these files in these versions are the ones that it checked.
    void SetFiles(const std::vector<services::pdm::OrderFile>& files);
    /// Begins, unless these files are checked already.
    void Start();
    /// What the checks said, in a sentence for the window that asks for the next step. Empty without files.
    [[nodiscard]] QString Said() const;

private:
    struct Checked {
        services::pdm::Id file = 0;
        int version = 0;
        QString path;
        bool operator==(const Checked&) const = default;
    };
    enum class Step { Waiting, Working, Done };
    void Next();
    void Check(const Checked& file, int number);
    void Took(const Checked& file, const std::vector<ReleaseFinding>& found);
    void SayState();

    PdmSession& session_;
    QTableWidget* table_ = nullptr;
    QPushButton* button_ = nullptr;
    QLabel* state_ = nullptr;
    std::vector<Checked> files_;
    std::size_t next_ = 0;
    Step step_ = Step::Waiting;
    int errors_ = 0;
    int warnings_ = 0;
    std::shared_ptr<std::atomic<int>> asked_ = std::make_shared<std::atomic<int>>(0); // Checks of older numbers stop.
};

} // namespace spark3d::ui::desktop
