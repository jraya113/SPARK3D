#include "app_options.hpp"

#include "settings.hpp"
#include "spark3d/ui/shell/program_setup.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace spark3d::ui::desktop {

namespace {

constexpr auto kPointerNote = "options/pointerNote";
constexpr auto kListAliases = "options/listAliases";
constexpr auto kAliasPause = "options/aliasPause";
constexpr auto kSelectOtherPause = "options/selectOtherPause";
constexpr auto kPickReach = "options/pickReach";
constexpr auto kStartAtHome = "options/startAtHome";
constexpr auto kRecentCount = "options/recentFiles";
constexpr auto kFaceSketch = "options/faceSketch";
constexpr auto kShowConstraints = "options/showConstraints";
constexpr auto kScaleFirstSize = "options/scaleFirstSize";
constexpr auto kGroundFirst = "options/groundFirst";
constexpr auto kPlacing = "options/placing";
constexpr auto kKeepLinked = "options/keepLinkedParts";
constexpr auto kDragParts = "options/dragParts";
// Named by the parts of the program that had them first
constexpr auto kCopyUnsaved = "automaticSaving";
constexpr auto kCopyMinutes = "automaticSavingMinutes";
constexpr auto kReverseZoom = "reverseZoom";
constexpr auto kInches = "newDocumentsInInches";

constexpr int kLongestPause = 10000;
constexpr int kLargestReach = 10;
constexpr int kMostFiles = 50;

/// One tab of the window. Every control writes to the options as soon as it changes.
class Page {
public:
    Page(QTabWidget* tabs, const QString& title)
        : widget_(new QWidget(tabs)),
          form_(new QFormLayout(widget_)) {
        tabs->addTab(widget_, title);
    }

    void Check(const char* name, const QString& text, bool& value) {
        auto* box = new QCheckBox(text, widget_);
        box->setObjectName(QLatin1String(name));
        box->setChecked(value);
        QObject::connect(box, &QCheckBox::toggled, widget_, [&value](bool on) { value = on; });
        form_->addRow(box);
    }

    void Number(const char* name, const QString& text, const QString& unit, int& value, int lowest, int highest) {
        auto* box = new QSpinBox(widget_);
        box->setObjectName(QLatin1String(name));
        box->setRange(lowest, highest);
        box->setSuffix(unit);
        box->setValue(value);
        QObject::connect(box, &QSpinBox::valueChanged, widget_, [&value](int typed) { value = typed; });
        form_->addRow(text, box);
    }

    /// Milliseconds, shown as seconds. `never` is what 0 means.
    void Pause(const char* name, const QString& text, const QString& never, int& value) {
        auto* box = new QDoubleSpinBox(widget_);
        box->setObjectName(QLatin1String(name));
        box->setRange(0.0, kLongestPause / 1000.0);
        box->setDecimals(1);
        box->setSingleStep(0.1);
        box->setSuffix(QObject::tr(" s"));
        box->setSpecialValueText(never);
        box->setValue(value / 1000.0);
        QObject::connect(box, &QDoubleSpinBox::valueChanged, widget_,
                         [&value](double typed) { value = static_cast<int>(std::lround(typed * 1000.0)); });
        form_->addRow(text, box);
    }

    void Choice(const char* name, const QString& text, const QStringList& entries, int current, const std::function<void(int)>& take) {
        auto* box = new QComboBox(widget_);
        box->setObjectName(QLatin1String(name));
        box->addItems(entries);
        box->setCurrentIndex(current);
        QObject::connect(box, &QComboBox::currentIndexChanged, widget_, take);
        form_->addRow(text, box);
    }

private:
    QWidget* widget_;
    QFormLayout* form_;
};

} // namespace

AppOptions LoadAppOptions() {
    const auto settings = Settings();
    AppOptions out;
    const auto flag = [&settings](const char* key, bool& value) { value = settings.value(QLatin1String(key), value).toBool(); };
    const auto number = [&settings](const char* key, int& value, int lowest, int highest) {
        bool valid = false;
        const int stored = settings.value(QLatin1String(key), value).toInt(&valid);
        value = valid ? std::clamp(stored, lowest, highest) : value;
    };
    flag(kPointerNote, out.pointerNote);
    flag(kListAliases, out.listAliases);
    number(kAliasPause, out.aliasPause, 0, kLongestPause);
    number(kSelectOtherPause, out.selectOtherPause, 0, kLongestPause);
    number(kPickReach, out.pickReach, 1, kLargestReach);
    flag(kStartAtHome, out.startAtHome);
    number(kRecentCount, out.recentFiles, 0, kMostFiles);
    flag(kLookForUpdates, out.lookForUpdates);
    flag(kUpdateReviews, out.reviewVersions);
    flag(kCopyUnsaved, out.copyUnsaved);
    number(kCopyMinutes, out.copyMinutes, 1, 60);
    out.theme = RememberedTheme();
    flag(kReverseZoom, out.reverseZoom);
    flag(kFaceSketch, out.faceSketch);
    flag(kShowConstraints, out.showConstraints);
    flag(kScaleFirstSize, out.scaleFirstSize);
    flag(kGroundFirst, out.groundFirst);
    int placing = 0;
    number(kPlacing, placing, 0, static_cast<int>(Placing::Link));
    out.placing = static_cast<Placing>(placing);
    flag(kKeepLinked, out.keepLinked);
    flag(kDragParts, out.dragParts);
    flag(kInches, out.inches);
    out.view = LoadViewOptions();
    return out;
}

void SaveAppOptions(const AppOptions& options) {
    auto settings = Settings();
    const auto save = [&settings](const char* key, const auto& value) { settings.setValue(QLatin1String(key), value); };
    save(kPointerNote, options.pointerNote);
    save(kListAliases, options.listAliases);
    save(kAliasPause, options.aliasPause);
    save(kSelectOtherPause, options.selectOtherPause);
    save(kPickReach, options.pickReach);
    save(kStartAtHome, options.startAtHome);
    save(kRecentCount, options.recentFiles);
    save(kLookForUpdates, options.lookForUpdates);
    save(kUpdateReviews, options.reviewVersions);
    save(kCopyUnsaved, options.copyUnsaved);
    save(kCopyMinutes, options.copyMinutes);
    save(kReverseZoom, options.reverseZoom);
    save(kFaceSketch, options.faceSketch);
    save(kShowConstraints, options.showConstraints);
    save(kScaleFirstSize, options.scaleFirstSize);
    save(kGroundFirst, options.groundFirst);
    save(kPlacing, static_cast<int>(options.placing));
    save(kKeepLinked, options.keepLinked);
    save(kDragParts, options.dragParts);
    save(kInches, options.inches);
    RememberTheme(options.theme);
    SaveViewOptions(options.view);
}

OptionsWindow::OptionsWindow(const AppOptions& options, const QStringList& styles, std::function<void(const AppOptions&)> apply,
                             QWidget* parent)
    : QDialog(parent),
      options_(options) {
    setObjectName(QStringLiteral("optionsWindow"));
    setWindowTitle(tr("Application Options"));
    resize(520, 420);
    auto* layout = new QVBoxLayout(this);
    auto* tabs = new QTabWidget(this);
    tabs->setObjectName(QStringLiteral("optionPages"));
    layout->addWidget(tabs);

    Page general(tabs, tr("General"));
    general.Check("pointerNote", tr("Say beside the pointer what to click next"), options_.pointerNote);
    general.Check("listAliases", tr("List the commands that begin with the letters you type"), options_.listAliases);
    general.Pause("aliasPause", tr("Start a command whose letters fit after:"), tr("Wait for Enter"), options_.aliasPause);
    general.Pause("selectOtherPause", tr("Offer Select Other after:"), tr("Never"), options_.selectOtherPause);
    general.Number("pickReach", tr("Click this close to select a line:"), tr(" pixels"), options_.pickReach, 1, kLargestReach);
    general.Check("startAtHome", tr("Start with the Home page"), options_.startAtHome);
    general.Number("recentFiles", tr("Files to remember on the Home page:"), {}, options_.recentFiles, 0, kMostFiles);
#ifdef SPARK3D_HAS_UPDATES
    if (shell::CurrentSetup().offersUpdates) {
        general.Check("lookForUpdates", tr("Look for a new version of Spark Designer once a day"), options_.lookForUpdates);
        general.Choice("updateChannel", tr("Offer:"), {tr("Stable versions"), tr("Review versions too")}, options_.reviewVersions ? 1 : 0,
                       [this](int at) { options_.reviewVersions = at == 1; });
    }
#endif

    Page save(tabs, tr("Save"));
    save.Check("copyUnsaved", tr("Keep copies of unsaved changes"), options_.copyUnsaved);
    save.Number("copyMinutes", tr("Every:"), tr(" minutes"), options_.copyMinutes, 1, 60);

    Page colors(tabs, tr("Colors"));
    colors.Choice("theme", tr("Theme:"), {tr("Light"), tr("Dark"), tr("Blueprint")}, static_cast<int>(options_.theme),
                  [this](int at) { options_.theme = static_cast<ThemeName>(at); });

    Page display(tabs, tr("Display"));
    display.Choice("style", tr("Visual style:"), styles, options_.style, [this](int at) { options_.style = at; });
    display.Choice("projection", tr("Projection:"), {tr("Orthographic"), tr("Perspective"), tr("Perspective with Ortho Faces")},
                   static_cast<int>(options_.view.projection), [this](int at) { options_.view.projection = static_cast<Projection>(at); });
    display.Check("animate", tr("Turn the view smoothly"), options_.view.animate);
    display.Check("fit", tr("Fit the model in the view after a click on the view cube"), options_.view.fit);
    display.Check("showCube", tr("Show the view cube"), options_.view.showCube);
    display.Check("reverseZoom", tr("Roll the wheel away from you to zoom out"), options_.reverseZoom);

    Page sketch(tabs, tr("Sketch"));
    sketch.Check("faceSketch", tr("Look straight at a sketch when it opens"), options_.faceSketch);
    sketch.Check("showConstraints", tr("Show the signs of constraints"), options_.showConstraints);
    sketch.Check("scaleFirstSize", tr("Scale a new sketch to its first dimension"), options_.scaleFirstSize);

    Page assembly(tabs, tr("Assembly"));
    assembly.Check("groundFirst", tr("Place the first part at the origin and ground it"), options_.groundFirst);
    assembly.Choice("placing", tr("Place a part from another file:"), {tr("Ask"), tr("Copy it into the file of the assembly"), tr("Link its file")},
                    static_cast<int>(options_.placing), [this](int at) { options_.placing = static_cast<Placing>(at); });
    assembly.Check("keepLinked", tr("Keep a copy of linked parts in the file of the assembly"), options_.keepLinked);
    assembly.Check("dragParts", tr("Move parts by dragging them, without a command"), options_.dragParts);

    Page fresh(tabs, tr("New Documents"));
    fresh.Choice("units", tr("Lengths:"), {tr("Millimeters"), tr("Inches")}, options_.inches ? 1 : 0,
                 [this](int at) { options_.inches = at == 1; });
    fresh.Choice("upAxis", tr("Up is:"), {tr("Z"), tr("Y")}, options_.view.yIsUp ? 1 : 0,
                 [this](int at) { options_.view.yIsUp = at == 1; });

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Apply, this);
    connect(buttons, &QDialogButtonBox::accepted, this, [this, apply]() {
        apply(options_);
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, this, [this, apply]() { apply(options_); });
    layout->addWidget(buttons);
}

} // namespace spark3d::ui::desktop
