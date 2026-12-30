#include "pch.h"
#include <shellapi.h>
#include "HandleLinkHook.h"

#include <string_view>

#include "Downloader.h"
#include "config/I18nManager.h"
#include "misc/Hotkey.hpp"
#include "osu/BeatmapManager.h"
#include "osu/LinkParser.hpp"
#include "utils/gui_utils.h"

namespace features {
void HandleLinkHook::drawMain() {
    std::lock_guard lock(m_SettingsMutex);
    auto &lang = i18n::I18nManager::GetInstance();

    ImGui::Checkbox(lang.getTextCStr("Enabled"), f_Enabled.getPtr());
    GuiHelper::ShowTooltip(lang.getTextCStr("HandleLinkDesc"));

    ImGui::InputText(lang.getTextCStr("Domain"), f_Domain.getPtr());
    GuiHelper::ShowTooltip(lang.getTextCStr("HandleLinkDomainDesc"));
}

FeatureInfo &HandleLinkHook::getInfo() {
    static auto info = FeatureInfo{
        .category = "Downloader",
        .groupName = "HandleLink"
    };

    return info;
}

BOOL __stdcall HandleLinkHook::ShellExecuteExW_Hook(SHELLEXECUTEINFOW *pExecInfo) {
    if (!pExecInfo || !pExecInfo->lpFile || !std::wstring_view(pExecInfo->lpFile).starts_with(L"http") ||
        misc::Hotkey::IsDown(VK_CONTROL))
        return HookManager::CallOriginal(ShellExecuteExW_Hook, pExecInfo);

    auto &inst = GetInstance();
    std::string domain;
    {
        std::lock_guard lock(inst.m_SettingsMutex);
        if (inst.f_Enabled.getValue())
            domain = inst.f_Domain.getValue();
    }
    if (domain.empty())
        return HookManager::CallOriginal(ShellExecuteExW_Hook, pExecInfo);

    auto info = osu::LinkParser::ParseUrl(utils::ws2s(pExecInfo->lpFile), domain);
    if (!info)
        return HookManager::CallOriginal(ShellExecuteExW_Hook, pExecInfo);

    if (misc::Hotkey::IsDown(VK_SHIFT)) {
        auto &maps = osu::BeatmapManager::GetInstance();
        info->directDownload = info->type == downloader::BeatmapType::Sid
            ? !maps.hasBeatmapSet(info->id)
            : !maps.hasBeatmap(info->id);
    }
    Downloader::GetInstance().postSearch(*info);
    return false;
}

HandleLinkHook::HandleLinkHook() :
    Feature(),
    f_Enabled("HandleLinkEnabled", true),
    f_Domain("HandleLinkDomain", "osu.ppy.sh") {
    const HMODULE hMod = GetModuleHandleA("shell32.dll");
    if (!hMod) {
        LOGE("Cannot get shell32.dll handle! Error code: %d, HandleLink hook will not be initilized!", GetLastError());
        return;
    }
    const auto pFunc = (decltype(&ShellExecuteExW_Hook))GetProcAddress(hMod, "ShellExecuteExW");
    if (!pFunc) {
        LOGE("Cannot get ShellExecuteExW address! Error code: %d, HandleLink hook will not be initilized!", GetLastError());
        return;
    }
    HookManager::InstallHook(pFunc, ShellExecuteExW_Hook);
    LOGI("Inited HandleLink hook");
}
}
