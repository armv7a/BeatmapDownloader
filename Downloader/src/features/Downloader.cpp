#include "pch.h"
#include "Downloader.h"

#include <algorithm>
#include <curl.h>
#include <mutex>
#include <optional>
#include <shellapi.h>
#include <system_error>

#include "DownloadQueue.h"
#include "api/Provider.h"
#include "api/Sayobot.h"
#include "config/I18nManager.h"
#include "misc/Color.h"
#include "osu/BeatmapManager.h"
#include "ui/SearchResultUi.h"
#include "utils/gui_utils.h"

static std::atomic<uint64_t> s_LastSwitchToast{0};

features::Downloader::Downloader() :
    Feature(),
    f_GrantOsuAccount("GrantOsuAccount", false),
    f_OsuAccount("OsuAccount", osu::Account{}),
    f_Mirror("DownloadMirror", downloader::DownloadMirror::Sayobot),
    f_DownloadType("DownloadType", downloader::DownloadType::Full),
    f_DownloadThreads("DownloadThreads", 3),
    f_MoveToOsuFolder("MoveToOsuFolder", false),
    f_ProxySeverType("ProxyServerType", downloader::ProxyServerType::Disabled),
    f_ProxySever("ProxyServer", "localhost:7890"),
    f_ProxySeverPassword("ProxyServerPassword", ""),
    f_EnableCustomUserAgent("EnableCustomUserAgent", false),
    f_CustomUserAgent("CustomUserAgent",
                      "BeatmapDownloader/1.0 (+https://github.com/armv7a/BeatmapDownloader)") {
    curl_global_init(CURL_GLOBAL_ALL);

    if (const int threads = std::clamp(f_DownloadThreads.getValue(), downloader::DOWNLOAD_THREADS_MIN,
                                       downloader::DOWNLOAD_THREADS_MAX);
        threads != f_DownloadThreads.getValue()) {
        f_DownloadThreads.setValue(threads);
    }
    DownloadQueue::GetInstance().setThreadCount(f_DownloadThreads.getValue());

    t_SearchThread = std::thread(SearchThread);
    t_SearchThread.detach();
    LOGI("Inited Downloader");
}

std::vector<features::downloader::DownloadMirror> features::Downloader::getMirrorCandidates() {
    std::lock_guard lock(m_SettingsMutex);
    const auto primary = f_Mirror.getValue();

    std::vector<downloader::DownloadMirror> ret;
    for (const auto *provider : api::Provider::GetRegistered()) {
        const auto mirror = provider->getEnum();
        if (mirror == downloader::DownloadMirror::OsuOfficial && !f_GrantOsuAccount.getValue())
            continue;
        if (mirror == primary)
            ret.insert(ret.begin(), mirror);
        else
            ret.push_back(mirror);
    }

    return ret;
}

std::pair<std::string, std::string> features::Downloader::getOfficialCredentials() {
    std::lock_guard lock(m_SettingsMutex);
    if (!f_GrantOsuAccount.getValue())
        return {};
    return {f_OsuAccount->username(), f_OsuAccount->password().md5()};
}

bool features::Downloader::noVideo() {
    std::lock_guard lock(m_SettingsMutex);
    return f_DownloadType.getValue() == downloader::DownloadType::NoVideo;
}

features::downloader::NetworkSettings features::Downloader::getNetworkSettings() {
    std::lock_guard lock(m_SettingsMutex);
    return {f_EnableCustomUserAgent.getValue() ? f_CustomUserAgent.getValue() : DEFAULT_USER_AGENT,
            f_ProxySeverType.getValue(), f_ProxySever.getValue(), f_ProxySeverPassword.getValue()};
}

void features::Downloader::download(DownloadTask &task) {
    auto &lang = i18n::I18nManager::GetInstance();
    const auto &bm = task.bm;
    const auto path = utils::GetCurrentDirPath() / L"downloads" / (std::to_string(bm.sid) + ".osz");
    auto partial = path;
    partial += L".part";

    LOGI("Start download: %d %s-%s (%s)", bm.sid, bm.artist.c_str(), bm.title.c_str(), bm.author.c_str());
    GuiHelper::ShowInfoToast(lang.getTextCStr("StartDownload"), bm.sid);

    const auto mirrors = getMirrorCandidates();
    std::optional<downloader::DownloadMirror> lastMirror;
    bool success = false;

    for (int round = 0; round < downloader::DOWNLOAD_RETRY_ROUNDS && !success; ++round) {
        for (const auto mirror : mirrors) {
            const auto *provider = api::Provider::GetRegisteredByEnum(mirror);
            if (provider == nullptr)
                continue;

            if (lastMirror && mirror != *lastMirror) {
                LOGW("Download failed, switching mirror: %s", provider->getName().data());

                if (const auto now = GetTickCount64(); now - s_LastSwitchToast.load() > 3000) {
                    s_LastSwitchToast.store(now);
                    GuiHelper::ShowWarnToast(lang.getTextCStr("SwitchingMirror"), provider->getName().data());
                }
            }

            lastMirror = mirror;
            task.dlSize = 0;
            task.totalSize = 0;
            if (!provider->downloadBeatmap(task, partial))
                continue;
            if (!utils::IsOszArchive(partial)) {
                LOGW("Invalid beatmap archive from %s: %d", provider->getName().data(), bm.sid);
                continue;
            }

            success = true;
            break;
        }
    }

    if (!success || !MoveFileExW(partial.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        if (!success) {
            LOGW("Download failed (out of retry times): %d", bm.sid);
            GuiHelper::ShowWarnToast(lang.getTextCStr("DownloadFailedOORT"), bm.sid);
        } else {
            LOGW("Cannot save beatmapset %d: %lu", bm.sid, GetLastError());
            GuiHelper::ShowWarnToast(lang.getTextCStr("DownloadSaveFailed"), bm.sid);
        }
        std::error_code ec;
        remove(partial, ec);
        return;
    }

    bool moveToSongs;
    {
        std::lock_guard lock(m_SettingsMutex);
        moveToSongs = f_MoveToOsuFolder.getValue();
    }
    bool importStarted;
    if (moveToSongs) {
        const auto songs = utils::GetOsuDirPath() / "Songs";
        std::error_code ec;
        create_directories(songs, ec);
        importStarted = !ec && MoveFileExW(path.c_str(), (songs / path.filename()).c_str(),
                                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
    } else {
        const auto result = ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_HIDE);
        importStarted = reinterpret_cast<INT_PTR>(result) > 32;
    }

    if (importStarted) {
        osu::BeatmapManager::GetInstance().addBeatmap(bm);
        LOGI("Finished downloading beatmapset: %d", bm.sid);
        GuiHelper::ShowSuccessToast(lang.getTextCStr("DownloadSuccess"), bm.sid);
    } else {
        LOGW("Failed to open or move beatmap archive: %d", bm.sid);
        GuiHelper::ShowWarnToast(lang.getTextCStr("BeatmapImportFailed"), bm.sid);
    }
}

[[noreturn]] void features::Downloader::SearchThread() {
    auto &inst = GetInstance();
    auto &lang = i18n::I18nManager::GetInstance();

    while (true) {
        auto info = inst.m_SearchQueue.pop_front();
        LOGD("Poped search: %d", info.id);

        const auto mirrors = inst.getMirrorCandidates();
        std::optional<osu::Beatmap> found;

        for (const auto mirror : mirrors) {
            const auto *provider = api::Provider::GetRegisteredByEnum(mirror);
            if (provider == nullptr)
                continue;

            found = provider->searchBeatmap(info);
            if (found.has_value())
                break;

            LOGD("Search failed on mirror %s, trying another.", provider->getName().data());
        }

        if (found.has_value()) {
            auto &bm = *found;
            if (info.directDownload && osu::BeatmapManager::GetInstance().hasBeatmap(bm)) {
                LOGI("Already has beatmapsets: %d, skipped direct download.", bm.sid);
                GuiHelper::ShowInfoToast(lang.getTextCStr("ExistsBeatmapSkipAutoDownload"), bm.sid);
            } else if (info.directDownload) {
                inst.postDownload(bm);
            } else {
                ui::search::result::ShowSearchInfo(bm);
            }
        } else {
            LOGW("No such map found on all mirrors. ID=%d, Type=%s", info.id,
                 info.type == downloader::BeatmapType::Sid ? "beatmapsets" : "beatmapid");
            GuiHelper::ShowWarnToast(lang.getTextCStr("SearchFailed"), info.type == downloader::BeatmapType::Sid ? "sid" : "bid", info.id);
        }

        if (info.directDownload) {
            std::lock_guard lock(inst.m_SearchMutex);
            inst.m_DirectSearches.erase({info.type, info.id});
        }
    }
}

void features::Downloader::drawMain() {
    std::lock_guard lock(m_SettingsMutex);
    auto &lang = i18n::I18nManager::GetInstance();
    ImGui::Checkbox(lang.getTextCStr("GrantOsuAccount"), f_GrantOsuAccount.getPtr());
    GuiHelper::ShowTooltip(lang.getTextCStr("GrantOsuAccountDesc"));

    if (f_GrantOsuAccount.getValue()) {
        static std::string un = f_OsuAccount->username();
        static std::string pw;
        ImGui::Indent();
        if (ImGui::InputText(lang.getTextCStr("Username"), &un)) {
            f_OsuAccount->setUsername(un);
        }
        if (ImGui::PasswordInputText(lang.getTextCStr("Password"), &pw)) {
            f_OsuAccount->setPassword(pw);
        }
        if (!f_OsuAccount->password().empty()) {
            ImGui::SameLine();
            if (ImGui::SmallButton(lang.getTextCStr("Clear"))) {
                pw.clear();
                f_OsuAccount->setPassword(pw);
            }
        }
        ImGui::Unindent();
    }

    ImGui::Checkbox(lang.GetTextCStr("MoveToOsuFolder"), f_MoveToOsuFolder.getPtr());
    GuiHelper::ShowTooltip(lang.GetTextCStr("MoveToOsuFolderDesc"));

#pragma region Mirror
    static const char *mirrorNames[] = {
        "Osu! (official)",
        "Sayobot",
        "Hinai",
    };
    static int mirrorIdx = (int)f_Mirror.getValue();
    if (ImGui::Combo(lang.getTextCStr("Mirror"), &mirrorIdx, mirrorNames, IM_ARRAYSIZE(mirrorNames))) {
        f_Mirror.setValue(static_cast<downloader::DownloadMirror>(mirrorIdx));
    }
    GuiHelper::ShowTooltip(lang.getTextCStr("MirrorDesc"));
#pragma endregion

#pragma region DownloadType
    static const char *downloadTypeNames[] = {
        "Full",
        "NoVideo",
    };
    static int downloadTypeIdx = (int)f_DownloadType.getValue();
    if (ImGui::Combo(lang.getTextCStr("DownloadType"), &downloadTypeIdx, downloadTypeNames, IM_ARRAYSIZE(downloadTypeNames))) {
        f_DownloadType.setValue(static_cast<downloader::DownloadType>(downloadTypeIdx));
    }
#pragma endregion

#pragma region DownloadThreads
    if (ImGui::SmallButton("-##downloadthreads") && f_DownloadThreads.getValue() > downloader::DOWNLOAD_THREADS_MIN) {
        f_DownloadThreads.setValue(f_DownloadThreads.getValue() - 1);
        DownloadQueue::GetInstance().setThreadCount(f_DownloadThreads.getValue());
    }
    ImGui::SameLine();
    ImGui::Text("%d", f_DownloadThreads.getValue());
    ImGui::SameLine();
    if (ImGui::SmallButton("+##downloadthreads") && f_DownloadThreads.getValue() < downloader::DOWNLOAD_THREADS_MAX) {
        f_DownloadThreads.setValue(f_DownloadThreads.getValue() + 1);
        DownloadQueue::GetInstance().setThreadCount(f_DownloadThreads.getValue());
    }
    ImGui::SameLine();
    ImGui::TextUnformatted(lang.getTextCStr("DownloadThreads"));
    GuiHelper::ShowTooltip(lang.getTextCStr("DownloadThreadsDesc"));
#pragma endregion

    if (f_Mirror.getValue() == downloader::DownloadMirror::OsuOfficial && !f_GrantOsuAccount.getValue()) {
        ImGui::TextColored(color::Orange, "%s", lang.getTextCStr("NotGrantOsuAccountButUseOfficialWarn"));
    }

    static const char *proxyTypeNames[] = {
        "Disabled",
        "HTTP",
        "Socks5"
    };
    static int proxyTypeIdx = (int)f_ProxySeverType.getValue();
    if (ImGui::Combo(lang.getTextCStr("ProxyServerType"), &proxyTypeIdx, proxyTypeNames, IM_ARRAYSIZE(proxyTypeNames))) {
        f_ProxySeverType.setValue(static_cast<downloader::ProxyServerType>(proxyTypeIdx));
    };
    GuiHelper::ShowTooltip(lang.getTextCStr("ProxyServerDesc"));

    if (f_ProxySeverType.getValue() != downloader::ProxyServerType::Disabled) {
        ImGui::Indent();
        ImGui::InputText(lang.getTextCStr("ProxyServer"), f_ProxySever.getPtr());
        GuiHelper::ShowTooltip("e.g.: localhost:7890");
        ImGui::InputText(lang.getTextCStr("ProxyServerPassword"), f_ProxySeverPassword.getPtr());
        GuiHelper::ShowTooltip("e.g.: username:password");
        ImGui::Unindent();
    }

    ImGui::Checkbox(lang.getTextCStr("EnableCustomUserAgent"), f_EnableCustomUserAgent.getPtr());
    GuiHelper::ShowTooltip(lang.getTextCStr("CustomUserAgentDesc"));
    if (f_EnableCustomUserAgent.getValue()) {
        ImGui::Indent();
        ImGui::InputText("User-Agent", f_CustomUserAgent.getPtr());
        ImGui::Unindent();
    }
}

features::FeatureInfo &features::Downloader::getInfo() {
    static FeatureInfo info = {"Downloader", "Download"};
    return info;
}

void features::Downloader::postSearch(const downloader::BeatmapInfo &info) {
    if (info.directDownload) {
        auto &maps = osu::BeatmapManager::GetInstance();
        if (info.type == downloader::BeatmapType::Sid) {
            if (maps.hasBeatmapSet(info.id) || DownloadQueue::GetInstance().hasDownloadMapSet(info.id))
                return;
        } else if (maps.hasBeatmap(info.id)) {
            return;
        }

        std::lock_guard lock(m_SearchMutex);
        if (!m_DirectSearches.emplace(info.type, info.id).second)
            return;
    }
    m_SearchQueue.push_back(info);
}

void features::Downloader::postDownload(const osu::Beatmap &bm) {
    if (bm.sid <= 0) {
        LOGW("Invalid beatmapsets id: %d, skipped download.", bm.sid);
        return;
    }

    DownloadQueue::GetInstance().addTask(bm);
}
