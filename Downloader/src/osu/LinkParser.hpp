#pragma once

#include <charconv>
#include <cstdint>
#include <optional>
#include <regex>
#include <string_view>

#include "features/Downloader.h"

namespace osu {

class LinkParser {
public:
    static std::optional<features::downloader::BeatmapInfo> ParseLink(
        const std::string &link,
        const features::downloader::BeatmapType defIdType = features::downloader::BeatmapType::Sid) {

        static const std::regex sidRegex(R"((?:^|[/=])(?:beatmapsets|s)/(\d+))");
        static const std::regex bidRegex(R"((?:^|[/=])(?:beatmaps|b)/(\d+))");
        static const std::regex idRegex(R"((beatmapsets|s|beatmaps|b)?(\d+)\r?)");

        std::smatch match;
        if (std::regex_search(link, match, sidRegex) && match.size() > 1) {
            if (const auto id = ParseId(match[1].str()); id.has_value()) {
                return features::downloader::BeatmapInfo{features::downloader::BeatmapType::Sid, *id};
            }
        }

        if (std::regex_search(link, match, bidRegex) && match.size() > 1) {
            if (const auto id = ParseId(match[1].str()); id.has_value()) {
                return features::downloader::BeatmapInfo{features::downloader::BeatmapType::Bid, *id};
            }
        }

        if (std::regex_match(link, match, idRegex)) {
            if (const auto id = ParseId(match[2].str()); id.has_value()) {
                using features::downloader::BeatmapType;
                auto type = defIdType;
                if (match[1].matched)
                    type = match[1] == "s" || match[1] == "beatmapsets" ? BeatmapType::Sid : BeatmapType::Bid;
                return features::downloader::BeatmapInfo{type, *id};
            }
        }

        return {};
    }

    static std::optional<features::downloader::BeatmapInfo> ParseUrl(std::string_view url, std::string_view domain) {
        const auto stripScheme = [](std::string_view &s) {
            if (s.starts_with("https://"))
                s.remove_prefix(8);
            else if (s.starts_with("http://"))
                s.remove_prefix(7);
            else
                return false;
            return true;
        };
        if (!stripScheme(url))
            return {};
        stripScheme(domain);
        while (domain.ends_with('/'))
            domain.remove_suffix(1);
        if (domain.empty() || !url.starts_with(domain))
            return {};

        auto path = url.substr(domain.size());
        if (!path.starts_with('/'))
            return {};
        path.remove_prefix(1);
        const auto slash = path.find('/');
        const auto route = path.substr(0, slash);
        if (slash == std::string_view::npos || (route != "beatmapsets" && route != "s" && route != "beatmaps" && route != "b"))
            return {};

        path.remove_prefix(slash + 1);
        const auto id = ParseId(path.substr(0, path.find_first_of("/?#")));
        if (!id)
            return {};
        using namespace features::downloader;
        return BeatmapInfo{route == "beatmapsets" || route == "s" ? BeatmapType::Sid : BeatmapType::Bid, *id};
    }

    static std::optional<int> ParseId(std::string_view digits) {
        if (digits.empty())
            return {};
        int id;
        const auto end = digits.data() + digits.size();
        const auto [ptr, ec] = std::from_chars(digits.data(), end, id);
        if (ec != std::errc{} || ptr != end || id <= 0)
            return {};
        return id;
    }
};

}
