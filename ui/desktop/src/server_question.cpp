#include "server_question.hpp"

#include "spark3d/document/linked_file.hpp"

#include <QApplication>
#include <QCoreApplication>
#include <QMessageBox>
#include <QThread>

#include <map>
#include <memory>
#include <string>

namespace spark3d::ui::desktop {

void AskAboutServers() {
    document::SetServerQuestion([answers = std::make_shared<std::map<std::string, bool>>()](const std::string& server) {
        if (!qApp || QThread::currentThread() != qApp->thread()) {
            return false;
        }
        if (const auto known = answers->find(server); known != answers->end()) {
            return known->second;
        }
        const auto tr = [](const char* text) { return QCoreApplication::translate("ServerQuestion", text); };
        QMessageBox question(QMessageBox::Warning, tr("Open"),
                             tr("This document uses files on the computer \"%1\" in the network. Do you want to open them?")
                                 .arg(QString::fromStdString(server)),
                             QMessageBox::Yes | QMessageBox::No, QApplication::activeWindow());
        question.setObjectName(QStringLiteral("serverQuestion"));
        question.setTextFormat(Qt::PlainText); // The name comes from the document.
        question.setInformativeText(tr("Windows may send your user name and a form of your password to that computer. Choose Yes only if "
                                       "you know it. With No, SPARK3D looks for the files beside the document instead, until you start it again."));
        question.setDefaultButton(QMessageBox::No);
        QApplication::setOverrideCursor(Qt::ArrowCursor); // Opening shows the one for waiting.
        const bool isAllowed = question.exec() == QMessageBox::Yes;
        QApplication::restoreOverrideCursor();
        answers->emplace(server, isAllowed);
        return isAllowed;
    });
}

} // namespace spark3d::ui::desktop
