#pragma once
#include "Provider.h"

namespace api {
class Hinai : public Provider {
    int32_t _convertToSetId(const features::downloader::BeatmapInfo &info) const;

public:
    Hinai();

    // Inherited via Provider
    std::optional<osu::Beatmap> searchBeatmap(const features::downloader::BeatmapInfo &) const override;
    bool downloadBeatmap(features::DownloadTask &, const std::filesystem::path &) const override;
};
}; // namespace api
