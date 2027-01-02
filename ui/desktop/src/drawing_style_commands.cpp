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
#include <optional>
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

/// The panel for the styles of a drawing
class StylePanel {
public:
    explicit StylePanel(DrawingStyleCommands& workspace) : workspace_(workspace) {}

    void Run();

private:
    enum { kDimensions,
           kTexts };

    void BuildPanel();
    bool IsOfTexts();
    void Load();
    void Store();
    QString CheckName();
    void OnAnother();
    void OnRemove();
    void Show();

    DrawingStyleCommands& workspace_;
    Styles styles_;
    std::set<int> gone_;
    int nextId_ = 0;
    ParameterDialog panel_{DrawingStyleCommands::tr("Styles"), &workspace_.workspace_};
    QComboBox* kind_ = nullptr;
    QComboBox* which_ = nullptr;
    QPushButton* another_ = nullptr;
    QPushButton* remove_ = nullptr;
    QLineEdit* name_ = nullptr;
    QComboBox* font_ = nullptr;
    ValueBox* height_ = nullptr;
    QCheckBox* bold_ = nullptr;
    QCheckBox* italic_ = nullptr;
    QComboBox* place_ = nullptr;
    QSpinBox* decimals_ = nullptr;
    QCheckBox* other_ = nullptr;
    QComboBox* head_ = nullptr;
    ValueBox* arrow_ = nullptr;
    ValueBox* gap_ = nullptr;
    ValueBox* overshoot_ = nullptr;
    QCheckBox* clears_ = nullptr;
    QLabel* note_ = nullptr;
    int shownKind_ = -1; // What the fields say now
    int shown_ = -1;
    bool isLoading_ = false;
};

void StylePanel::Run() {
    styles_ = workspace_.workspace_.drawing_.Get().styles;
    nextId_ = drawing::NextStyleId(styles_);

    BuildPanel();

    QObject::connect(another_, &QPushButton::clicked, &panel_, [this] { OnAnother(); });
    QObject::connect(remove_, &QPushButton::clicked, &panel_, [this] { OnRemove(); });
    Load();
    panel_.SetCheck([this]() { return CheckName(); });
    workspace_.workspace_.RunDrawingPanel(
        panel_, DrawingStyleCommands::tr("Styles"), [&](Drawing& drawing, Sheet&) { Use(drawing, styles_, gone_); },
        [this]() { Show(); });
}

void StylePanel::BuildPanel() {
    kind_ = panel_.AddChoice(QStringLiteral("kind"), DrawingStyleCommands::tr("Styles of:"),
                             {DrawingStyleCommands::tr("Dimensions"), DrawingStyleCommands::tr("Texts")});
    which_ = panel_.AddChoice(QStringLiteral("which"), DrawingStyleCommands::tr("Style:"), {});
    another_ = panel_.AddButton(QStringLiteral("newStyle"), DrawingStyleCommands::tr("New Style"));
    remove_ = panel_.AddButton(QStringLiteral("deleteStyle"), DrawingStyleCommands::tr("Delete Style"));
    name_ = panel_.AddText(QStringLiteral("name"), DrawingStyleCommands::tr("Name:"), QString());
    QStringList fonts;
    for (const auto& font : drawing::kFonts) {
        fonts << QString::fromLatin1(font.name);
    }
    font_ = panel_.AddChoice(QStringLiteral("font"), DrawingStyleCommands::tr("Font:"), fonts);
    height_ = panel_.AddLength(QStringLiteral("height"), DrawingStyleCommands::tr("Letter height:"), 3.5, 1.0, 50.0);
    bold_ = panel_.AddCheck(QStringLiteral("bold"), DrawingStyleCommands::tr("Bold"), false);
    italic_ = panel_.AddCheck(QStringLiteral("italic"), DrawingStyleCommands::tr("Italic"), false);
    place_ = panel_.AddChoice(QStringLiteral("place"), DrawingStyleCommands::tr("Text is:"),
                              {DrawingStyleCommands::tr("As the standard says"), DrawingStyleCommands::tr("Above the line"),
                               DrawingStyleCommands::tr("In the line")});
    decimals_ = panel_.AddCount(QStringLiteral("decimals"), DrawingStyleCommands::tr("Decimals of new ones:"), 2, 0, 6);
    other_ = panel_.AddCheck(QStringLiteral("otherUnit"), DrawingStyleCommands::tr("Also in inches or millimeters"), false);
    head_ = panel_.AddChoice(QStringLiteral("head"), DrawingStyleCommands::tr("Arrows:"),
                             {DrawingStyleCommands::tr("Filled"), DrawingStyleCommands::tr("Open"),
                              DrawingStyleCommands::tr("Dots"), DrawingStyleCommands::tr("Slashes")});
    arrow_ = panel_.AddLength(QStringLiteral("arrow"), DrawingStyleCommands::tr("Size of the arrows:"), 3.0, 0.5, 20.0);
    gap_ = panel_.AddLength(QStringLiteral("gap"), DrawingStyleCommands::tr("Gap to the part:"), 1.0, 0.0, 20.0);
    overshoot_ = panel_.AddLength(QStringLiteral("overshoot"), DrawingStyleCommands::tr("Past the arrow:"), 1.5, 0.0, 20.0);
    clears_ = panel_.AddCheck(QStringLiteral("clearsTexts"), DrawingStyleCommands::tr("Lines leave gaps around texts"), styles_.clearsTexts);
    note_ = panel_.AddNote(QStringLiteral("note"));
}

bool StylePanel::IsOfTexts() {
    return kind_->currentIndex() == kTexts;
}

void StylePanel::Load() {
    isLoading_ = true;
    if (const auto names = IsOfTexts() ? TakenNames(styles_.texts) : TakenNames(styles_.dimensions);
        shownKind_ != kind_->currentIndex() || which_->count() != static_cast<int>(names.size())) {
        const int wanted = shownKind_ == kind_->currentIndex() ? which_->currentIndex() : 0;
        const QSignalBlocker quiet(which_);
        which_->clear();
        for (const auto& each : names) {
            which_->addItem(QString::fromStdString(each));
        }
        which_->setCurrentIndex(std::clamp(wanted, 0, which_->count() - 1));
    }
    shownKind_ = kind_->currentIndex();
    shown_ = which_->currentIndex();
    const auto index = static_cast<std::size_t>(shown_);
    const auto both = [&](const auto& style) {
        name_->setText(QString::fromStdString(style.name));
        font_->setCurrentIndex(std::max(0, font_->findText(QString::fromStdString(style.font))));
        height_->setValue(style.height);
    };
    if (IsOfTexts()) {
        const auto& style = styles_.texts[index];
        both(style);
        bold_->setChecked(style.isBold);
        italic_->setChecked(style.isItalic);
    } else {
        const auto& style = styles_.dimensions[index];
        both(style);
        place_->setCurrentIndex(static_cast<int>(style.place));
        decimals_->setValue(style.decimals);
        other_->setChecked(style.hasOtherUnit);
        head_->setCurrentIndex(static_cast<int>(style.head));
        arrow_->setValue(style.arrow);
        gap_->setValue(style.gap);
        overshoot_->setValue(style.overshoot);
    }
    for (QWidget* input : std::initializer_list<QWidget*>{bold_, italic_}) {
        panel_.SetShown(input, IsOfTexts());
    }
    for (QWidget* input : std::initializer_list<QWidget*>{place_, decimals_, other_, head_, arrow_, gap_, overshoot_, clears_}) {
        panel_.SetShown(input, !IsOfTexts());
    }
    panel_.SetShown(which_, which_->count() > 1);
    panel_.SetShown(remove_, shown_ > 0);
    note_->setText(
        shown_ == 0 ? DrawingStyleCommands::tr("Everything without another style looks like this.")
                    : DrawingStyleCommands::tr("Double-click a dimension or a text, or right-click it, to give it this style."));
    isLoading_ = false;
}

void StylePanel::Store() {
    const auto index = static_cast<std::size_t>(shown_);
    const auto both = [&](auto& all) -> auto& {
        auto& style = all[index];
        if (const std::string typed = name_->text().trimmed().toStdString(); MayBeCalled(all, index, typed)) {
            style.name = typed;
            which_->setItemText(shown_, QString::fromStdString(typed));
        }
        style.font = font_->currentText().toStdString();
        style.height = height_->value();
        return style;
    };
    if (IsOfTexts()) {
        auto& style = both(styles_.texts);
        style.isBold = bold_->isChecked();
        style.isItalic = italic_->isChecked();
    } else {
        auto& style = both(styles_.dimensions);
        style.place = static_cast<drawing::TextPlace>(std::max(0, place_->currentIndex()));
        style.decimals = decimals_->value();
        style.hasOtherUnit = other_->isChecked();
        style.head = static_cast<drawing::ArrowHead>(std::max(0, head_->currentIndex()));
        style.arrow = arrow_->value();
        style.gap = gap_->value();
        style.overshoot = overshoot_->value();
        styles_.clearsTexts = clears_->isChecked();
    }
}

QString StylePanel::CheckName() {
    const std::string typed = name_->text().trimmed().toStdString();
    const auto index = static_cast<std::size_t>(shown_);
    const bool isGood = IsOfTexts() ? MayBeCalled(styles_.texts, index, typed) : MayBeCalled(styles_.dimensions, index, typed);
    return isGood ? QString() : DrawingStyleCommands::tr("Give the style a name that no other one has.");
}

void StylePanel::OnAnother() {
    const auto copy = [&](auto& all) { // Like the one that is shown
        auto style = all[static_cast<std::size_t>(shown_)];
        style.id = nextId_++;
        style.name = drawing::FreeStyleName(TakenNames(all), DrawingStyleCommands::tr("New Style").toStdString());
        all.push_back(std::move(style));
    };
    IsOfTexts() ? copy(styles_.texts) : copy(styles_.dimensions);
    Load();
    which_->setCurrentIndex(which_->count() - 1);
    name_->setFocus();
    name_->selectAll();
}

void StylePanel::OnRemove() {
    const auto erase = [&](auto& all) {
        gone_.insert(all[static_cast<std::size_t>(shown_)].id);
        all.erase(all.begin() + shown_);
    };
    if (shown_ > 0) {
        IsOfTexts() ? erase(styles_.texts) : erase(styles_.dimensions);
        Load();
        emit panel_.ValueChanged();
    }
}

void StylePanel::Show() {
    if (isLoading_) {
        return;
    }
    if (shownKind_ != kind_->currentIndex() || shown_ != which_->currentIndex()) {
        Load();
    } else {
        Store();
    }
    panel_.SetMessage(CheckName());
}

void DrawingStyleCommands::OnDrawingStyles() {
    workspace_.GoToSheet();
    workspace_.drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    StylePanel(*this).Run();
}

/// The panel for the layers of a drawing
class LayerPanel {
public:
    LayerPanel(DrawingStyleCommands& workspace, int item, Styles& styles, std::set<int>& gone, int nextId, int kUsual)
        : workspace_(workspace), item_(item), styles_(styles), gone_(gone), nextId_(nextId), kUsual_(kUsual) {}

    void Run();

private:
    void AddLayer();
    void BuildPanel();
    void AddWidth(double value);
    LayerLook& LookOf(int index);
    void Load();
    QString CheckName();
    void Store();
    void Show();
    void Change(Drawing& drawing, Sheet& sheet);

    DrawingStyleCommands& workspace_;
    int item_;
    Styles& styles_;
    std::set<int>& gone_;
    int nextId_;
    int kUsual_;
    int added_ = 0;
    std::optional<ParameterDialog> panel_;
    QComboBox* which_ = nullptr;
    QPushButton* another_ = nullptr;
    QPushButton* remove_ = nullptr;
    QLineEdit* name_ = nullptr;
    QCheckBox* isShown_ = nullptr;
    QComboBox* color_ = nullptr;
    QPushButton* moreColors_ = nullptr;
    QComboBox* width_ = nullptr;
    QComboBox* pattern_ = nullptr;
    QLabel* note_ = nullptr;
    int shown_ = -1;
    bool isLoading_ = false;
};

void LayerPanel::Run() {
    if (item_ != 0) {
        AddLayer();
    }
    added_ = item_ == 0 ? 0 : styles_.layers.back().id;

    BuildPanel();

    QObject::connect(another_, &QPushButton::clicked, &(*panel_), [&]() {
        AddLayer();
        Load();
        which_->setCurrentIndex(which_->count() - 1);
        name_->setFocus();
        name_->selectAll();
    });
    QObject::connect(remove_, &QPushButton::clicked, &(*panel_), [&]() {
        if (shown_ >= kUsual_) {
            const auto layer = styles_.layers.begin() + (shown_ - kUsual_);
            gone_.insert(layer->id);
            styles_.layers.erase(layer);
            Load();
            emit panel_->ValueChanged();
        }
    });
    QObject::connect(moreColors_, &QPushButton::clicked, &(*panel_), [&]() {
        if (const QColor chosen = QColorDialog::getColor(color_->currentData().value<QColor>(), &workspace_.workspace_); chosen.isValid()) {
            color_->setCurrentIndex(EntryOf(
                *color_, drawing::Color{static_cast<std::uint8_t>(chosen.red()), static_cast<std::uint8_t>(chosen.green()),
                                        static_cast<std::uint8_t>(chosen.blue())}));
        }
    });
    Load();
    if (item_ != 0) {
        which_->setCurrentIndex(which_->count() - 1);
        Load();
        name_->setFocus();
        name_->selectAll();
    }
    panel_->SetCheck([this]() { return CheckName(); });
    workspace_.workspace_.RunDrawingPanel((*panel_), DrawingStyleCommands::tr("Layers"),
                                          [this](Drawing& drawing, Sheet& sheet) { Change(drawing, sheet); },
                                          [this]() { Show(); });
}

void LayerPanel::AddLayer() {
    styles_.layers.push_back(
        {nextId_++, drawing::FreeStyleName(TakenNames(styles_.layers), DrawingStyleCommands::tr("New Layer").toStdString()), {}});
}

void LayerPanel::BuildPanel() {
    panel_.emplace(DrawingStyleCommands::tr("Layers"), &workspace_.workspace_);
    which_ = panel_->AddChoice(QStringLiteral("which"), DrawingStyleCommands::tr("Layer:"), {});
    another_ = panel_->AddButton(QStringLiteral("newLayer"), DrawingStyleCommands::tr("New Layer"));
    remove_ = panel_->AddButton(QStringLiteral("deleteLayer"), DrawingStyleCommands::tr("Delete Layer"));
    name_ = panel_->AddText(QStringLiteral("name"), DrawingStyleCommands::tr("Name:"), QString());
    isShown_ = panel_->AddCheck(QStringLiteral("shown"), DrawingStyleCommands::tr("On the sheet and on paper"), true);
    color_ = panel_->AddChoice(QStringLiteral("color"), DrawingStyleCommands::tr("Color:"), {DrawingStyleCommands::tr("As usual")});
    for (const auto& [text, value] : {std::pair{DrawingStyleCommands::tr("Black"), QColor(0, 0, 0)},
                                      std::pair{DrawingStyleCommands::tr("Gray"), QColor(128, 128, 128)},
                                      std::pair{DrawingStyleCommands::tr("Red"), QColor(200, 0, 0)},
                                      std::pair{DrawingStyleCommands::tr("Orange"), QColor(220, 110, 0)},
                                      std::pair{DrawingStyleCommands::tr("Green"), QColor(0, 128, 0)},
                                      std::pair{DrawingStyleCommands::tr("Blue"), QColor(0, 70, 200)},
                                      std::pair{DrawingStyleCommands::tr("Purple"), QColor(130, 0, 160)}}) {
        color_->addItem(Swatch(value), text, value);
    }
    moreColors_ = panel_->AddButton(QStringLiteral("anotherColor"), DrawingStyleCommands::tr("Another Color..."));
    width_ = panel_->AddChoice(QStringLiteral("width"), DrawingStyleCommands::tr("Line width:"), {});
    std::for_each(kWidths.begin(), kWidths.end(), [this](double value) { AddWidth(value); });
    pattern_ = panel_->AddChoice(QStringLiteral("pattern"), DrawingStyleCommands::tr("Line type:"),
                                 {DrawingStyleCommands::tr("As usual"), DrawingStyleCommands::tr("Solid"),
                                  DrawingStyleCommands::tr("Dashed"), DrawingStyleCommands::tr("Dotted"),
                                  DrawingStyleCommands::tr("Center line"), DrawingStyleCommands::tr("Dash and two dots")});
    note_ = panel_->AddNote(QStringLiteral("note"));
}

void LayerPanel::AddWidth(double value) {
    width_->addItem(value > 0.0 ? DrawingStyleCommands::tr("%1 mm").arg(value) : DrawingStyleCommands::tr("As usual"), value);
}

LayerLook& LayerPanel::LookOf(int index) {
    return index < kUsual_ ? styles_.pens[drawing::kPens[static_cast<std::size_t>(index)]]
                           : styles_.layers[static_cast<std::size_t>(index - kUsual_)].look;
}

void LayerPanel::Load() {
    isLoading_ = true;
    if (const int count = kUsual_ + static_cast<int>(styles_.layers.size()); which_->count() != count) {
        const int wanted = std::max(0, which_->currentIndex());
        const QSignalBlocker quiet(which_);
        which_->clear();
        for (const Pen pen : drawing::kPens) {
            which_->addItem(NameOfPen(pen));
        }
        for (const auto& layer : styles_.layers) {
            which_->addItem(QString::fromStdString(layer.name));
        }
        which_->setCurrentIndex(std::min(wanted, count - 1));
    }
    shown_ = which_->currentIndex();
    const bool isOwn = shown_ >= kUsual_;
    const bool hasLines = isOwn || drawing::kPens[static_cast<std::size_t>(shown_)] != Pen::Text;
    const LayerLook look = LookOf(shown_);
    name_->setText(which_->currentText());
    isShown_->setChecked(look.isShown);
    color_->setCurrentIndex(EntryOf(*color_, look.color));
    int entry = -1;
    for (int i = 0; i < width_->count(); ++i) {
        entry = std::abs(width_->itemData(i).toDouble() - look.width) < 1.0e-6 ? i : entry;
    }
    if (entry < 0) { // From a template
        AddWidth(look.width);
        entry = width_->count() - 1;
    }
    width_->setCurrentIndex(entry);
    pattern_->setCurrentIndex(static_cast<int>(look.pattern));
    panel_->SetShown(name_, isOwn);
    panel_->SetShown(remove_, isOwn);
    panel_->SetShown(width_, hasLines);
    panel_->SetShown(pattern_, hasLines);
    note_->setText(
        isOwn ? DrawingStyleCommands::tr("Right-click a dimension, a note or a line on the sheet to put it on this layer.")
              : DrawingStyleCommands::tr("All lines of this kind look like this, unless they are on another layer."));
    isLoading_ = false;
}

QString LayerPanel::CheckName() {
    return shown_ < kUsual_ || MayBeCalled(styles_.layers, static_cast<std::size_t>(shown_ - kUsual_), name_->text().trimmed().toStdString())
               ? QString()
               : DrawingStyleCommands::tr("Give the layer a name that no other one has.");
}

void LayerPanel::Store() {
    auto& look = LookOf(shown_);
    look.isShown = isShown_->isChecked();
    look.color.reset();
    if (const auto chosen = color_->currentData().value<QColor>(); color_->currentIndex() > 0) {
        look.color = drawing::Color{static_cast<std::uint8_t>(chosen.red()), static_cast<std::uint8_t>(chosen.green()),
                                    static_cast<std::uint8_t>(chosen.blue())};
    }
    look.width = width_->currentData().toDouble();
    look.pattern = static_cast<drawing::LinePattern>(std::max(0, pattern_->currentIndex()));
    if (shown_ >= kUsual_ && CheckName().isEmpty()) {
        styles_.layers[static_cast<std::size_t>(shown_ - kUsual_)].name = name_->text().trimmed().toStdString();
        which_->setItemText(shown_, name_->text().trimmed());
    }
}

void LayerPanel::Show() {
    if (isLoading_) {
        return;
    }
    shown_ != which_->currentIndex() ? Load() : Store();
    panel_->SetMessage(CheckName());
}

void LayerPanel::Change(Drawing& drawing, Sheet& sheet) {
    Use(drawing, styles_, gone_);
    std::erase_if(drawing.styles.pens, [](const auto& pair) { return pair.second == LayerLook{}; });
    if (item_ != 0 && !gone_.contains(added_)) {
        sheet.layers[item_] = added_;
    }
}

void DrawingStyleCommands::OnDrawingLayers(int item) {
    workspace_.GoToSheet();
    workspace_.drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    Styles styles = workspace_.drawing_.Get().styles;
    std::set<int> gone;
    int nextId = drawing::NextStyleId(styles);
    constexpr int kUsual = static_cast<int>(drawing::kPens.size());
    LayerPanel(*this, item, styles, gone, nextId, kUsual).Run();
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
