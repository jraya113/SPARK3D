#pragma once

#include <QFile>
#include <QString>

#include <memory>

/// Files by the addresses that Android's file window returns, such as "content://.../document/15".
///
/// Qt 6.12 opens them too, but writes brackets and a few other characters of the name in another way than Android.
/// Android then sees an address that the app has no right to, so "Part1 (1).SPARK" could not be read or written.
namespace spark3d::ui::picked {

[[nodiscard]] bool IsAddress(const QString& file);

/// The address of a document with every character written as Android writes it. Others stay as they are.
[[nodiscard]] QString AsAndroidWrites(const QString& address);

/// The name of the file behind a path or an address, with its ending.
[[nodiscard]] QString NameOf(const QString& file);

/// A QFile that also opens every address of Android. Elsewhere, and for paths, it is only a QFile.
class File : public QFile {
public:
    explicit File(const QString& file);
    ~File() override;
    File(const File&) = delete;
    File& operator=(const File&) = delete;

    [[nodiscard]] bool open(OpenMode mode) override;
    void close() override;

private:
    struct Access;
    std::unique_ptr<Access> access_; ///< What Android gave for the open file, null for a path
};

} // namespace spark3d::ui::picked
