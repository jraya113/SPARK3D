#include "spark3d/viewport/measurement.hpp"

#include <QCoreApplication>
#include <QLocale>

#include <algorithm>
#include <cmath>

namespace spark3d::viewport {

namespace {

QString Tr(const char* text) {
    return QCoreApplication::translate("Measurement", text);
}

QString Length(double mm) {
    return Tr("%1 mm").arg(NumberText(mm));
}

QString Angle(double degrees) {
    return Tr("%1°").arg(NumberText(degrees, 2));
}

std::optional<kernel::MeasuredItem> ItemOf(const document::ICommandSession& session, const SelectionInfo& item) {
    using Kind = kernel::MeasuredItem::Kind;
    const auto shape = session.GetBodyShape(item.bodyId);
    if (!shape || item.kind == SelectionKind::None) {
        return std::nullopt;
    }
    if (item.kind == SelectionKind::Body) {
        return kernel::MeasuredItem{shape.value, Kind::Body, -1};
    }
    const bool face = item.kind == SelectionKind::Face;
    const auto index = face ? session.ResolveFaceIndex(item.bodyId, item.subId)
                            : session.ResolveEdgeIndex(item.bodyId, item.subId);
    if (!index) {
        return std::nullopt;
    }
    return kernel::MeasuredItem{shape.value, face ? Kind::Face : Kind::Edge, *index};
}

} // namespace

QString NumberText(double value, int decimals) {
    const double scale = std::pow(10.0, decimals);
    const double rounded = std::round(value * scale) / scale;
    return QLocale().toString(rounded == 0.0 ? 0.0 : rounded, 'f', QLocale::FloatingPointShortest); // No "-0"
}

Measurement Measure(const document::ICommandSession& session, const std::vector<SelectionInfo>& items) {
    Measurement out;
    std::vector<kernel::MeasuredItem> measured;
    for (const auto& item : items) {
        auto found = ItemOf(session, item);
        if (!found) {
            out.error = Tr("This part of the model no longer exists.");
            return out;
        }
        measured.push_back(std::move(*found));
    }
    const auto add = [&out](const char* label, QString value) { out.rows.push_back({Tr(label), std::move(value)}); };
    if (measured.size() == 1) {
        const auto size = kernel::MeasureSize(measured.front());
        if (!size) {
            out.error = QString::fromStdString(size.error);
            return out;
        }
        const auto& s = size.value;
        if (s.length) add(QT_TRANSLATE_NOOP("Measurement", "Length"), Length(*s.length));
        if (s.radius) {
            add(QT_TRANSLATE_NOOP("Measurement", "Radius"), Length(*s.radius));
            add(QT_TRANSLATE_NOOP("Measurement", "Diameter"), Length(2.0 * *s.radius));
        }
        if (s.arcDegrees) add(QT_TRANSLATE_NOOP("Measurement", "Arc angle"), Angle(*s.arcDegrees));
        if (s.area) add(QT_TRANSLATE_NOOP("Measurement", "Area"), Tr("%1 mm²").arg(NumberText(*s.area)));
        if (s.perimeter) add(QT_TRANSLATE_NOOP("Measurement", "Perimeter"), Length(*s.perimeter));
        if (s.volume) add(QT_TRANSLATE_NOOP("Measurement", "Volume"), Tr("%1 mm³").arg(NumberText(*s.volume)));
        if (s.box) {
            add(QT_TRANSLATE_NOOP("Measurement", "Size"),
                Tr("%1 × %2 × %3 mm").arg(NumberText(s.box->SizeX()), NumberText(s.box->SizeY()), NumberText(s.box->SizeZ())));
        }
    } else if (measured.size() == 2) {
        const auto between = kernel::MeasureSeparation(measured.front(), measured.back());
        if (!between) {
            out.error = QString::fromStdString(between.error);
            return out;
        }
        const auto& [distance, from, to, angle, centers] = between.value;
        add(QT_TRANSLATE_NOOP("Measurement", "Distance"), Length(distance));
        if (centers) add(QT_TRANSLATE_NOOP("Measurement", "Between centers"), Length(*centers));
        if (angle) add(QT_TRANSLATE_NOOP("Measurement", "Angle"), Angle(*angle));
        if (distance > 1.0e-6) {
            add(QT_TRANSLATE_NOOP("Measurement", "Along X, Y, Z"),
                Tr("%1, %2, %3 mm")
                    .arg(NumberText(std::abs(to.x - from.x)), NumberText(std::abs(to.y - from.y)),
                         NumberText(std::abs(to.z - from.z))));
        }
        out.separation = between.value;
    }
    return out;
}

QString ShortSize(const document::ICommandSession& session, const SelectionInfo& item) {
    const auto measured = ItemOf(session, item);
    const auto size = measured ? kernel::MeasureSize(*measured) : kernel::Result<kernel::ItemSize>{};
    if (!size) {
        return {};
    }
    if (size.value.box) {
        const auto& box = *size.value.box;
        return Tr("%1 × %2 × %3 mm")
            .arg(NumberText(box.SizeX(), 1), NumberText(box.SizeY(), 1), NumberText(box.SizeZ(), 1));
    }
    if (size.value.radius) {
        return Tr("R %1 mm").arg(NumberText(*size.value.radius, 2));
    }
    if (size.value.length) {
        return Tr("%1 mm").arg(NumberText(*size.value.length, 2));
    }
    return size.value.area ? Tr("%1 mm²").arg(NumberText(*size.value.area, 1)) : QString();
}

} // namespace spark3d::viewport
