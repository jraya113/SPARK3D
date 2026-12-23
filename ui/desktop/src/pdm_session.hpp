#pragma once

#include "spark3d/services/pdm/workspace.hpp"

#include <QObject>
#include <QString>
#include <QThread>

#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::ui::desktop {

/// A vault on this computer and the program that serves it.
struct LocalPdmServer {
    std::filesystem::path program;
    std::filesystem::path vault;
    int port = 47820;
    bool network = false; // Other computers may connect

    [[nodiscard]] services::pdm::ServerAddress Address() const;
    /// Makes the vault, with its first user. Throws VaultError.
    void Create(const std::string& name, const std::string& user, const std::string& password) const;
    /// Starts the server unless it runs already, and waits until it answers. Throws VaultError.
    void Start() const;
    void BackUp(const std::filesystem::path& folder) const;
};

/// The connection of the PDM tab. The work runs on a thread of its own, one job after the other, so
/// that the window never waits for the server or the disk.
class PdmSession final : public QObject {
    Q_OBJECT

public:
    struct Login {
        services::pdm::ServerAddress address;
        std::optional<LocalPdmServer> local; // Started when it does not answer
        std::string user;
        std::string password;
        std::filesystem::path folder; // Of the copies. Each vault has a folder of its own in it
        std::string computer;
    };
    /// What the jobs work with. Only touched on the thread.
    struct Access {
        std::mutex guard; // For `client`, which Cancel uses from the other thread
        std::unique_ptr<services::pdm::VaultClient> client;
        std::unique_ptr<services::pdm::Workspace> files;
        services::pdm::VaultClient::About vault;
        Login login;

        void Open(const Login& with);
        void Close();
    };
    using Problem = services::pdm::VaultError;

    explicit PdmSession(QObject* parent = nullptr);
    ~PdmSession() override;

    /// Runs `work` on the thread and then `done` here with what it returned, or `failed`. A job with
    /// a title shows its progress and can be cancelled.
    template <typename Result>
    void Run(const QString& title, std::function<Result(Access&)> work, std::function<void(Result)> done,
             std::function<void(const Problem&)> failed) {
        jobs_.push_back({title, [this, work = std::move(work), done = std::move(done), failed = std::move(failed)]() {
                             std::shared_ptr<Result> result;
                             std::shared_ptr<Problem> problem;
                             try {
                                 result = std::make_shared<Result>(Try<Result>(work));
                             } catch (const Problem& error) {
                                 problem = std::make_shared<Problem>(error);
                             } catch (const std::exception& error) {
                                 problem = std::make_shared<Problem>(error.what());
                             }
                             return [result, problem, done, failed]() {
                                 if (problem) {
                                     failed(*problem);
                                 } else {
                                     done(std::move(*result));
                                 }
                             };
                         }});
        Next();
    }

    /// Stops the job that runs now. Files that have arrived stay.
    void Cancel();
    /// The title of the running or waiting job that has one.
    [[nodiscard]] QString Busy() const;
    [[nodiscard]] bool IsIdle() const { return !running_ && jobs_.empty(); }

signals:
    void BusyChanged();
    void Progress(const QString& text);

private:
    struct Job {
        QString title;
        std::function<std::function<void()>()> run; // On the thread. Returns what to do here
    };

    template <typename Result>
    Result Try(const std::function<Result(Access&)>& work) {
        if (access_.client) {
            access_.client->Resume();
        }
        try {
            return work(access_);
        } catch (const Problem& error) {
            if (!access_.client || !Repair(error)) {
                throw;
            }
        }
        return work(access_);
    }
    /// Signs in again after the server was restarted. False when that cannot help.
    [[nodiscard]] bool Repair(const Problem& error);
    void Next();

    QThread thread_;
    QObject* worker_ = nullptr;
    Access access_;
    std::deque<Job> jobs_;
    bool running_ = false;
    QString runningTitle_;
};

} // namespace spark3d::ui::desktop
