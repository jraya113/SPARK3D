#pragma once

#include "pdm_session.hpp"

#include <QObject>

#include <vector>

class QTableWidget;
class QTabWidget;

namespace spark3d::ui::desktop {

/// The work instructions of Instructor that belong to the selected file, as a tab of the details. The tab is only there
/// when there are some.
class PdmInstructions final : public QObject {
    Q_OBJECT

public:
    PdmInstructions(PdmSession& session, QTabWidget& tabs, QObject* parent);
    void Show(const services::pdm::FileDetails& details);
    void Clear();

signals:
    void Open(services::pdm::Id file, const QString& path);

private:
    void Fill(const std::vector<services::pdm::FileInfo>& files, int latest);

    PdmSession& session_;
    QTabWidget& tabs_;
    QTableWidget* table_ = nullptr;
    int asked_ = 0;
};

} // namespace spark3d::ui::desktop
