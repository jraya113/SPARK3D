#pragma once

#include "pdm_session.hpp"

#include <QIcon>
#include <QObject>
#include <QThreadPool>

#include <deque>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

class QTableWidget;
class QTableWidgetItem;

namespace spark3d::ui::desktop {

/// The picture of a file for the lists, as a PNG file in Base64. Empty when there is none, or when the file is too large to
/// make one quickly. Can run on any thread.
[[nodiscard]] std::string SmallPicture(const std::filesystem::path& file, const std::filesystem::path& from = {});

/// Puts small pictures beside the names in the list of files. The vault has those of files that were checked in with one.
/// The others are made here, one after the other, and the vault keeps them.
class PdmListPictures final : public QObject {
    Q_OBJECT

public:
    /// The names are in the first column of `table`, with the ID of the file in `idRole`.
    PdmListPictures(PdmSession& session, QTableWidget& table, int idRole, QObject* parent);
    ~PdmListPictures() override;

    [[nodiscard]] static bool IsOn(); // Kept until the user changes it
    void SetOn(bool on);
    /// After the list changed. With `mayStore`, the vault keeps the pictures that are made here.
    void Show(const std::vector<services::pdm::FileInfo>& files, bool mayStore);
    /// Another vault, or none.
    void Clear();
    /// Makes the rows high enough.
    void FitRows();

private:
    using Id = services::pdm::Id;
    void Place();
    void Ask();
    void Add(const std::string& content, const std::string& picture);
    void MakeNext();
    void Paint(const services::pdm::FileInfo& file, int visit);
    void Store();

    PdmSession& session_;
    QTableWidget& table_;
    int idRole_;
    QIcon none_;
    std::vector<services::pdm::FileInfo> files_;
    bool mayStore_ = false;
    std::map<std::string, QIcon> known_;           // By the contents that they show
    std::set<std::string> asked_;                  // Contents that the vault was asked about, or that failed here
    std::deque<services::pdm::FileInfo> missing_;
    std::map<std::string, std::string> made_;      // Not in the vault yet
    bool isMaking_ = false;
    int visit_ = 0; // Of a vault, so that late answers are dropped
    QThreadPool painter_;
};

} // namespace spark3d::ui::desktop
