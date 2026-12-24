#pragma once

#include "spark3d/ui/phone/phone_model.hpp"

#include <QPointF>
#include <QPointer>
#include <QQuickPaintedItem>

namespace spark3d::ui::phone {

/// Shows the sheet of a drawing. Fingers move and enlarge it, and nothing changes it.
class SheetView : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(spark3d::ui::phone::PhoneModel* model READ Model WRITE SetModel NOTIFY ModelChanged)
    /// 1 when the whole sheet just fits
    Q_PROPERTY(double zoom READ Zoom NOTIFY Moved)

public:
    explicit SheetView(QQuickItem* parent = nullptr);

    [[nodiscard]] PhoneModel* Model() const { return model_; }
    void SetModel(PhoneModel* model);
    [[nodiscard]] double Zoom() const { return zoom_; }
    /// The sheet in the item, in pixels.
    [[nodiscard]] QRectF Paper() const;

    Q_INVOKABLE void fit();
    /// The place under (x, y) stays there.
    Q_INVOKABLE void enlarge(double factor, double x, double y);
    Q_INVOKABLE void move(double dx, double dy);
    /// Goes near to a place, or back to the whole sheet.
    Q_INVOKABLE void toggleZoom(double x, double y);

    void paint(QPainter* painter) override;

    static constexpr double kMostZoom = 40.0;

signals:
    void ModelChanged();
    void Moved();

protected:
    void geometryChange(const QRectF& now, const QRectF& before) override;

private:
    /// Pixels for a millimeter when the whole sheet just fits
    [[nodiscard]] double FitScale() const;
    /// Keeps the sheet on the screen.
    void Settle();

    QPointer<PhoneModel> model_;
    double zoom_ = 1.0;
    QPointF middle_{0.5, 0.5}; // Of the item, as a part of the sheet
    const void* shown_ = nullptr;
};

} // namespace spark3d::ui::phone
