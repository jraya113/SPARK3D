// How the lines, texts and dimensions of a drawing look
#include "drawing_style_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "drawing_panel.hpp"
#include "parameter_dialog.hpp"
#include "value_box.hpp"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using drawing::Drawing;
using drawing::LayerLook;
using drawing::Pen;
using drawing::Sheet;
using drawing::Styles;

namespace {

constexpr std::array kWidths{0.0, 0.13, 0.18, 0.25, 0.35, 0.5, 0.7, 1.0}; // mm. 0 for the usual one

QString NameOfPen(Pen pen) {
    switch (pen) {
    case Pen::Outline: return DesktopWorkspace::tr("Visible edges");
    case Pen::Tangent: return DesktopWorkspace::tr("Edges between smooth faces");
    case Pen::Hidden: return DesktopWorkspace::tr("Hidden edges");
    case Pen::Center: return DesktopWorkspace::tr("Center lines");
    case Pen::Thin: return DesktopWorkspace::tr("Dimensions, notes and hatching");
    case Pen::Cut: return DesktopWorkspace::tr("Cutting lines");
    case Pen::Frame: return DesktopWorkspace::tr("Border and tables");
    case Pen::Phantom: return DesktopWorkspace::tr("Other positions of parts");
    case Pen::Text: break;
    }
    return DesktopWorkspace::tr("Texts");
}

QIcon Swatch(const QColor& color) {
    QPixmap picture(16, 16);
    picture.fill(color);
    return picture;
}

/// The entry with this color. Adds it when there is none.
int EntryOf(QComboBox& colors, const std::optional<drawing::Color>& color) {
    if (!color) {
        return 0;
    }
    const QColor wanted(color->red, color->green, color->blue);
    for (int i = 1; i < colors.count(); ++i) {
        if (colors.itemData(i).value<QColor>() == wanted) {
            return i;
        }
    }
    colors.addItem(Swatch(wanted), wanted.name(), wanted);
    return colors.count() - 1;
}

/// The name of a style after the user typed `typed`: another one cannot have it already.
template <typename Named>
bool MayBeCalled(const std::vector<Named>& all, std::size_t index, const std::string& typed) {
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (i != index && all[i].name == typed) {
            return false;
        }
    }
    return !typed.empty();
}

template <typename Named>
std::vector<std::string> TakenNames(const std::vector<Named>& all) {
    std::vector<std::string> names;
    for (const auto& each : all) {
        names.push_back(each.name);
    }
    return names;
}

/// Gives the drawing these styles. What had one that is gone looks as usual again, whoever gets its number later.
void Use(Drawing& drawing, const Styles& styles, const std::set<int>& gone) {
    drawing.styles = styles;
    for (auto& sheet : drawing.sheets) {
        for (auto& dimension : sheet.dimensions) {
            dimension.style = gone.contains(dimension.style) ? 0 : dimension.style;
        }
        for (auto& note : sheet.notes) {
            note.style = gone.contains(note.style) ? 0 : note.style;
        }
        std::erase_if(sheet.layers, [&](const auto& pair) { return gone.contains(pair.second); });
    }
}

} // namespace

void DrawingStyleCommands::OnDrawingStyles() {
    workspace_.GoToSheet();
    workspace_.drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    enum { kDimensions,
           kTexts };
    Styles styles = workspace_.drawing_.Get().styles;
    std::set<int> gone;
    int nextId = drawing::NextStyleId(styles);

    ParameterDialog panel(tr("Styles"), &workspace_);
    auto* kind = panel.AddChoice(QStringLiteral("kind"), tr("Styles of:"), {tr("Dimensions"), tr("Texts")});
    auto* which = panel.AddChoice(QStringLiteral("which"), tr("Style:"), {});
    auto* another = panel.AddButton(QStringLiteral("newStyle"), tr("New Style"));
    auto* remove = panel.AddButton(QStringLiteral("deleteStyle"), tr("Delete Style"));
    auto* name = panel.AddText(QStringLiteral("name"), tr("Name:"), QString());
    QStringList fonts;
    for (const auto& font : drawing::kFonts) {
        fonts << QString::fromLatin1(font.name);
    }
    auto* font = panel.AddChoice(QStringLiteral("font"), tr("Font:"), fonts);
    auto* height = panel.AddLength(QStringLiteral("height"), tr("Letter height:"), 3.5, 1.0, 50.0);
    auto* bold = panel.AddCheck(QStringLiteral("bold"), tr("Bold"), false);
    auto* italic = panel.AddCheck(QStringLiteral("italic"), tr("Italic"), false);
    auto* place = panel.AddChoice(QStringLiteral("place"), tr("Text is:"), {tr("As the standard says"), tr("Above the line"), tr("In the line")});
    auto* decimals = panel.AddCount(QStringLiteral("decimals"), tr("Decimals of new ones:"), 2, 0, 6);
    auto* other = panel.AddCheck(QStringLiteral("otherUnit"), tr("Also in inches or millimeters"), false);
    auto* head = panel.AddChoice(QStringLiteral("head"), tr("Arrows:"), {tr("Filled"), tr("Open"), tr("Dots"), tr("Slashes")});
    auto* arrow = panel.AddLength(QStringLiteral("arrow"), tr("Size of the arrows:"), 3.0, 0.5, 20.0);
    auto* gap = panel.AddLength(QStringLiteral("gap"), tr("Gap to the part:"), 1.0, 0.0, 20.0);
    auto* overshoot = panel.AddLength(QStringLiteral("overshoot"), tr("Past the arrow:"), 1.5, 0.0, 20.0);
    auto* clears = panel.AddCheck(QStringLiteral("clearsTexts"), tr("Lines leave gaps around texts"), styles.clearsTexts);
    auto* note = panel.AddNote(QStringLiteral("note"));

    int shownKind = -1; // What the fields say now
    int shown = -1;
    bool isLoading = false;
    const auto isOfTexts = [&]() { return kind->currentIndex() == kTexts; };
    const auto load = [&]() {
        isLoading = true;
        if (const auto names = isOfTexts() ? TakenNames(styles.texts) : TakenNames(styles.dimensions); shownKind != kind->currentIndex() || which->count() != static_cast<int>(names.size())) {
            const int wanted = shownKind == kind->currentIndex() ? which->currentIndex() : 0;
            const QSignalBlocker quiet(which);
            which->clear();
            for (const auto& each : names) {
                which->addItem(QString::fromStdString(each));
            }
            which->setCurrentIndex(std::clamp(wanted, 0, which->count() - 1));
        }
        shownKind = kind->currentIndex();
        shown = which->currentIndex();
        const auto index = static_cast<std::size_t>(shown);
        const auto both = [&](const auto& style) {
            name->setText(QString::fromStdString(style.name));
            font->setCurrentIndex(std::max(0, font->findText(QString::fromStdString(style.font))));
            height->setValue(style.height);
        };
        if (isOfTexts()) {
            const auto& style = styles.texts[index];
            both(style);
            bold->setChecked(style.isBold);
            italic->setChecked(style.isItalic);
        } else {
            const auto& style = styles.dimensions[index];
            both(style);
            place->setCurrentIndex(static_cast<int>(style.place));
            decimals->setValue(style.decimals);
            other->setChecked(style.hasOtherUnit);
            head->setCurrentIndex(static_cast<int>(style.head));
            arrow->setValue(style.arrow);
            gap->setValue(style.gap);
            overshoot->setValue(style.overshoot);
        }
        for (QWidget* input : std::initializer_list<QWidget*>{bold, italic}) {
            panel.SetShown(input, isOfTexts());
        }
        for (QWidget* input : std::initializer_list<QWidget*>{place, decimals, other, head, arrow, gap, overshoot, clears}) {
            panel.SetShown(input, !isOfTexts());
        }
        panel.SetShown(which, which->count() > 1);
        panel.SetShown(remove, shown > 0);
        note->setText(shown == 0 ? tr("Everything without another style looks like this.") : tr("Double-click a dimension or a text, or right-click it, to give it this style."));
        isLoading = false;
    };
    const auto store = [&]() {
        const auto index = static_cast<std::size_t>(shown);
        const auto both = [&](auto& all) -> auto& {
            auto& style = all[index];
            if (const std::string typed = name->text().trimmed().toStdString(); MayBeCalled(all, index, typed)) {
                style.name = typed;
                which->setItemText(shown, QString::fromStdString(typed));
            }
            style.font = font->currentText().toStdString();
            style.height = height->value();
            return style;
        };
        if (isOfTexts()) {
            auto& style = both(styles.texts);
            style.isBold = bold->isChecked();
            style.isItalic = italic->isChecked();
        } else {
            auto& style = both(styles.dimensions);
            style.place = static_cast<drawing::TextPlace>(std::max(0, place->currentIndex()));
            style.decimals = decimals->value();
            style.hasOtherUnit = other->isChecked();
            style.head = static_cast<drawing::ArrowHead>(std::max(0, head->currentIndex()));
            style.arrow = arrow->value();
            style.gap = gap->value();
            style.overshoot = overshoot->value();
            styles.clearsTexts = clears->isChecked();
        }
    };
    const auto checkName = [&]() {
        const std::string typed = name->text().trimmed().toStdString();
        const auto index = static_cast<std::size_t>(shown);
        const bool isGood = isOfTexts() ? MayBeCalled(styles.texts, index, typed) : MayBeCalled(styles.dimensions, index, typed);
        return isGood ? QString() : tr("Give the style a name that no other one has.");
    };
    connect(another, &QPushButton::clicked, &panel, [&]() {
        const auto copy = [&](auto& all) { // Like the one that is shown
            auto style = all[static_cast<std::size_t>(shown)];
            style.id = nextId++;
            style.name = drawing::FreeStyleName(TakenNames(all), tr("New Style").toStdString());
            all.push_back(std::move(style));
        };
        isOfTexts() ? copy(styles.texts) : copy(styles.dimensions);
        load();
        which->setCurrentIndex(which->count() - 1);
        name->setFocus();
        name->selectAll();
    });
    connect(remove, &QPushButton::clicked, &panel, [&]() {
        const auto erase = [&](auto& all) {
            gone.insert(all[static_cast<std::size_t>(shown)].id);
            all.erase(all.begin() + shown);
        };
        if (shown > 0) {
            isOfTexts() ? erase(styles.texts) : erase(styles.dimensions);
            load();
            emit panel.ValueChanged();
        }
    });
    load();
    panel.SetCheck(checkName);
    const auto show = [&]() {
        if (isLoading) {
            return;
        }
        if (shownKind != kind->currentIndex() || shown != which->currentIndex()) {
            load();
        } else {
            store();
        }
        panel.SetMessage(checkName());
    };
    workspace_.RunDrawingPanel(panel, tr("Styles"), [&](Drawing& drawing, Sheet&) { Use(drawing, styles, gone); }, show);
}

void DrawingStyleCommands::OnDrawingLayers(int item) {
    workspace_.GoToSheet();
    workspace_.drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    Styles styles = workspace_.drawing_.Get().styles;
    std::set<int> gone;
    int nextId = drawing::NextStyleId(styles);
    constexpr int kUsual = static_cast<int>(drawing::kPens.size());
    const auto addLayer = [&]() {
        styles.layers.push_back({nextId++, drawing::FreeStyleName(TakenNames(styles.layers), tr("New Layer").toStdString()), {}});
    };
    if (item != 0) {
        addLayer();
    }
    const int added = item == 0 ? 0 : styles.layers.back().id;

    ParameterDialog panel(tr("Layers"), &workspace_);
    auto* which = panel.AddChoice(QStringLiteral("which"), tr("Layer:"), {});
    auto* another = panel.AddButton(QStringLiteral("newLayer"), tr("New Layer"));
    auto* remove = panel.AddButton(QStringLiteral("deleteLayer"), tr("Delete Layer"));
    auto* name = panel.AddText(QStringLiteral("name"), tr("Name:"), QString());
    auto* isShown = panel.AddCheck(QStringLiteral("shown"), tr("On the sheet and on paper"), true);
    auto* color = panel.AddChoice(QStringLiteral("color"), tr("Color:"), {tr("As usual")});
    for (const auto& [text, value] : {std::pair{tr("Black"), QColor(0, 0, 0)}, std::pair{tr("Gray"), QColor(128, 128, 128)}, std::pair{tr("Red"), QColor(200, 0, 0)},
                                      std::pair{tr("Orange"), QColor(220, 110, 0)}, std::pair{tr("Green"), QColor(0, 128, 0)}, std::pair{tr("Blue"), QColor(0, 70, 200)},
                                      std::pair{tr("Purple"), QColor(130, 0, 160)}}) {
        color->addItem(Swatch(value), text, value);
    }
    auto* moreColors = panel.AddButton(QStringLiteral("anotherColor"), tr("Another Color..."));
    auto* width = panel.AddChoice(QStringLiteral("width"), tr("Line width:"), {});
    const auto addWidth = [&](double value) { width->addItem(value > 0.0 ? tr("%1 mm").arg(value) : tr("As usual"), value); };
    std::for_each(kWidths.begin(), kWidths.end(), addWidth);
    auto* pattern = panel.AddChoice(QStringLiteral("pattern"), tr("Line type:"), {tr("As usual"), tr("Solid"), tr("Dashed"), tr("Dotted"), tr("Center line"), tr("Dash and two dots")});
    auto* note = panel.AddNote(QStringLiteral("note"));

    int shown = -1;
    bool isLoading = false;
    const auto lookOf = [&](int index) -> LayerLook& {
        return index < kUsual ? styles.pens[drawing::kPens[static_cast<std::size_t>(index)]] : styles.layers[static_cast<std::size_t>(index - kUsual)].look;
    };
    const auto load = [&]() {
        isLoading = true;
        if (const int count = kUsual + static_cast<int>(styles.layers.size()); which->count() != count) {
            const int wanted = std::max(0, which->currentIndex());
            const QSignalBlocker quiet(which);
            which->clear();
            for (const Pen pen : drawing::kPens) {
                which->addItem(NameOfPen(pen));
            }
            for (const auto& layer : styles.layers) {
                which->addItem(QString::fromStdString(layer.name));
            }
            which->setCurrentIndex(std::min(wanted, count - 1));
        }
        shown = which->currentIndex();
        const bool isOwn = shown >= kUsual;
        const bool hasLines = isOwn || drawing::kPens[static_cast<std::size_t>(shown)] != Pen::Text;
        const LayerLook look = lookOf(shown);
        name->setText(which->currentText());
        isShown->setChecked(look.isShown);
        color->setCurrentIndex(EntryOf(*color, look.color));
        int entry = -1;
        for (int i = 0; i < width->count(); ++i) {
            entry = std::abs(width->itemData(i).toDouble() - look.width) < 1.0e-6 ? i : entry;
        }
        if (entry < 0) { // From a template
            addWidth(look.width);
            entry = width->count() - 1;
        }
        width->setCurrentIndex(entry);
        pattern->setCurrentIndex(static_cast<int>(look.pattern));
        panel.SetShown(name, isOwn);
        panel.SetShown(remove, isOwn);
        panel.SetShown(width, hasLines);
        panel.SetShown(pattern, hasLines);
        note->setText(isOwn ? tr("Right-click a dimension, a note or a line on the sheet to put it on this layer.") : tr("All lines of this kind look like this, unless they are on another layer."));
        isLoading = false;
    };
    const auto checkName = [&]() {
        return shown < kUsual || MayBeCalled(styles.layers, static_cast<std::size_t>(shown - kUsual), name->text().trimmed().toStdString())
                   ? QString()
                   : tr("Give the layer a name that no other one has.");
    };
    const auto store = [&]() {
        auto& look = lookOf(shown);
        look.isShown = isShown->isChecked();
        look.color.reset();
        if (const auto chosen = color->currentData().value<QColor>(); color->currentIndex() > 0) {
            look.color = drawing::Color{static_cast<std::uint8_t>(chosen.red()), static_cast<std::uint8_t>(chosen.green()), static_cast<std::uint8_t>(chosen.blue())};
        }
        look.width = width->currentData().toDouble();
        look.pattern = static_cast<drawing::LinePattern>(std::max(0, pattern->currentIndex()));
        if (shown >= kUsual && checkName().isEmpty()) {
            styles.layers[static_cast<std::size_t>(shown - kUsual)].name = name->text().trimmed().toStdString();
            which->setItemText(shown, name->text().trimmed());
        }
    };
    connect(another, &QPushButton::clicked, &panel, [&]() {
        addLayer();
        load();
        which->setCurrentIndex(which->count() - 1);
        name->setFocus();
        name->selectAll();
    });
    connect(remove, &QPushButton::clicked, &panel, [&]() {
        if (shown >= kUsual) {
            const auto layer = styles.layers.begin() + (shown - kUsual);
            gone.insert(layer->id);
            styles.layers.erase(layer);
            load();
            emit panel.ValueChanged();
        }
    });
    connect(moreColors, &QPushButton::clicked, &panel, [&]() {
        if (const QColor chosen = QColorDialog::getColor(color->currentData().value<QColor>(), &workspace_); chosen.isValid()) {
            color->setCurrentIndex(EntryOf(*color, drawing::Color{static_cast<std::uint8_t>(chosen.red()), static_cast<std::uint8_t>(chosen.green()), static_cast<std::uint8_t>(chosen.blue())}));
        }
    });
    load();
    if (item != 0) {
        which->setCurrentIndex(which->count() - 1);
        load();
        name->setFocus();
        name->selectAll();
    }
    panel.SetCheck(checkName);
    const auto show = [&]() {
        if (isLoading) {
            return;
        }
        shown != which->currentIndex() ? load() : store();
        panel.SetMessage(checkName());
    };
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        Use(drawing, styles, gone);
        std::erase_if(drawing.styles.pens, [](const auto& pair) { return pair.second == LayerLook{}; });
        if (item != 0 && !gone.contains(added)) {
            sheet.layers[item] = added;
        }
    };
    workspace_.RunDrawingPanel(panel, tr("Layers"), change, show);
}

void DrawingStyleCommands::AddLookMenus(QMenu& menu, int id) {
    const auto& sheet = workspace_.drawingCanvas_->CurrentSheet();
    if (drawing::FindView(sheet, id) || drawing::FindMagnet(sheet, id) || drawing::FindPicture(sheet, id)) {
        return;
    }
    menu.addSeparator();
    const auto add = [this](QMenu& in, const QString& text, bool isOn, const QString& step, std::function<void(Sheet&)> change) {
        auto* action = in.addAction(text, this, [this, step, change = std::move(change)]() { workspace_.drawingCanvas_->Edit(step, [&](Drawing&, Sheet& on) { change(on); }); });
        action->setCheckable(true);
        action->setChecked(isOn);
    };
    const auto& styles = workspace_.drawing_.Get().styles;
    auto* layers = menu.addMenu(tr("Layer"));
    const auto on = sheet.layers.find(id);
    const int now = on == sheet.layers.end() ? 0 : on->second;
    add(*layers, tr("As usual"), now == 0, tr("Layer"), [id](Sheet& changed) { changed.layers.erase(id); });
    for (const auto& layer : styles.layers) {
        add(*layers, QString::fromStdString(layer.name), now == layer.id, tr("Layer"), [id, to = layer.id](Sheet& changed) { changed.layers[id] = to; });
    }
    layers->addSeparator();
    layers->addAction(tr("New Layer..."), this, [this, id]() { ParameterDialog::RunCommand(&workspace_, [this, id]() { OnDrawingLayers(id); }); });

    const auto* dimension = drawing::FindDimension(sheet, id);
    const auto* note = drawing::FindNote(sheet, id);
    if (!dimension && !note) {
        return;
    }
    auto* looks = menu.addMenu(tr("Style"));
    if (dimension) {
        const int current = drawing::DimensionStyleOf(styles, dimension->style).id;
        for (const auto& style : styles.dimensions) {
            add(*looks, QString::fromStdString(style.name), style.id == current, tr("Style"), [id, to = style.id == styles.dimensions.front().id ? 0 : style.id, digits = style.decimals](Sheet& changed) {
                auto& each = *drawing::FindDimension(changed, id);
                each.style = to;
                each.decimals = digits;
            });
        }
    } else {
        const int current = drawing::TextStyleOf(styles, note->style).id;
        for (const auto& style : styles.texts) {
            add(*looks, QString::fromStdString(style.name), style.id == current, tr("Style"), [id, to = style.id == styles.texts.front().id ? 0 : style.id](Sheet& changed) {
                auto& each = *drawing::FindNote(changed, id);
                each.style = to;
                each.height = 0.0;
            });
        }
    }
    looks->addSeparator();
    looks->addAction(tr("Styles..."), this, [this]() { ParameterDialog::RunCommand(&workspace_, [this]() { OnDrawingStyles(); }); });
}

} // namespace spark3d::ui::desktop
