#include "spark3d/services/motors/thrustcurve.hpp"

#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrlQuery>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <utility>

namespace spark3d::services::motors {

namespace {

using json = nlohmann::json;

constexpr int kMsBetweenRequests = 1000;
constexpr int kTimeoutMs = 20000;
constexpr qint64 kLargestAnswer = 20 * 1024 * 1024;

std::string Lower(std::string_view text) {
    std::string lower(text);
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower;
}

/// The value when it has the right type. The site leaves out what it does not know.
template <typename T>
T Get(const json& object, const char* name, T fallback) {
    const auto it = object.find(name);
    if (it == object.end()) {
        return fallback;
    }
    if constexpr (std::is_same_v<T, std::string>) {
        return it->is_string() ? it->get<std::string>() : fallback;
    } else {
        return it->is_number() ? it->get<T>() : fallback;
    }
}

/// The list of results, or what is wrong with the answer.
std::pair<json, std::string> Results(std::string_view text) {
    const json all = json::parse(text, nullptr, false);
    if (!all.is_object()) {
        return {json::array(), "ThrustCurve.org sent an answer that can't be read."};
    }
    if (const auto error = Get<std::string>(all, "error", {}); !error.empty()) {
        return {json::array(), "ThrustCurve.org reports: " + error};
    }
    const auto results = all.find("results");
    return {results != all.end() && results->is_array() ? *results : json::array(), {}};
}

/// The motor at the start of a word, such as "H128" in "H128W-14". Empty when there is none.
std::string NameIn(const std::string& word) {
    std::size_t letter = 0;
    if (word.starts_with("1/") && word.size() > 3 && (word[2] == '2' || word[2] == '4' || word[2] == '8')) {
        letter = 3;
    }
    if (letter >= word.size() || word[letter] < 'A' || word[letter] > 'O' || (letter > 0 && word[letter] != 'A')) {
        return {};
    }
    std::size_t end = letter + 1;
    while (end < word.size() && std::isdigit(static_cast<unsigned char>(word[end]))) {
        ++end;
    }
    return end > letter + 1 ? word.substr(0, end) : std::string{};
}

} // namespace

std::optional<MotorQuery> ReadQuery(std::string_view text) {
    MotorQuery query;
    std::string word;
    const auto take = [&] {
        std::string upper = word;
        std::ranges::transform(upper, upper.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        const bool isSmall = upper == "1/2A" || upper == "1/4A" || upper == "1/8A";
        if (const std::string name = NameIn(upper); query.name.empty() && !name.empty()) {
            query.name = name;
        } else if (query.impulseClass.empty() && ((upper.size() == 1 && upper[0] >= 'A' && upper[0] <= 'O') || isSmall)) {
            query.impulseClass = upper.back(); // The site counts the small ones as A.
        } else if (!word.empty()) {
            query.words.push_back(Lower(word));
        }
        word.clear();
    };
    for (const char c : text) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            take();
        } else {
            word += c;
        }
    }
    take();
    return query.name.empty() && query.impulseClass.empty() ? std::nullopt : std::optional(query);
}

MotorList ReadSearch(std::string_view text, const MotorQuery& query) {
    MotorList list;
    const auto [results, error] = Results(text);
    list.error = error;
    for (const json& entry : results) {
        if (!entry.is_object() || Get(entry, "dataFiles", 0.0) < 1.0) {
            continue;
        }
        const auto maker = Get<std::string>(entry, "manufacturer", {});
        const auto makers = Lower(maker + ' ' + Get<std::string>(entry, "manufacturerAbbrev", {}));
        if (!std::ranges::all_of(query.words, [&](const std::string& word) { return makers.find(word) != std::string::npos; })) {
            continue;
        }
        ListedMotor listed;
        listed.id = Get<std::string>(entry, "motorId", {});
        listed.impulseClass = Get<std::string>(entry, "impulseClass", {});
        listed.impulse = Get(entry, "totImpulseNs", 0.0);
        listed.averageThrust = Get(entry, "avgThrustN", 0.0);
        listed.burnTime = Get(entry, "burnTimeS", 0.0);
        listed.isSold = Get<std::string>(entry, "availability", {}) != "OOP";
        rocketry::Motor& motor = listed.motor;
        motor.manufacturer = Get<std::string>(entry, "manufacturerAbbrev", maker);
        motor.name = Get<std::string>(entry, "designation", Get<std::string>(entry, "commonName", {}));
        motor.diameter = 1.0e-3 * Get(entry, "diameter", 0.0);
        motor.length = 1.0e-3 * Get(entry, "length", 0.0);
        motor.totalMass = 1.0e-3 * Get(entry, "totalWeightG", 0.0);
        motor.propellantMass = 1.0e-3 * Get(entry, "propWeightG", 0.0);
        motor.delays = rocketry::ReadDelays(Get<std::string>(entry, "delays", {}));
        if (!listed.id.empty() && !motor.name.empty()) {
            list.motors.push_back(std::move(listed));
        }
    }
    return list;
}

FoundMotor ReadDownload(std::string_view text, const ListedMotor& listed) {
    const auto [results, error] = Results(text);
    if (!error.empty()) {
        return {std::nullopt, error};
    }
    std::string problem = "it has no thrust curve";
    for (const json& entry : results) { // The newest comes first.
        const auto samples = entry.is_object() ? entry.find("samples") : entry.end();
        if (!entry.is_object() || samples == entry.end() || !samples->is_array()) {
            continue;
        }
        rocketry::Motor motor = listed.motor;
        for (const json& sample : *samples) {
            if (sample.is_object()) {
                motor.curve.push_back({Get(sample, "time", -1.0), Get(sample, "thrust", -1.0)});
            }
        }
        problem = rocketry::CompleteMotor(motor);
        if (problem.empty()) {
            return {std::move(motor), {}};
        }
    }
    return {std::nullopt, "The motor can't be used, because " + problem + '.'};
}

ThrustCurveClient::ThrustCurveClient(QUrl address, QObject* parent) : QObject(parent), address_(std::move(address)) {
    wait_.setSingleShot(true);
}

ThrustCurveClient::~ThrustCurveClient() { Stop(); }

void ThrustCurveClient::Search(const MotorQuery& query, std::function<void(MotorList)> done) {
    QUrlQuery items;
    if (!query.name.empty()) {
        items.addQueryItem(QStringLiteral("commonName"), QString::fromStdString(query.name));
    } else {
        items.addQueryItem(QStringLiteral("impulseClass"), QString::fromStdString(query.impulseClass));
    }
    items.addQueryItem(QStringLiteral("maxResults"), QStringLiteral("0")); // All of them
    QUrl url = address_.resolved(QUrl(QStringLiteral("search.json")));
    url.setQuery(items);
    Ask(url, [query, done = std::move(done)](const QByteArray& body, const std::string& error) {
        done(error.empty() ? ReadSearch(body.toStdString(), query) : MotorList{{}, error});
    });
}

void ThrustCurveClient::Download(const ListedMotor& listed, std::function<void(FoundMotor)> done) {
    QUrlQuery items;
    items.addQueryItem(QStringLiteral("motorId"), QString::fromStdString(listed.id));
    items.addQueryItem(QStringLiteral("data"), QStringLiteral("samples"));
    QUrl url = address_.resolved(QUrl(QStringLiteral("download.json")));
    url.setQuery(items);
    Ask(url, [listed, done = std::move(done)](const QByteArray& body, const std::string& error) {
        done(error.empty() ? ReadDownload(body.toStdString(), listed) : FoundMotor{std::nullopt, error});
    });
}

void ThrustCurveClient::Stop() {
    wait_.stop();
    wait_.disconnect();
    if (reply_) {
        reply_->disconnect(this);
        reply_->abort();
        reply_->deleteLater();
        reply_ = nullptr;
    }
}

void ThrustCurveClient::Ask(const QUrl& url, Answer answer) {
    Stop();
    connect(&wait_, &QTimer::timeout, this, [this, url, answer = std::move(answer)] {
        const Answer kept = answer; // The answer may ask again, which removes this connection.
        if (const auto known = known_.find(url); known != known_.end()) {
            const QByteArray body = known->second;
            kept(body, {});
        } else {
            Send(url, kept);
        }
    });
    const bool isKnown = known_.contains(url);
    const qint64 since = last_.isValid() ? last_.elapsed() : kMsBetweenRequests;
    wait_.start(isKnown ? 0 : static_cast<int>(std::max<qint64>(0, kMsBetweenRequests - since)));
}

void ThrustCurveClient::Send(const QUrl& url, const Answer& answer) {
    last_.start();
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Spark Designer"));
    request.setTransferTimeout(kTimeoutMs);
    QNetworkReply* reply = network_.get(request);
    reply_ = reply;
    connect(reply, &QNetworkReply::downloadProgress, this, [reply](qint64 received, qint64) {
        if (received > kLargestAnswer) {
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, url, answer] {
        reply->deleteLater();
        reply_ = nullptr;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        if (status == 429) {
            answer({}, "ThrustCurve.org gets too many requests now. Try again in a minute.");
        } else if (status == 400) { // The body says what was wrong.
            answer(body, {});
        } else if (reply->error() != QNetworkReply::NoError) {
            answer({}, "ThrustCurve.org can't be reached. " + reply->errorString().toStdString());
        } else {
            known_[url] = body;
            answer(body, {});
        }
    });
}

} // namespace spark3d::services::motors
