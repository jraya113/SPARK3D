#pragma once

#include "spark3d/recognition/shape_signature.hpp"
#include "spark3d/services/pdm/vault_types.hpp"

#include <QDialog>

#include <optional>
#include <string>
#include <utility>
#include <vector>

class QLabel;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace spark3d::ui::desktop {

class PdmPage;

/// Same Shape: files of the vault with the shape of one of them, or all parts that are there more than once.
class PdmSameShapeDialog final : public QDialog {
    Q_OBJECT

public:
    PdmSameShapeDialog(PdmPage& page, std::optional<services::pdm::FileInfo> wanted, QWidget* parent);
    /// The files to show in the list: the chosen ones, or all.
    [[nodiscard]] const std::vector<services::pdm::Id>& Found() const { return found_; }
    void accept() override;
    void reject() override;

private:
    struct Known {
        services::pdm::ShapeInfo file;
        recognition::ShapeSignature shape;
    };
    void Build();
    void Start();
    void Take(const std::vector<services::pdm::ShapeInfo>& shapes);
    void Show();
    void ShowLike(const Known& wanted);
    void ShowRepeated();
    void Add(const QString& first, const Known& each, const QString& size);
    void Say(const QString& text, bool problem = false);

    PdmPage& page_;
    std::optional<services::pdm::FileInfo> wanted_;
    std::vector<Known> known_;
    std::size_t others_ = 0; // That cannot be compared
    std::vector<services::pdm::Id> found_;
    bool running_ = false;
    QSpinBox* least_ = nullptr;
    QTableWidget* files_ = nullptr;
    QLabel* state_ = nullptr;
    QPushButton* show_ = nullptr;
};

/// Groups of shapes that are the same in form and size, each with at least two. Gives their places in `shapes`, the
/// largest groups first.
[[nodiscard]] std::vector<std::vector<std::size_t>> RepeatedShapes(const std::vector<recognition::ShapeSignature>& shapes);

} // namespace spark3d::ui::desktop
