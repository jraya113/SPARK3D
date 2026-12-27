#include "spark3d/ui/files/picked_address.hpp"

#include <QByteArray>
#include <QFileInfo>
#include <QStringList>
#include <QUrl>

#include <algorithm>

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniEnvironment>
#include <QJniObject>
#endif

namespace spark3d::ui::picked {

namespace {

/// Like Uri.encode of Android, which leaves these characters alone.
QString Encoded(const QString& id) {
    return QString::fromLatin1(QUrl::toPercentEncoding(id, QByteArrayLiteral("!'()*")));
}

QString Decoded(const QString& part) {
    return QUrl::fromPercentEncoding(part.toUtf8());
}

/// The name at the end of the address, for apps that do not tell it.
QString NameIn(const QString& address) {
    const QString last = Decoded(address.section(QLatin1Char('/'), -1));
    return last.mid(std::max(last.lastIndexOf(QLatin1Char('/')), last.lastIndexOf(QLatin1Char(':'))) + 1);
}

#ifdef Q_OS_ANDROID

QJniObject Resolver() {
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    return context.callObjectMethod("getContentResolver", "()Landroid/content/ContentResolver;");
}

QJniObject Uri(const QString& address) {
    return QJniObject::callStaticObjectMethod("android/net/Uri", "parse", "(Ljava/lang/String;)Landroid/net/Uri;",
                                              QJniObject::fromString(address).object<jstring>());
}

/// First as Android writes it, then as it came, for an app that writes its addresses in a way of its own.
QStringList Spellings(const QString& address) {
    QStringList out{AsAndroidWrites(address), address};
    out.removeDuplicates();
    return out;
}

/// The ParcelFileDescriptor, or nothing when Android does not allow it. Qt clears the exception that says so.
QJniObject Descriptor(const QString& address, const QString& mode) {
    const QJniObject resolver = Resolver();
    for (const QString& spelling : Spellings(address)) {
        const QJniObject opened = resolver.callObjectMethod(
            "openFileDescriptor", "(Landroid/net/Uri;Ljava/lang/String;)Landroid/os/ParcelFileDescriptor;",
            Uri(spelling).object(), QJniObject::fromString(mode).object());
        if (opened.isValid()) {
            return opened;
        }
    }
    return {};
}

QString AskForName(const QString& address) {
    QJniEnvironment env;
    const QJniObject column = QJniObject::fromString(QStringLiteral("_display_name"));
    const QJniObject columns = QJniObject::fromLocalRef(
        static_cast<jobject>(env->NewObjectArray(1, env.findClass("java/lang/String"), column.object())));
    const QJniObject resolver = Resolver();
    for (const QString& spelling : Spellings(address)) {
        const QJniObject found = resolver.callObjectMethod(
            "query",
            "(Landroid/net/Uri;[Ljava/lang/String;Ljava/lang/String;[Ljava/lang/String;Ljava/lang/String;)Landroid/database/Cursor;",
            Uri(spelling).object(), columns.object(), static_cast<jobject>(nullptr), static_cast<jobject>(nullptr),
            static_cast<jobject>(nullptr));
        if (!found.isValid()) {
            continue;
        }
        const QString name = found.callMethod<jboolean>("moveToFirst", "()Z")
                                 ? found.callObjectMethod("getString", "(I)Ljava/lang/String;", jint{0}).toString()
                                 : QString();
        found.callMethod<void>("close", "()V");
        if (!name.isEmpty()) {
            return name;
        }
    }
    return {};
}

#endif

} // namespace

bool IsAddress(const QString& file) {
    return file.contains(QStringLiteral("://"));
}

QString AsAndroidWrites(const QString& address) {
    // content://<app>/document/<id> or content://<app>/tree/<id>/document/<id>. An id may have come without %2F.
    const QStringList parts = address.split(QLatin1Char('/'));
    constexpr qsizetype kFirst = 3; // After "content:", nothing and the app
    if (parts.size() < kFirst + 2 || parts[0] != QLatin1String("content:")) {
        return address;
    }
    const bool inTree = parts[kFirst] == QLatin1String("tree") && parts.size() > kFirst + 3;
    const qsizetype at = inTree ? kFirst + 2 : kFirst;
    if (parts[at] != QLatin1String("document")) {
        return address;
    }
    QStringList out = parts.mid(0, at + 1);
    if (inTree) {
        out[kFirst + 1] = Encoded(Decoded(parts[kFirst + 1]));
    }
    out << Encoded(Decoded(QStringList(parts.mid(at + 1)).join(QLatin1Char('/'))));
    return out.join(QLatin1Char('/'));
}

QString NameOf(const QString& file) {
    if (!IsAddress(file)) {
        return QFileInfo(file).fileName();
    }
#ifdef Q_OS_ANDROID
    if (const QString name = AskForName(file); !name.isEmpty()) {
        return name;
    }
#endif
    return NameIn(file);
}

struct File::Access {
#ifdef Q_OS_ANDROID
    QJniObject descriptor;
#endif
};

File::File(const QString& file) : QFile(file) {}

File::~File() {
    File::close();
}

bool File::open(OpenMode mode) {
#ifdef Q_OS_ANDROID
    if (IsAddress(fileName()) && !isOpen()) {
        const QString how = !(mode & WriteOnly) ? QStringLiteral("r") : mode & ReadOnly ? QStringLiteral("rw") : QStringLiteral("w");
        if (const QJniObject given = Descriptor(fileName(), how); given.isValid()) {
            // Android's own object closes the file. It also tells an app like Google Drive that all is written.
            access_ = std::make_unique<Access>(Access{given});
            if (QFile::open(given.callMethod<jint>("getFd", "()I"), mode, DontCloseHandle)) {
                return true;
            }
            close();
            return false;
        }
    }
#endif
    return QFile::open(mode);
}

void File::close() {
    QFile::close();
#ifdef Q_OS_ANDROID
    if (access_) {
        access_->descriptor.callMethod<void>("close", "()V");
    }
#endif
    access_.reset();
}

} // namespace spark3d::ui::picked
