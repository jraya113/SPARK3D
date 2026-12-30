#pragma once

#include "spark3d/document/custom_parts.hpp"

#include <QDialog>
#include <QStringList>

#include <optional>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;

namespace spark3d::ui::desktop {

/// Asks for what the Content Center says about a custom part.
class CustomPartForm final : public QDialog {
    Q_OBJECT

public:
    /// Without `hasName` it asks for what several parts have in common.
    CustomPartForm(const QString& title, const document::CustomPart& start, const QStringList& processes, bool hasName, QWidget* parent);

    [[nodiscard]] document::CustomPart Part() const;
    /// Nothing when the parts keep the material of their files.
    [[nodiscard]] std::optional<materials::Material> Material() const;

private:
    void Accept();

    document::CustomPart start_;
    bool hasName_ = true;
    QLineEdit* name_ = nullptr;
    QComboBox* process_ = nullptr;
    QLineEdit* number_ = nullptr;
    QLineEdit* supplier_ = nullptr;
    QLineEdit* material_ = nullptr;
    QPlainTextEdit* notes_ = nullptr;
    QLabel* message_ = nullptr;
};

} // namespace spark3d::ui::desktop
