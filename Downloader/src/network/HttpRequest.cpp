#include "pch.h"
#include "HttpRequest.h"

#include <memory>

#include "features/Downloader.h"
#include "misc/glob.h"
#include "utils/gui_utils.h"

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "Wldap32.lib")

size_t string_write_fn(char *data, size_t size, size_t nmemb, void *writerData) {
    if (!data)
        return 0;
    static_cast<std::string *>(writerData)->append(data, size * nmemb);
    return size * nmemb;
}

void net::curl_get_async(std::string url, std::vector<std::string> extraHeader, std::function<void(int, std::string &)> callback) {
    glob::s_ThreadPool.post([u = std::move(url), h = std::move(extraHeader), c = std::move(callback)] {
        std::string response;
        int32_t code;
        curl_get(u.c_str(), response, h, &code);
        c(code, response);
    });
}

size_t file_writer(char *data, size_t size, size_t nmemb, void *pFile) {
    if (!data)
        return 0;
    return fwrite(data, 1, size * nmemb, static_cast<FILE *>(pFile));
}

int xferinfo_fn(void *clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow) {
    const auto pTask = (features::DownloadTask *)clientp;
    pTask->dlSize = dlnow;
    pTask->totalSize = dltotal;
    return 0;
}

static CURLcode request(const char *url, const std::vector<std::string> &extraHeader, int32_t *resCode,
                        curl_write_callback writer, void *output, features::DownloadTask *task = nullptr) {
    if (resCode)
        *resCode = -1;

    const auto settings = features::Downloader::GetInstance().getNetworkSettings();
    thread_local std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), curl_easy_cleanup);
    CURL *curl = handle.get();
    if (!curl) {
        LOGE("Cannot init curl");
        return CURLE_FAILED_INIT;
    }

    curl_slist *headers = nullptr;
    for (const auto &s : extraHeader) {
        auto *next = curl_slist_append(headers, s.c_str());
        if (!next) {
            curl_slist_free_all(headers);
            return CURLE_OUT_OF_MEMORY;
        }
        headers = next;
    }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, settings.userAgent.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, output);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writer);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 30000L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
    if (task) {
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, task);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xferinfo_fn);
    }

    using features::downloader::ProxyServerType;
    if (settings.proxyType != ProxyServerType::Disabled) {
        curl_easy_setopt(curl, CURLOPT_PROXY, settings.proxy.c_str());
        curl_easy_setopt(curl, CURLOPT_PROXYTYPE, settings.proxyType == ProxyServerType::Socks5 ? CURLPROXY_SOCKS5 : CURLPROXY_HTTP);
        if (!settings.proxyPassword.empty())
            curl_easy_setopt(curl, CURLOPT_PROXYUSERPWD, settings.proxyPassword.c_str());
    }

    const auto res = curl_easy_perform(curl);
    if (res == CURLE_OK && resCode) {
        long code = -1;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
        *resCode = code;
    } else if (res != CURLE_OK) {
        LOGW("Curl request error: %d", res);
        GuiHelper::ShowErrorToast(i18n::I18nManager::GetTextCStr("CurlError"), res);
    }

    // Drop request-specific pointers while retaining this thread's connection cache.
    curl_easy_reset(curl);
    curl_slist_free_all(headers);
    return res;
}

CURLcode net::curl_get(const char *url, std::string &response, const std::vector<std::string> &extraHeader, int32_t *resCode) {
    return request(url, extraHeader, resCode, string_write_fn, &response);
}

CURLcode net::curl_download(const char *url, const std::filesystem::path &path, std::vector<std::string> &extraHeader,
                            features::DownloadTask *task, int32_t *resCode) {
    std::error_code ec;
    if (path.has_parent_path())
        create_directories(path.parent_path(), ec);

    FILE *f = nullptr;
    if (ec || _wfopen_s(&f, path.c_str(), L"wb") != 0) {
        WLOGW(L"Cannot open file %s", path.c_str());
        if (resCode)
            *resCode = -1;
        return CURLE_FAILED_INIT;
    }

    const auto res = request(url, extraHeader, resCode, file_writer, f, task);
    if (fclose(f) != 0 && res == CURLE_OK) {
        WLOGW(L"Cannot finish writing file %s", path.c_str());
        if (resCode)
            *resCode = -1;
        GuiHelper::ShowErrorToast(i18n::I18nManager::GetTextCStr("CurlError"), CURLE_WRITE_ERROR);
        return CURLE_WRITE_ERROR;
    }
    return res;
}
