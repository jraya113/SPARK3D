#pragma once

#include "spark3d/bim/coordination.hpp"

#include <QObject>
#include <QString>
#include <QThreadPool>

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace spark3d::ui::desktop {

/// Reads the buildings of other files that a building is shown with, on a thread of its own, and keeps them.
class LinkedBuildings final : public QObject {
    Q_OBJECT

public:
    struct Entry {
        std::shared_ptr<const bim::IfcDocument> building; // Null while it is read, or when it could not be read
        QString error;
        bool isReading = false;
    };

    /// `dwgProgram` turns DWG files into DXF files.
    LinkedBuildings(std::function<std::filesystem::path()> dwgProgram, QObject* parent);
    ~LinkedBuildings() override;

    /// The document whose links these are, or an empty text while it has no file. Another one forgets what was read.
    void SetDocument(const QString& document);
    /// Starts to read the file when it is not known yet.
    const Entry& Get(const std::string& file);
    /// False when the file is gone or has another name now, also after it was read
    [[nodiscard]] bool IsThere(const std::string& file) const;
    /// Reads all files again when they are asked for.
    void Forget();
    /// How the document names a file: from its own folder, so that both can be moved together
    [[nodiscard]] std::string NameOf(const QString& file) const;
    /// Adds the parts of the link to `building`. Nothing happens while its file is not there.
    void AddTo(bim::IfcDocument& building, const bim::LinkedBuilding& link);

signals:
    /// Another file was read.
    void Changed();

private:
    /// The parts of a link at their place. To turn them for each picture would take too long.
    struct Placed {
        bim::LinkedBuilding link;
        std::shared_ptr<const bim::IfcDocument> from;
        bim::IfcDocument parts;
    };
    [[nodiscard]] QString PlaceOf(const std::string& file) const;
    void Read(const std::string& file);

    std::function<std::filesystem::path()> dwgProgram_;
    QString document_;
    std::map<std::string, Entry> files_;
    std::map<std::string, Placed> placed_; // By the ID of the link
    unsigned round_ = 0;                   // What was started before Forget no longer counts.
    QThreadPool worker_;
};

} // namespace spark3d::ui::desktop
