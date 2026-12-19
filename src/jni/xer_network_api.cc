#include "content/network/http/http_sync_request.h"
#include <absl/strings/escaping.h>
#include <vector>

#include "xer_jni_common.h"

namespace XER::Jni {

Json NetResponseToJson(const XER::Network::Http::SyncResponse& response) {
    Json out = Json::MakeObject();
    out["status"] = static_cast<int64_t>(response.status);
    out["transportOk"] = response.transport_ok;
    out["error"] = response.error;
    Json headers = Json::MakeObject();
    for (const auto& [name, value] : response.headers) headers[name] = value;
    out["headers"] = headers;
    std::string encoded;
    absl::Base64Escape(response.body, &encoded);
    out["bodyBase64"] = encoded;
    return out;
}

Json InvokeNetwork(const std::string& op, const Json& in) {
    std::string method;
    std::string body;
    if (op == "request") {
        method = StringAt(in, "method", "GET");
        body = StringAt(in, "body");
        const std::string encoded_body = StringAt(in, "bodyBase64");
        if (!encoded_body.empty() && !absl::Base64Unescape(encoded_body, &body)) {
            return Failure("invalid base64 field: bodyBase64");
        }
    } else if (op == "get") {
        method = "GET";
    } else if (op == "post") {
        method = "POST";
        body = StringAt(in, "body");
    } else if (op == "head") {
        method = "HEAD";
    } else {
        return Failure("unknown network operation: " + op);
    }
    std::vector<std::string> headers;
    if (in.Has("contentType") && in["contentType"].IsString()) {
        headers.push_back("Content-Type: " + StringAt(in, "contentType"));
    }
    if (in.Has("headers") && in["headers"].IsArray()) {
        for (const auto& header : in["headers"].AsArray()) {
            if (header.IsString()) headers.push_back(header.AsString());
        }
    }
    const auto response = XER::Network::Http::SyncRequest(
        method, StringAt(in, "url"), body, headers,
        static_cast<long>(NumberAt(in, "timeoutMs", 60000)),
        StringAt(in, "userAgent", "XER-Android/1.0"));
    if (!response.transport_ok) return Failure(response.error);
    return Success(NetResponseToJson(response));
}

}  // namespace XER::Jni
