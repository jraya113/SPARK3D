// The Spark Vault server: keeps a vault and lets SPARK3D on this and other computers use it.
#include "spark3d/services/pdm/vault_server.hpp"
#include "wire.hpp"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QTextStream>
#include <QTimer>

#include <cstdio>
#include <string>

namespace pdm = spark3d::services::pdm;

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("spark3d-pdm-server"));
    QCoreApplication::setApplicationVersion(QStringLiteral(SPARK3D_VERSION));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral(
        "Keeps the vault of the Spark Vault tab of Spark Designer.\n\n"
        "Make a vault:    spark3d-pdm-server --vault <folder> --create \"My vault\" --administrator <user>\n"
        "Start it:        spark3d-pdm-server --vault <folder> --network\n"
        "Back it up:      spark3d-pdm-server --vault <folder> --backup <other folder>"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption vault(QStringLiteral("vault"), QStringLiteral("The folder of the vault."), QStringLiteral("folder"));
    const QCommandLineOption create(QStringLiteral("create"), QStringLiteral("Makes a new vault with this name. Reads the password of the administrator from the input."), QStringLiteral("name"));
    const QCommandLineOption administrator(QStringLiteral("administrator"), QStringLiteral("The user name of the first administrator."), QStringLiteral("user"));
    const QCommandLineOption password(QStringLiteral("reset-password"), QStringLiteral("Sets a new password for this user, read from the input."), QStringLiteral("user"));
    const QCommandLineOption backup(QStringLiteral("backup"), QStringLiteral("Copies the vault to this folder and ends. Works while the server runs."), QStringLiteral("folder"));
    const QCommandLineOption network(QStringLiteral("network"), QStringLiteral("Lets other computers connect. Without it, only this one can."));
    const QCommandLineOption port(QStringLiteral("port"), QStringLiteral("The port to answer on."), QStringLiteral("number"), QString::number(pdm::kDefaultPort));
    const QCommandLineOption idle(QStringLiteral("stop-when-idle"), QStringLiteral("Stops after this many minutes without a request."), QStringLiteral("minutes"));
    parser.addOptions({vault, create, administrator, password, backup, network, port, idle});
    parser.process(app);

    QTextStream out(stdout);
    QTextStream problems(stderr);
    const auto readPassword = [&]() {
        out << "Password: " << Qt::flush;
        return QTextStream(stdin).readLine().toStdString();
    };
    try {
        if (!parser.isSet(vault)) {
            throw pdm::VaultError("Name the folder of the vault with --vault. See --help.");
        }
        const std::filesystem::path folder(parser.value(vault).toStdU16String());
        if (parser.isSet(create)) {
            pdm::Vault::Create(folder, parser.value(create).toStdString(), parser.value(administrator).toStdString(), readPassword());
            static_cast<void>(pdm::LoadOrMakeIdentity(folder));
            out << "\nMade the vault.\n";
            return 0;
        }
        if (parser.isSet(password)) {
            const std::string user = parser.value(password).toStdString();
            pdm::Vault(folder).SetPassword({user, pdm::Role::Administrator}, user, readPassword());
            out << "\nChanged the password.\n";
            return 0;
        }
        if (parser.isSet(backup)) {
            pdm::Vault(folder).BackUp(std::filesystem::path(parser.value(backup).toStdU16String()));
            out << "The backup is complete.\n";
            return 0;
        }

        pdm::VaultServer server(folder);
        server.Listen(parser.value(port).toInt(), parser.isSet(network));
        QObject::connect(&server, &pdm::VaultServer::StopRequested, &app, &QCoreApplication::quit);
        QTimer watch;
        if (const int minutes = parser.value(idle).toInt(); minutes > 0) {
            QObject::connect(&watch, &QTimer::timeout, &app, [&server, minutes]() {
                if (server.IdleSeconds() >= 60LL * minutes) {
                    QCoreApplication::quit();
                }
            });
            watch.start(15000);
        }
        out << "The vault \"" << QString::fromStdString(server.Files().Name()) << "\" answers on port " << server.Port() << ".\n"
            << "Fingerprint of its certificate: " << server.CertificateFingerprint() << "\n"
            << Qt::flush;
        return QCoreApplication::exec();
    } catch (const pdm::VaultError& error) {
        problems << error.what() << "\n";
        return 1;
    }
}
