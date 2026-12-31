#pragma once

#include "spark3d/document/part_parameters.hpp"

#include <QTableWidget>

#include <functional>
#include <string>
#include <vector>

class QLineEdit;

namespace spark3d::ui::desktop {

/// Every parameter of every placed part, in the Parameters window of an assembly.
class PartParameterPage final : public QTableWidget {
    Q_OBJECT

public:
    using Set = std::function<void(const std::string& name, const std::string& formula)>;

    PartParameterPage(const document::ICommandSession& session, document::ComponentLibrary& library, const QLineEdit& search, Set set, QWidget* parent);

    /// As the parts are now
    void Fill();

private:
    void Sift(const QString& wanted);
    void Take(const QTableWidgetItem& item);

    const document::ICommandSession& session_;
    document::ComponentLibrary& library_;
    Set set_;
    QString wanted_;
    std::vector<document::PlacedParameter> shown_; // By row
};

} // namespace spark3d::ui::desktop
