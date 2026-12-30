#pragma once

#include "formula_reader.hpp"
#include "spark3d/document/length_unit.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QWidget>

#include <functional>
#include <vector>

class QGridLayout;

namespace spark3d::ui::desktop {

/// What an add-on shows beside the 3D view: notes, fields, tables and buttons that it describes as JSON.
class AddonPanel final : public QWidget {
    Q_OBJECT

public:
    AddonPanel(FormulaReader evaluator, document::LengthUnit unit, QWidget* parent = nullptr);

    /// Shows these items. One that was there before exactly like that stays, with what the person entered. Returns what
    /// is wrong with them, or an empty text. Then all stays as it was.
    [[nodiscard]] QString Show(const QJsonArray& items);
    /// What the person has entered, and the chosen row of each table, by name.
    [[nodiscard]] QJsonObject Values() const;
    /// Lengths are shown in this unit.
    void SetUnit(document::LengthUnit unit);

signals:
    void Pressed(const QString& button, const QJsonObject& values);

private:
    struct Row {
        QJsonObject item;
        QString name;
        QWidget* label = nullptr; // Beside `widget`, or null
        QWidget* widget = nullptr;
        std::function<QJsonValue()> value; // Null for notes and buttons
    };
    /// What cannot be shown throws a std::runtime_error.
    [[nodiscard]] Row Made(const QJsonObject& item);
    [[nodiscard]] Row MadeTable(const QJsonObject& item);
    [[nodiscard]] Row MadeField(const QJsonObject& item);
    void Place();

    FormulaReader evaluator_;
    document::LengthUnit unit_;
    QWidget* page_ = nullptr;
    QGridLayout* grid_ = nullptr;
    std::vector<Row> rows_;
};

} // namespace spark3d::ui::desktop
