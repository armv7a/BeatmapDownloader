#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <unordered_set>
#include <vector>

#include "osu/Beatmap.h"
#include "Feature.h"

namespace features {
struct DownloadTask {
    explicit DownloadTask(const osu::Beatmap &map) : bm(map) {}

    const osu::Beatmap bm;
    std::atomic<int64_t> dlSize{0};
    std::atomic<int64_t> totalSize{0};
};

class DownloadQueue : public Feature {
    DownloadQueue() = default;

    std::mutex m_Mutex;
    std::condition_variable m_Ready;
    std::deque<std::shared_ptr<DownloadTask>> m_Waiting;
    std::vector<std::shared_ptr<DownloadTask>> m_Active;
    std::unordered_set<int> m_Sids;
    int m_Workers = 0;
    int m_Target = 0;

    void worker();
    bool drawTaskItem(const DownloadTask &item, bool active) const;

public:
    static DownloadQueue &GetInstance() {
        static DownloadQueue instance;
        return instance;
    }

    bool hasDownloadMapSet(int sid);
    void addTask(const osu::Beatmap &bm);
    void setThreadCount(int count);
    void drawMain() override;
    FeatureInfo &getInfo() override;
};
}
