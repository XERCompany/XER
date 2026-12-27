/**
 * This file is part of XER, Network open source project.
 * Copyright (C) 2026 Yoshi A.
 */
#include "content/network/http/http_sync_request.h"
#include "helper/string_utils.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include <curl/curl.h>

#include <algorithm>
#include <cctype>

namespace XER::Network::Http {
namespace {

size_t WriteBody(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* out = static_cast<std::string*>(userdata);
    out->append(ptr, size * nmemb);
    return size * nmemb;
}

// Header lines arrive "Name: value\r\n"; informational 1xx blocks are
// skipped by curl before this callback — only the final header block and
// trailers reach us.
size_t WriteHeader(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* headers = static_cast<std::map<std::string, std::string>*>(userdata);
    std::string_view line(ptr, size * nmemb);
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
        line.remove_suffix(1);
    }
    const std::size_t colon = line.find(':');
    if (colon == std::string_view::npos) {
        return size * nmemb;  // status line / stray line
    }
    const std::string name = XER::Helper::String::ToLowerAscii(line.substr(0, colon));
    std::string value(line.substr(colon + 1));
    value = XER::Helper::String::TrimAsciiWhitespaceCopy(value);
    (*headers)[std::move(name)] = std::move(value);
    return size * nmemb;
}

}  // namespace

SyncResponse SyncRequest(const std::string& method,
                         const std::string& url,
                         const std::string& body,
                         const std::vector<std::string>& headers,
                         long timeout_ms,
                         const std::string& user_agent,
                         long connect_timeout_ms,
                         const std::atomic<bool>* cancelled) {
    SyncResponse r;

    if (cancelled && cancelled->load()) {
        r.failure = TransferFailure::Cancelled;
        r.error = "Request cancelled";
        return r;
    }
    CURL* curl = curl_easy_init();
    if (curl == nullptr) {
        r.failure = TransferFailure::Transport;
        r.error = "curl: init failed";
        return r;
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteBody);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &r.body);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, WriteHeader);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &r.headers);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, timeout_ms);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS,
                     connect_timeout_ms);
    if (cancelled) {
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, cancelled);
        const auto callback = +[](void* p, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
            return static_cast<const std::atomic<bool>*>(p)->load() ? 1 : 0;
        };
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, callback);
    }
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, user_agent.c_str());
#if defined(_WIN32) && defined(CURLSSLOPT_NATIVE_CA)
    // The bundled OpenSSL build has no usable default CA path on
    // Windows — delegate trust to the OS certificate store so HTTPS
    // works out of the box (curl >= 7.71; no-op on older libs).
    // NO_REVOKE skips the CRL fetch which otherwise fails offline /
    // behind proxies and rejects perfectly valid chains.
    curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS,
                     CURLSSLOPT_NATIVE_CA | CURLSSLOPT_NO_REVOKE);
#endif
    if (method == "HEAD") {
        curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
    }

    if (!body.empty() || method == "POST" || method == "PUT" ||
        method == "PATCH") {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE,
                         static_cast<long>(body.size()));
    }

    curl_slist* hdrs = nullptr;
    for (const auto& h : headers) {
        hdrs = curl_slist_append(hdrs, h.c_str());
    }
    if (hdrs != nullptr) {
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    }

    const CURLcode rc = curl_easy_perform(curl);
    if (rc == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &r.status);
        r.transport_ok = true;
    } else {
        r.failure = TransferFailure::Transport;
        if (rc == CURLE_ABORTED_BY_CALLBACK) r.failure = TransferFailure::Cancelled;
        if (rc == CURLE_OPERATION_TIMEDOUT) {
            curl_off_t connected = 0;
            curl_easy_getinfo(curl, CURLINFO_CONNECT_TIME_T, &connected);
            r.failure = !connected && connect_timeout_ms > 0 &&
                        (timeout_ms == 0 || connect_timeout_ms < timeout_ms)
                ? TransferFailure::ConnectTimeout : TransferFailure::TotalTimeout;
        }
        r.error = curl_easy_strerror(rc);
    }

    if (hdrs != nullptr) curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);
    return r;
}

}  // namespace XER::Network::Http
