#include "pch.h"
#include "DownloadQueue.h"

#include <algorithm>
#include <thread>

#include "Downloader.h"
#include "config/I18nManager.h"
#include "utils/gui_utils.h"

namespace features {

bool DownloadQueue::hasDownloadMapSet(int sid) {
    std::lock_guard lock(m_Mutex);
    return m_Sids.contains(sid);
}

void DownloadQueue::addTask(const osu::Beatmap &bm) {
    std::lock_guard lock(m_Mutex);
    if (!m_Sids.insert(bm.sid).second)
        return;
    m_Waiting.push_back(std::make_shared<DownloadTask>(bm));
    m_Ready.notify_one();
}

void DownloadQueue::setThreadCount(int count) {
    std::lock_guard lock(m_Mutex);
    m_Target = count;
    while (m_Workers < m_Target) {
        std::thread(&DownloadQueue::worker, this).detach();
        ++m_Workers;
    }
    m_Ready.notify_all();
}

void DownloadQueue::worker() {
    std::unique_lock lock(m_Mutex);
    for (;;) {
        m_Ready.wait(lock, [this] { return m_Workers > m_Target || !m_Waiting.empty(); });
        if (m_Workers > m_Target) {
            --m_Workers;
            return;
        }

        auto task = std::move(m_Waiting.front());
        m_Waiting.pop_front();
        m_Active.push_back(task);
        lock.unlock();
        Downloader::GetInstance().download(*task);
        lock.lock();
        std::erase(m_Active, task);
        m_Sids.erase(task->bm.sid);
    }
}

bool DownloadQueue::drawTaskItem(const DownloadTask &item, bool active) const {
    auto &lang = i18n::I18nManager::GetInstance();
    ImGui::BeginGroupPanel(std::to_string(item.bm.sid).c_str());
    ImGui::Text("%s - %s [%s]", item.bm.artist.c_str(), item.bm.title.c_str(), item.bm.author.c_str());

    bool cancel = false;
    if (active) {
        const auto downloaded = item.dlSize.load();
        const auto total = item.totalSize.load();
        const float progress = total > 0 ? static_cast<float>(downloaded) / total : 0.f;
        if (downloaded > 0 && total > 0)
            ImGui::Text("%.2fMB / %.2fMB (%.2f%%)", downloaded / 1048576.0, total / 1048576.0, progress * 100);
        else
            ImGui::TextUnformatted(lang.getTextCStr("Connecting"));
        ImGui::ProgressBar(progress, ImVec2(-1, 1));
    } else {
        cancel = ImGui::Button(lang.getTextCStr("CancelDownload"));
    }
    ImGui::EndGroupPanel();
    return cancel;
}

void DownloadQueue::drawMain() {
    std::lock_guard lock(m_Mutex);
    if (m_Sids.empty()) {
        const char *empty = i18n::I18nManager::GetTextCStr("Empty");
        const auto size = ImGui::CalcTextSize(empty);
        ImGui::SetCursorPosX((ImGui::GetWindowSize().x - size.x) * 0.5f);
        ImGui::SetCursorPosY((ImGui::GetWindowSize().y - size.y) * 0.5f);
        ImGui::TextUnformatted(empty);
        return;
    }

    for (const auto &task : m_Active)
        drawTaskItem(*task, true);

    int cancel = -1;
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(m_Waiting.size()));
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            if (drawTaskItem(*m_Waiting[i], false))
                cancel = i;
        }
    }
    if (cancel >= 0) {
        m_Sids.erase(m_Waiting[cancel]->bm.sid);
        m_Waiting.erase(m_Waiting.begin() + cancel);
    }
}

FeatureInfo &DownloadQueue::getInfo() {
    static auto info = FeatureInfo{
        "DownloadQueue",
        ""
    };
    return info;
}

}
