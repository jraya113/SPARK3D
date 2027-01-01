#pragma once

#include <QImage>
#include <QPolygonF>
#include <QWidget>

#include <string>
#include <vector>

namespace spark3d::ui::desktop {

/// What someone drew on a picture of a file. The points go from 0 to 1 over the width and the height of the picture.
struct PdmMarks {
    int page = 0; // See PreviewPages
    std::vector<QPolygonF> lines;
};
/// Empty without lines.
[[nodiscard]] std::string ToText(const PdmMarks& marks);
/// Other people sent the text, so what is wrong in it is left out.
[[nodiscard]] PdmMarks MarksFrom(const std::string& text);

/// A picture that the user can draw on with the mouse, a pen or a finger.
class PdmMarkedPicture final : public QWidget {
    Q_OBJECT

public:
    explicit PdmMarkedPicture(QWidget* parent);

    void Show(const QImage& picture, const QString& text); // The text stands in place of a picture.
    void SetMarks(PdmMarks marks);
    [[nodiscard]] const PdmMarks& Marks() const { return marks_; }
    [[nodiscard]] bool HasPicture() const { return !picture_.isNull(); }
    void SetDrawing(bool on);
    void TakeBack(); // The last line

signals:
    void Drawn();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    [[nodiscard]] QRectF Place() const; // Of the picture
    void Add(const QPointF& at);

    QImage picture_;
    QString text_;
    PdmMarks marks_;
    bool draws_ = false;
    bool isDown_ = false;
};

} // namespace spark3d::ui::desktop
