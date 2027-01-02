#pragma once

#include "spark3d/rocketry/motor.hpp"

#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QUrl>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class QNetworkReply;

namespace spark3d::services::motors {

/// A motor as ThrustCurve.org lists it. Its thrust curve is downloaded on its own.
struct ListedMotor {
    std::string id;
    std::string impulseClass;
    double impulse = 0.0;       ///< In newton seconds.
    double averageThrust = 0.0; ///< In newton.
    double burnTime = 0.0;      ///< In seconds.
    bool isSold = true;
    rocketry::Motor motor; ///< Without a thrust curve.
};

/// What the user looks for.
struct MotorQuery {
    std::string name;               ///< Such as "C6".
    std::string impulseClass;       ///< Such as "D". Used without a name.
    std::vector<std::string> words; ///< For the maker.
};

/// Reads "Estes C6", "c6-5" or "aerotech h". Nothing without a motor or a class.
[[nodiscard]] std::optional<MotorQuery> ReadQuery(std::string_view text);

struct MotorList {
    std::vector<ListedMotor> motors; ///< Only those with a thrust curve.
    std::string error;               ///< Empty when it worked.
};
struct FoundMotor {
    std::optional<rocketry::Motor> motor;
    std::string error;
};

/// Reads the answer to a search, and keeps the makers that fit the words of the query.
[[nodiscard]] MotorList ReadSearch(std::string_view json, const MotorQuery& query);
/// Reads the answer to a download, and puts the first usable thrust curve into the motor.
[[nodiscard]] FoundMotor ReadDownload(std::string_view json, const ListedMotor& listed);

/// Looks motors up on ThrustCurve.org, which needs no account. Only the name or the class of the
/// motor is sent. It asks at most once a second, as the site wishes, and remembers the answers
/// while it lives.
class ThrustCurveClient final : public QObject {
public:
    /// The address of ThrustCurve.org.
    [[nodiscard]] static QUrl UsualAddress() { return QUrl(QStringLiteral("https://www.thrustcurve.org/api/v1/")); }

    explicit ThrustCurveClient(QUrl address = UsualAddress(),
                               QObject* parent = nullptr);
    ~ThrustCurveClient() override;

    /// Each call stops the one before, whose `done` is then never called.
    void Search(const MotorQuery& query, std::function<void(MotorList)> done);
    void Download(const ListedMotor& listed, std::function<void(FoundMotor)> done);
    void Stop();

private:
    using Answer = std::function<void(const QByteArray& body, const std::string& error)>;
    void Ask(const QUrl& url, Answer answer);
    void Send(const QUrl& url, const Answer& answer);

    QUrl address_;
    QNetworkAccessManager network_;
    QPointer<QNetworkReply> reply_;
    QTimer wait_;
    QElapsedTimer last_;
    std::map<QUrl, QByteArray> known_;
};

} // namespace spark3d::services::motors
