#include "content/openai/server/openai_server.h"
#include "content/network/http/http_message.h"

#include <cstdio>
#include "content/openai/hardware_integration.h"
#include "content/openai/text/structured_result.h"
#include <cstdlib>
#include <random>
#include <thread>
#include "content/network/http/http_sync_request.h"

#define REQUIRE(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "%d: %s failed\n", __LINE__, #expr); \
    std::_Exit(1); } } while (false)

int main() {
    using namespace Content::OpenAI;
    using namespace Server;
    using XER::Network::Http::HttpResponse;
    std::atomic<int> calls{0};
    OpenAIServer mock;
    REQUIRE(mock.AddRoute("POST", "/v1/chat/completions", [&](const auto& req, const auto&) {
        auto root = Utils::JsonUtils::Parse(req.body);
        REQUIRE(root["model"] == "local-test");
        REQUIRE(root["messages"].size() == 2);
        REQUIRE(root["messages"][0]["role"] == "system");
        REQUIRE(root["messages"][1]["content"][0]["text"] == "a\n\"b\"");
        REQUIRE(root["temperature"].asDouble() == 0.5);
        REQUIRE(root["max_completion_tokens"].asInt() == 32);
        REQUIRE(root["stop"][0] == "end");
        if (++calls == 2) return HttpResponse::Json("{}", 500);
        return HttpResponse::Json(R"({
            "id":"test","model":"local-test",
            "choices":[
                {"message":{"content":"a\n\"b\"\u2603"},"finish_reason":"length"},
                {"message":{"content":null},"finish_reason":"stop"},
                {"message":{"content":[{"text":"x"},{"text":"y"}]}}
            ],"usage":{"total_tokens":17}})");
    }));
    ServerConfig cfg;
    cfg.host = "127.0.0.1";
    REQUIRE(mock.AddRoute("GET", "/slow", [](const auto&, const auto&) {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        return HttpResponse::Json("{}");
    }));
    std::random_device random;
    bool listening = false;
    for (int i = 0; i < 10 && !listening; ++i) {
        cfg.port = 30000 + static_cast<int>(random() % 20000);
        mock.SetConfig(cfg);
        listening = mock.Start();
    }
    REQUIRE(listening);
    OpenAIServer server;
    Client::OpenAIClient::Config client;
    client.base_url = "http://127.0.0.1:" + std::to_string(cfg.port) + "/v1";
    server.SetClient(std::make_shared<Client::OpenAIClient>(client));
    ServerRequest request{};
    request.type = RequestType::kChatCompletion;
    request.request_id = "test";
    for (auto invalid : {"{", "{}", R"({"model":"m","messages":[]})",
                         R"({"model":"m","messages":[{"role":"bad","content":"x"}]})",
                         R"({"model":"m","messages":[{"role":"user","content":"x"}],"stream":true})",
                         R"({"model":"m","messages":[{"role":"user","content":"x"}],"temperature":5})"}) {
        request.body = invalid;
        auto error = server.HandleRequest(request).get();
        REQUIRE(error.status_code == 400 && !error.success);
        REQUIRE(Utils::JsonUtils::Parse(error.body)["error"].isObject());
    }
    REQUIRE(calls == 0);
    request.body = R"({"model":"local-test","messages":[{"role":"system","content":"s"},
        {"role":"user","content":[{"type":"text","text":"a\n\"b\""}]}],
        "temperature":0.5,"stop":"end","max_completion_tokens":32})";
    auto response = server.HandleRequest(request).get();
    REQUIRE(response.success && response.request_id == "test");
    auto body = Utils::JsonUtils::Parse(response.body);
    REQUIRE(body["choices"].size() == 3);
    REQUIRE(body["choices"][0]["message"]["content"] == "a\n\"b\"\xe2\x98\x83");
    REQUIRE(body["choices"][0]["finish_reason"] == "length");
    REQUIRE(body["choices"][1]["message"]["content"] == "");
    REQUIRE(body["choices"][2]["message"]["content"] == "xy");
    REQUIRE(body["usage"]["total_tokens"].asInt() == 17);
    REQUIRE(server.HandleRequest(request).get().status_code == 502);
    REQUIRE(calls == 2);
    for (auto type : {RequestType::kImageGeneration, RequestType::kTextProcessing, RequestType::kAgentProcess}) {
        request.type = type;
        request.body = "{}";
        REQUIRE(server.HandleRequest(request).get().status_code == 400);
    }
    for (auto type : {RequestType::kAudioTranscription, RequestType::kSkillExecute, RequestType::kSandboxExecute}) {
        request.type = type;
        REQUIRE(server.HandleRequest(request).get().status_code == 501);
    }
    REQUIRE(Text::ParseEntities(R"({"entities":[]})").empty());
    REQUIRE(Text::ParseEntities(R"({"entities":["XER"]})").at(0) == "XER");
    REQUIRE(Text::ParseSentiment(R"({"score":-0.75,"label":"negative"})").first == -0.75f);
    bool rejected = false;
    try { Text::ParseEntities("{}"); } catch (const std::invalid_argument&) { rejected = true; }
    REQUIRE(rejected);
    Hardware::MemoryPool pool(1);
    auto* a = pool.Allocate(123);
    auto* b = pool.Allocate(456);
    REQUIRE(a && b && pool.GetUsedMemory() == 579 && !pool.Allocate(SIZE_MAX));
    pool.Free(a);
    REQUIRE(pool.GetUsedMemory() == 456);
    pool.Free(b);
    REQUIRE(pool.GetUsedMemory() == 0);
    Hardware::GPUImageProcessor resize;
    resize.Initialize(nullptr);
    uint8_t pixels[16] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
    REQUIRE(resize.ResizeImage(pixels, 2, 2, 1, 2) && pixels[4] == 9 && pixels[7] == 12);
    REQUIRE(!resize.ResizeImage(pixels, 2, 2, 3, 2));
    namespace H = XER::Network::Http;
    const auto slow = "http://127.0.0.1:" + std::to_string(cfg.port) + "/slow";
    std::atomic<bool> cancel{true};
    REQUIRE(H::SyncRequest("GET", slow, {}, {}, 1000, "test", 500, &cancel).failure ==
            H::TransferFailure::Cancelled);
    REQUIRE(H::SyncRequest("GET", slow, {}, {}, 100, "test", 500).failure ==
            H::TransferFailure::TotalTimeout);
    mock.Stop();
    std::puts("Chat loopback passed");
}
