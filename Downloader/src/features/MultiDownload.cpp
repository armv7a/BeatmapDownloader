#include "pch.h"
#include "MultiDownload.h"

#include <algorithm>
#include <array>

#include "network/HttpRequest.h"
#include "osu/LinkParser.hpp"
#include "utils/gui_utils.h"

using namespace features;

MultiDownload::MultiDownload() :
    Feature() {
    t_SearchThread = std::thread(SearchThread);
    t_SearchThread.detach();
}

void MultiDownload::doRequest(const Task &task, const char *status) {
    auto &lang = i18n::I18nManager::GetInstance();
    if (task.beg < 0 || task.beg >= task.end) {
        LOGW("Invalid download range: beg=%d, end=%d", task.beg + 1, task.end);
        GuiHelper::ShowWarnToast(lang.getTextCStr("InvalidDLRange"), task.beg + 1, task.end);
        return;
    }

    GuiHelper::ShowInfoToast(lang.getTextCStr("StartDownload" + task.source), task.id, task.beg + 1, task.end, status);
    m_Queue.push_back(task);
}

FeatureInfo &MultiDownload::getInfo() {
    static auto info = FeatureInfo{"MultiDL",
                                   ""};
    return info;
}

void clamp(int *i, int min, int max) {
    if (*i < min)
        *i = min;
    if (*i > max)
        *i = max;
}

// Sid = 0, Bid = 1
int multiDLSelected = 0;

// osu = 0, taiko = 1, fruits = 2, mania = 3
int bpDownloadSelect = 0;
int packDownloadSelected = 0;

const char *modeItems[] = {
    "osu",
    "taiko",
    "fruits",
    "mania"
};

constexpr int BP_MODE_MANIA = 3;
constexpr int BP_KEY_FILTER_MIN = 1;
constexpr int BP_KEY_FILTER_MAX = 10;

const char *bpModItems[] = {
    "DT",
    "NC",
    "HT",
    "HD",
    "HR",
    "FL",
    "EZ",
    "NF",
    "SO"
};

using ModFilter = std::array<bool, IM_ARRAYSIZE(bpModItems)>;
ModFilter bpModFilter{};

bool bpKeyFilterEnabled = true;
int bpKeyFilter = 4;

bool MatchBPModFilter(const nlohmann::json &score, const ModFilter &filter) {
    if (std::ranges::find(filter, true) == filter.end())
        return true;

    if (!score.is_object())
        return false;

    const auto mods = score.find("mods");
    if (mods == score.end() || !mods->is_array())
        return false;

    for (const auto &mod : *mods) {
        if (!mod.is_object())
            continue;

        const auto acronym = mod.find("acronym");
        if (acronym == mod.end() || !acronym->is_string())
            continue;

        const std::string name = acronym->get<std::string>();
        for (int i = 0; i < IM_ARRAYSIZE(bpModItems); ++i) {
            if (filter[i] && name == bpModItems[i])
                return true;
        }
    }

    return false;
}

int GetBPKeyCount(const nlohmann::json &score) {
    if (!score.is_object())
        return -1;

    const auto mods = score.find("mods");
    if (mods != score.end() && mods->is_array()) {
        for (const auto &mod : *mods) {
            if (!mod.is_object())
                continue;

            const auto acronym = mod.find("acronym");
            if (acronym == mod.end() || !acronym->is_string())
                continue;

            const std::string name = acronym->get<std::string>();
            if (name.size() < 2 || name.back() != 'K')
                continue;

            bool isKeyMod = true;
            for (size_t i = 0; i + 1 < name.size(); ++i) {
                if (name[i] < '0' || name[i] > '9') {
                    isKeyMod = false;
                    break;
                }
            }

            if (isKeyMod)
                return std::stoi(name);
        }
    }

    const auto beatmap = score.find("beatmap");
    if (beatmap == score.end() || !beatmap->is_object())
        return -1;

    const auto cs = beatmap->find("cs");
    if (cs == beatmap->end() || !cs->is_number())
        return -1;

    if (cs->is_number_integer())
        return cs->get<int>();

    return static_cast<int>(cs->get<double>() + 0.5);
}

void DoMultiLineDownload(const std::string &s) {
    const auto vec = utils::split(s, "\n");
    LOGD("DoMultiLineDownload split size = %zu", vec.size());

    for (auto &link : vec) {
        auto bi = osu::LinkParser::ParseLink(link, (downloader::BeatmapType)multiDLSelected);
        if (!bi.has_value())
            continue;

        auto &b = *bi;
        b.directDownload = true;
        Downloader::GetInstance().postSearch(b);
        LOGD("DoMultiLineDownload postSearch %s=%d", b.type == downloader::BeatmapType::Sid ? "s" : "b", b.id);
    }
}

void DoBPDownload(int id, int beg, int end) {
    const auto url = std::format("https://osu.ppy.sh/users/{}/scores/best?mode={}&", id, modeItems[bpDownloadSelect]);
    const int keys = bpDownloadSelect == BP_MODE_MANIA && bpKeyFilterEnabled ? bpKeyFilter : 0;
    MultiDownload::GetInstance().doRequest({
        id, beg, end, "BP", url, downloader::BeatmapType::Bid,
        [mods = bpModFilter, keys](const nlohmann::json &score) {
            return MatchBPModFilter(score, mods) && (!keys || GetBPKeyCount(score) == keys);
        }
    });
}

void DoFavDownload(int id, int beg, int end) {
    const auto url = std::format("https://osu.ppy.sh/users/{}/beatmapsets/favourite?", id);
    MultiDownload::GetInstance().doRequest({id, beg, end, "Fav", url, downloader::BeatmapType::Sid});
}

enum class BeatmapStatus : int {
    Ranked = 0,
    Loved,
    Guest,
    Pending,
    Graveyard,
    Nominated,
};

static const char *s_StatusStr[] = {"ranked",
                                    "loved",
                                    "guest",
                                    "pending",
                                    "graveyard",
                                    "nominated"};

void DoMapperDownload(int id, int beg, int end, BeatmapStatus stat) {
    const auto status = s_StatusStr[static_cast<int>(stat)];
    const auto url = std::format("https://osu.ppy.sh/users/{}/beatmapsets/{}?", id, status);
    MultiDownload::GetInstance().doRequest({id, beg, end, "Mapper", url, downloader::BeatmapType::Sid}, status);
}

void DoMostPlayedDownload(int id, int beg, int end) {
    const auto url = std::format("https://osu.ppy.sh/users/{}/beatmapsets/most_played?", id);
    MultiDownload::GetInstance().doRequest({id, beg, end, "MostPlayed", url, downloader::BeatmapType::Bid});
}

void DoPackDownload(int id) {
    std::string mode = "S";
    switch (packDownloadSelected) {
    case 1:
        mode.push_back('T');
        break;
    case 2:
        mode.push_back('C');
        break;
    case 3:
        mode.push_back('M');
        break;
    }
    const std::string link = std::format("https://osu.ppy.sh/beatmaps/packs/{}{}?format=raw", mode.c_str(), id);

    net::curl_get_async(link, [id, selected = packDownloadSelected](int code, auto &res) {
        GET_LANG();
        switch (code) {
        case 200: {
            const auto reg = std::regex(R"(https:\/\/osu\.ppy\.sh\/beatmapsets\/(\d+))");
            auto &dl = Downloader::GetInstance();
            std::smatch match;
            std::string str = res;
            GuiHelper::ShowInfoToast(lang.getTextCStr("StartDownloadPack"), id, modeItems[selected]);
            while (std::regex_search(str, match, reg)) {
                downloader::BeatmapInfo info{downloader::BeatmapType::Sid, std::stoi(match[1]), true};
                dl.postSearch(info);
                str = match.suffix();
            }
            break;
        }
        case 404: {
            LOGW("No such beatmap pack ID=%d(%s) found!", id, modeItems[selected]);
            GuiHelper::ShowWarnToast(lang.getTextCStr("BeatmapPackDownloadFailedNoSuchPackFound"), id, modeItems[selected]);
            break;
        }
        default: {
            LOGW("Beatmap pack download failed with http code: %d", code);
            GuiHelper::ShowWarnToast(lang.getTextCStr("BeatmapPackDownloadFailedResponseCodeNotOk"), code);
            break;
        }
        }

    });
}

void MultiDownload::drawMain() {
    auto &lang = i18n::I18nManager::GetInstance();

#pragma region Multi DL
    {
        ImGui::BeginGroupPanel(lang.getTextCStr("MultiDownloader"));

        static const char *idtypes[] = {"Sid", "Bid"};
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 3);
        ImGui::Combo(lang.getTextCStr("IDSearchDefaultType"), &multiDLSelected, idtypes, IM_ARRAYSIZE(idtypes));
        static std::string multiDLText;

        ImGui::InputTextMultiline("##linklist", &multiDLText, ImVec2(0, 150));
        if (ImGui::Button(lang.getTextCStr("Download"))) {
            DoMultiLineDownload(multiDLText);
        }
        ImGui::SameLine();
        if (ImGui::Button(lang.getTextCStr("Clear"))) {
            multiDLText = "";
        }
        ImGui::Text(lang.getTextCStr("MultiDownloaderDesc"));

        ImGui::EndGroupPanel();
    }
#pragma endregion

#pragma region BP DL
    {
        ImGui::BeginGroupPanel(lang.getTextCStr("BPDownloader"));

        static int id = 0;
        ImGui::Combo(lang.getTextCStr("Mode"), &bpDownloadSelect, modeItems, IM_ARRAYSIZE(modeItems));
        ImGui::InputInt("UID", &id, 1, 100);

        static int begend[] = {0, 100};
        ImGui::DragInt2(lang.getTextCStr("Range"), begend, 1, 1, 100, "%d");
        // GuiHelper::ShowTooltip(lang.getTextCStr("BPDLRangeDesc"));
        clamp(begend, 1, begend[1]);
        clamp(begend + 1, begend[0], 100);

        ImGui::Text(lang.getTextCStr("ModFilter"));
        GuiHelper::ShowTooltip(lang.getTextCStr("BPDLModFilterDesc"));
        for (int i = 0; i < IM_ARRAYSIZE(bpModItems); ++i) {
            if (i % 5 != 0)
                ImGui::SameLine();
            ImGui::Checkbox(bpModItems[i], &bpModFilter[i]);
        }

        if (bpDownloadSelect == BP_MODE_MANIA) {
            ImGui::Checkbox(lang.getTextCStr("KeyFilter"), &bpKeyFilterEnabled);
            GuiHelper::ShowTooltip(lang.getTextCStr("BPDLKeyFilterDesc"));

            ImGui::BeginDisabled(!bpKeyFilterEnabled);
            ImGui::SameLine();
            if (ImGui::SmallButton("-##keyfilter") && bpKeyFilter > BP_KEY_FILTER_MIN)
                --bpKeyFilter;
            ImGui::SameLine();
            ImGui::Text("%dK", bpKeyFilter);
            ImGui::SameLine();
            if (ImGui::SmallButton("+##keyfilter") && bpKeyFilter < BP_KEY_FILTER_MAX)
                ++bpKeyFilter;
            ImGui::EndDisabled();
        }

        if (ImGui::Button(lang.getTextCStr("Download"))) {
            DoBPDownload(id, begend[0] - 1, begend[1]);
        }

        ImGui::EndGroupPanel();
    }
#pragma endregion

#pragma region Fav DL
#define MAX_FAV_DL_COUNT 300
    {
        ImGui::BeginGroupPanel(lang.getTextCStr("FavoriteDownloader"));

        static int id = 0;
        ImGui::InputInt("UID", &id);

        static int begend[] = {1, 100};
        ImGui::DragInt2(lang.getTextCStr("Range"), begend, 1, 1, MAX_FAV_DL_COUNT, "%d");
        clamp(begend, 1, begend[1]);
        clamp(begend + 1, begend[0], MAX_FAV_DL_COUNT);

        if (ImGui::Button(lang.getTextCStr("Download"))) {
            DoFavDownload(id, begend[0] - 1, begend[1]);
        }
        ImGui::EndGroupPanel();
    }
#undef MAX_FAV_DL_COUNT
#pragma endregion

#pragma region Mapper DL
#define MAX_MAPPER_DL_COUNT 99999
    {
        ImGui::BeginGroupPanel(lang.getTextCStr("MapperDownloader"));

        static BeatmapStatus stat = BeatmapStatus::Ranked;
        ImGui::Combo(lang.getTextCStr("BeatmapStatus"), (int *)&stat, s_StatusStr, IM_ARRAYSIZE(s_StatusStr));
        GuiHelper::ShowTooltip(lang.getTextCStr("BeatmapStatusDesc"));

        static int id = 0;
        ImGui::InputInt("UID", &id);

        static int begend[] = {1, 100};
        ImGui::DragInt2(lang.getTextCStr("Range"), begend, 1, 1, MAX_MAPPER_DL_COUNT, "%d");
        clamp(begend, 1, begend[1]);
        clamp(begend + 1, begend[0], MAX_MAPPER_DL_COUNT);

        if (ImGui::Button(lang.getTextCStr("Download"))) {
            DoMapperDownload(id, begend[0] - 1, begend[1], stat);
        }

        ImGui::EndGroupPanel();
    }
#undef MAX_MAPPER_DL_COUNT
#pragma endregion

#pragma region Most Play DL
#define MAX_MOST_PLAY_DL_COUNT 99999
    {
        ImGui::BeginGroupPanel(lang.getTextCStr("MostPlayedDownloader"));

        static int id = 0;
        ImGui::InputInt("UID", &id);

        static int begend[] = {1, 100};
        ImGui::DragInt2(lang.getTextCStr("Range"), begend, 1, 1, MAX_MOST_PLAY_DL_COUNT, "%d");
        clamp(begend, 1, begend[1]);
        clamp(begend + 1, begend[0], MAX_MOST_PLAY_DL_COUNT);

        if (ImGui::Button(lang.getTextCStr("Download"))) {
            DoMostPlayedDownload(id, begend[0] - 1, begend[1]);
        }

        ImGui::EndGroupPanel();
    }
#undef MAX_MOST_PLAY_DL_COUNT
#pragma endregion

#pragma region PackDownload
    {
        ImGui::BeginGroupPanel(lang.getTextCStr("BeatmapPackDownloader"));
        static int id = 0;
        ImGui::Combo(lang.getTextCStr("Mode"), &packDownloadSelected, modeItems, IM_ARRAYSIZE(modeItems));
        ImGui::InputInt(lang.getTextCStr("BeatmapPackId"), &id, 1, 100);
        if (ImGui::Button(lang.getTextCStr("Download"))) {
            DoPackDownload(id);
        }
        ImGui::EndGroupPanel();
    }
#pragma endregion

}

[[noreturn]] void MultiDownload::SearchThread() {
    auto &inst = GetInstance();
    auto &lang = i18n::I18nManager::GetInstance();
    while (true) {
        const auto task = inst.m_Queue.pop_front();
        const auto field = task.type == downloader::BeatmapType::Sid ? "id" : "beatmap_id";
        const auto error = task.source + "DownloadFailed";
        for (int offset = task.beg; offset < task.end; offset += 100) {
            const int limit = (std::min)(100, task.end - offset);
            const auto url = std::format("{}limit={}&offset={}", task.url, limit, offset);
            std::string response;
            int code = -1;
            net::curl_get(url.c_str(), response, &code);
            if (code != 200) {
                LOGW("%s download failed for user %d: HTTP %d", task.source.c_str(), task.id, code);
                if (code == 404)
                    GuiHelper::ShowWarnToast(lang.getTextCStr(error + "UserNotFound"), task.id);
                else
                    GuiHelper::ShowWarnToast(lang.getTextCStr(error + "ResponseCodeNotOk"), code);
                break;
            }

            try {
                const auto page = nlohmann::json::parse(response);
                if (!page.is_array())
                    throw std::invalid_argument("Expected an array");

                for (const auto &item : page) {
                    const auto id = item.find(field);
                    if (id == item.end() || !id->is_number_integer() || *id <= 0 || *id > INT32_MAX)
                        continue;
                    if (task.filter && !task.filter(item))
                        continue;
                    Downloader::GetInstance().postSearch({task.type, id->get<int>(), true});
                }
                if (page.size() < static_cast<size_t>(limit))
                    break;
            } catch (const std::exception &e) {
                LOGW("Cannot parse %s download response: %s", task.source.c_str(), e.what());
                GuiHelper::ShowWarnToast(lang.getTextCStr(error + "ParseFailed"));
                break;
            }
        }
        LOGI("MultiDL search finished");
    }
}
