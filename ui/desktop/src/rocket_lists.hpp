#pragma once

#include "spark3d/rocketry/motor.hpp"
#include "spark3d/rocketry/parts_catalog.hpp"

#include <QString>
#include <QStringList>

#include <optional>
#include <vector>

class QTreeWidgetItem;
class QWidget;

namespace spark3d::ui::desktop {

/// The motors that come with SPARK3D.
[[nodiscard]] const std::vector<rocketry::Motor>& ReadyMotors();
/// The rocket parts that come with SPARK3D.
[[nodiscard]] const std::vector<rocketry::CatalogPart>& ReadyParts();

/// The letter for the total impulse, as in the name of the motor where it has one.
[[nodiscard]] QString MotorClass(const rocketry::Motor& motor);

struct ListRow {
    std::size_t index = 0; ///< In the list that the row comes from.
    QStringList cells;
};

/// A row whose columns sort numbers by value.
[[nodiscard]] QTreeWidgetItem* NewRow(const QStringList& cells);

/// Shows rows with a search field and returns the index of the chosen one.
[[nodiscard]] std::optional<std::size_t> ChooseRow(QWidget* parent, const QString& title, const QStringList& columns,
                                                   const std::vector<ListRow>& rows, const QString& note);

/// Asks for a motor. With `largest` above 0, only those up to that diameter in meters are shown.
[[nodiscard]] const rocketry::Motor* ChooseReadyMotor(QWidget* parent, double largest);
[[nodiscard]] const rocketry::CatalogPart* ChooseReadyPart(QWidget* parent, rocketry::CatalogKind kind);

} // namespace spark3d::ui::desktop
