#pragma once

#include <QImage>
#include <QString>
#include <QStringList>

#include <filesystem>
#include <functional>
#include <memory>

namespace spark3d::ui::desktop {

/// Two versions of a part or an assembly side by side: what was added, what was taken away, and pictures of it. Does not
/// change once it is made, so any thread can use it.
class ModelVersions {
public:
    enum class Show { Changes, // Green was added, red was taken away, and the rest is gray
                      Before,
                      After };
    /// Where the user looks from.
    struct Look {
        float turn = 45.0F; // Degrees around the vertical axis, from the front
        float tilt = 30.0F; // Degrees up
        float zoom = 1.0F;
        float x = 0.0F; // How far the model is moved right and down, as a share of the picture
        float y = 0.0F;
    };

    struct Version {
        std::filesystem::path file;
        std::filesystem::path from{}; // The folder that all its parts come from, or nothing to take them from where they are
    };

    /// Reads and compares both files. Takes long for large models. Returns nothing with a `problem` for the user, or when
    /// `goesOn` said false.
    [[nodiscard]] static std::shared_ptr<const ModelVersions> Read(const Version& before, const Version& after, QString& problem,
                                                                   const std::function<bool()>& goesOn = {});
    ~ModelVersions();

    [[nodiscard]] bool AreSame() const;
    [[nodiscard]] const QString& Summary() const;
    /// One line for each body that changed.
    [[nodiscard]] const QStringList& Bodies() const;
    /// Sizes and features that changed.
    [[nodiscard]] const QStringList& Values() const;
    /// `body` is a line of Bodies, to see only what changed there, or -1.
    [[nodiscard]] QImage Picture(int size, const Look& look, Show show = Show::Changes, int body = -1, bool isDraft = false) const;

private:
    struct Impl;
    explicit ModelVersions(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::ui::desktop
