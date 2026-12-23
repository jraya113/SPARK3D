#pragma once

#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>

#include <string>
#include <vector>

namespace spark3d::test {

/// Answers in the form of ThrustCurve.org, with motors that don't exist.
inline constexpr const char* kMotorSearch = R"({"matches": 4, "results": [
{"motorId": "a1", "manufacturer": "Test Motors Incorporated", "manufacturerAbbrev": "TestCo", "designation": "C6",
 "commonName": "C6", "impulseClass": "C", "diameter": 18, "length": 70, "type": "SU", "avgThrustN": 5.0,
 "totImpulseNs": 9.0, "burnTimeS": 1.8, "dataFiles": 2, "totalWeightG": 24.0, "propWeightG": 11.0,
 "delays": "0,3,5,7", "availability": "regular"},
{"motorId": "a2", "manufacturer": "Other Rockets", "manufacturerAbbrev": "Other", "designation": "9C6-4",
 "commonName": "C6", "impulseClass": "C", "diameter": 18, "length": 70, "avgThrustN": 6.0, "totImpulseNs": 9.5,
 "burnTimeS": 1.6, "dataFiles": 1, "totalWeightG": 25.0, "propWeightG": 12.0, "availability": "OOP"},
{"motorId": "a3", "manufacturer": "Test Motors Incorporated", "designation": "C6 thick", "diameter": 24, "length": 70,
 "dataFiles": 1, "totalWeightG": 30.0, "propWeightG": 12.0},
{"motorId": "a4", "manufacturer": "Test Motors Incorporated", "designation": "C6 without data", "diameter": 18,
 "length": 70, "dataFiles": 0}]})";
inline constexpr const char* kMotorDownload = R"({"results": [
{"motorId": "a1", "format": "RASP", "samples": []},
{"motorId": "a1", "format": "RASP", "license": "PD", "samples": [{"time": 0.1, "thrust": 5.0},
 {"time": 0.2, "thrust": 12.0}, {"time": 0.4, "thrust": 5.0}, {"time": 1.6, "thrust": 5.0}, {"time": 1.8, "thrust": 0}]}]})";

/// Answers searches and downloads on this computer.
class MotorSite {
public:
    explicit MotorSite(int status = 200) {
        server_.listen(QHostAddress::LocalHost);
        QObject::connect(&server_, &QTcpServer::newConnection, &server_, [this, status] {
            QTcpSocket* socket = server_.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket, status] {
                const std::string request = socket->readAll().toStdString();
                requests.push_back(request);
                const std::string body = request.find("/download.json") != std::string::npos ? kMotorDownload : kMotorSearch;
                socket->write(("HTTP/1.1 " + std::to_string(status) + " Answer\r\nContent-Length: " + std::to_string(body.size())
                               + "\r\nConnection: close\r\n\r\n" + body).c_str());
                socket->disconnectFromHost();
            });
        });
    }

    [[nodiscard]] QUrl Address() const {
        return QUrl(QStringLiteral("http://127.0.0.1:%1/api/v1/").arg(server_.serverPort()));
    }

    std::vector<std::string> requests;

private:
    QTcpServer server_;
};

} // namespace spark3d::test
