#pragma once
#include <deque>
#include <functional>
#include <thread>

#include "BlockingContainer.hpp"
#include "Downloader.h"


namespace features {

class MultiDownload : public Feature {
    MultiDownload();
    std::thread t_SearchThread;

public:
    struct Task {
        int id, beg, end;
        std::string source;
        std::string url;
        downloader::BeatmapType type;
        std::function<bool(const nlohmann::json &)> filter;
    };

private:
    container::Blocking<std::deque<Task>> m_Queue;

    [[noreturn]] static void SearchThread();

public:
    static MultiDownload &GetInstance() {
        static MultiDownload instance;
        return instance;
    }

    void doRequest(const Task &task, const char *status = "");

    FeatureInfo &getInfo() override;
    void drawMain() override;

};

}
