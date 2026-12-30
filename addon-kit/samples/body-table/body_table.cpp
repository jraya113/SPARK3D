// A sample add-on: a table in a panel, a file, and a feature in the part.
#include "spark3d/addon/addon.hpp"

#include <QFile>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>

namespace {

using spark3d::addon::Error;

const QStringList kColumns{"Body", "Volume in cm³", "X in mm", "Y in mm", "Z in mm"};

class BodyTable final : public spark3d::addon::Addon {
public:
    using Addon::Addon;

    void Run(std::string_view command, const std::string& values) override {
        if (command == "show") {
            ShowTable();
        } else if (command == "block") {
            AddBlock(QJsonDocument::fromJson(QByteArray::fromStdString(values))["room"].toDouble());
        }
    }

    void Changed(std::string_view what) override {
        if (what == "document" && table_) {
            Fill();
        }
    }

private:
    /// Calls a function of SPARK3D with Qt's types for JSON.
    QJsonDocument Ask(const std::string& function, const QJsonObject& arguments = {}) const {
        const auto answer = host.Call(function, QJsonDocument(arguments).toJson().toStdString());
        return QJsonDocument::fromJson(QByteArray::fromStdString(answer));
    }
    QJsonArray Bodies() const {
        const auto kind = Ask("document.info")["kind"].toString();
        return kind == "part" || kind == "assembly" ? Ask("model.list_bodies").array() : QJsonArray();
    }

    void ShowTable() {
        if (!table_) {
            auto* panel = new QWidget;
            auto* layout = new QVBoxLayout(panel);
            table_ = new QTableWidget(0, static_cast<int>(kColumns.size()), panel);
            table_->setHorizontalHeaderLabels(kColumns);
            table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
            table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
            auto* save = new QPushButton("Save as Table...", panel);
            QObject::connect(save, &QPushButton::clicked, panel, [this]() { Save(); });
            layout->addWidget(table_);
            layout->addWidget(save);
            Fill();
            host.ShowPanel("table", "Body Table", panel); // SPARK3D deletes it.
        } else {
            host.ShowPanel("table", "Body Table", nullptr); // Brings it back when it was closed.
        }
    }

    void Fill() {
        const auto bodies = Bodies();
        table_->setRowCount(static_cast<int>(bodies.size()));
        for (int row = 0; row < bodies.size(); ++row) {
            const auto body = bodies[row].toObject();
            const auto size = body["box"]["size"].toArray();
            const std::array<QString, 5> cells{body["name"].toString(), QString::number(body["volume"].toDouble() / 1000.0, 'f', 2),
                                               QString::number(size[0].toDouble(), 'f', 1), QString::number(size[1].toDouble(), 'f', 1),
                                               QString::number(size[2].toDouble(), 'f', 1)};
            for (int column = 0; column < static_cast<int>(cells.size()); ++column) {
                table_->setItem(row, column, new QTableWidgetItem(cells[static_cast<std::size_t>(column)]));
            }
        }
    }

    // Runs from a button of the panel, where nobody shows the text of an exception.
    void Save() {
        try {
            const auto file = Ask("ui.choose_file", {{"kind", "save"}, {"title", "Save as Table"}, {"name", "bodies.csv"}, {"filter", "Tables (*.csv)"}})["file"].toString();
            if (file.isEmpty()) {
                return;
            }
            QFile out(file);
            if (!out.open(QIODevice::WriteOnly) || out.write(AsText().toUtf8()) < 0 || !out.flush()) {
                throw Error("The table was not saved. " + out.errorString().toStdString());
            }
            Ask("ui.status", {{"text", "Saved " + file}});
        } catch (const Error& problem) {
            Ask("ui.message", {{"kind", "warning"}, {"title", "Body Table"}, {"text", problem.what()}});
        }
    }
    QString AsText() const {
        QString text = kColumns.join(';') + '\n';
        for (int row = 0; row < table_->rowCount(); ++row) {
            QStringList cells;
            for (int column = 0; column < table_->columnCount(); ++column) {
                cells << '"' + table_->item(row, column)->text().replace('"', "\"\"") + '"';
            }
            text += cells.join(';') + '\n';
        }
        return text;
    }

    void AddBlock(double room) {
        std::array<double, 3> low{};
        std::array<double, 3> high{};
        const auto bodies = Bodies();
        if (bodies.isEmpty()) {
            throw Error("There is no body yet.");
        }
        for (int i = 0; i < bodies.size(); ++i) {
            const auto box = bodies[i].toObject()["box"].toObject();
            for (int axis = 0; axis < 3; ++axis) {
                const auto at = static_cast<std::size_t>(axis);
                const double from = box["min"][axis].toDouble();
                const double to = box["max"][axis].toDouble();
                low[at] = i == 0 ? from : std::min(low[at], from);
                high[at] = i == 0 ? to : std::max(high[at], to);
            }
        }
        Ask("model.add_feature", {{"type", "Box"}, {"name", "Block"},
                                  {"dx", high[0] - low[0] + 2 * room}, {"dy", high[1] - low[1] + 2 * room}, {"dz", high[2] - low[2] + 2 * room},
                                  {"origin", QJsonArray{low[0] - room, low[1] - room, low[2] - room}}});
    }

    QPointer<QTableWidget> table_; // Becomes null when SPARK3D deletes the panel.
};

} // namespace

SPARK3D_ADDON(BodyTable)
