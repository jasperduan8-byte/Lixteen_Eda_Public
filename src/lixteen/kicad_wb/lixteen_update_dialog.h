#pragma once

#include "lixteen/update/auto_updater.h"

#include <wx/dialog.h>

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>

class wxStaticText;
class wxTextCtrl;

namespace lixteen::wb
{

class MacCardPanel;
class MacStatusBadge;
class MacToolbarButton;

namespace detail
{
class MacProgressBar;
}

class LixteenUpdateDialog : public wxDialog
{
public:
    struct Options
    {
        std::string current_version;
        int         current_hotfix_rev = -1;  ///< <0 auto-detects from BUILD_MANIFEST.json
        std::string manifest_url_override;
        std::filesystem::path cache_dir;
        std::optional<lixteen::update::UpdateCheckResult> initial_check;
        std::function<void(const lixteen::update::UpdateCheckResult&)> on_check_completed;
        std::function<void(const std::string& version)>                on_skip_version;
        std::function<bool(const lixteen::update::UpdateManifest&,
                           const std::filesystem::path& installerPath,
                           std::string* outErr)>                    on_apply_update_and_restart;
    };

    LixteenUpdateDialog(wxWindow* aParent, Options aOptions);
    ~LixteenUpdateDialog() override;

    void ApplyCurrentTheme();

private:
    enum class State
    {
        Checking = 0,
        UpToDate,
        UpdateAvailable,
        Downloading,
        Verifying,
        ReadyToRestart,
        Error
    };

    void setState(State aState);
    void showUpdateFailure(const char* aStage, const std::string& aReason);
    void applyCheckResult(const lixteen::update::UpdateCheckResult& aResult);
    void startCheckAsync();
    void startDownloadAsync();
    void requestCancelWorker();

    Options                          m_options;
    State                            m_state = State::Checking;
    lixteen::update::UpdateCheckResult m_checkResult;

    std::shared_ptr<std::atomic<bool>> m_cancelToken;
    std::atomic<bool>                  m_workerActive{false};
    std::thread                        m_workerThread;

    wxStaticText*                    m_titleLbl       = nullptr;
    wxStaticText*                    m_subtitleLbl    = nullptr;
    MacStatusBadge*                  m_statusBadge    = nullptr;
    MacCardPanel*                    m_notesCard      = nullptr;
    wxTextCtrl*                      m_notesCtrl      = nullptr;
    detail::MacProgressBar*          m_progressBar    = nullptr;
    wxStaticText*                    m_progressLbl    = nullptr;
    MacToolbarButton*                m_websiteBtn     = nullptr;
    MacToolbarButton*                m_skipBtn        = nullptr;
    MacToolbarButton*                m_laterBtn       = nullptr;
    MacToolbarButton*                m_primaryBtn     = nullptr;
};

} // namespace lixteen::wb
