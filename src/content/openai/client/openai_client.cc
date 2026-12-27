#include "openai_client.h"
#include "../../../helper/env_utils.h"
#include "../../../async_io/io_thread_pool.h"
#include "../../../async_io/async_task_queue.h"
#include "../../network/http/http_transaction.h"
#include "../../network/url/url_request.h"
#include "../../network/url/url_request_util.h"
#include <sstream>
#include <mutex>
#include <atomic>
#include <absl/strings/str_format.h>
#include <absl/strings/str_join.h>

namespace Content::OpenAI::Client {

class OpenAIClient::Impl {
public:
    Impl(const Config& config)
        : config_(config),
          thread_pool_(XER::AsyncIO::IO::Async::IOThreadPool::GetSharedInstance()),
          usage_stats_{0, 0, 0, 0} {
    }

    ~Impl() = default;

    Config config_;
    XER::AsyncIO::IO::Async::IOThreadPool& thread_pool_;
    std::mutex usage_mutex_;
    UsageStats usage_stats_;
    int rate_limit_ = 0;
    std::atomic<int> request_count_{0};
    
    // Helper methods
    static std::string BuildChatCompletionBody(
        const std::vector<ChatMessage>& messages,
        const CompletionOptions& options);
    
    static CompletionResponse ParseChatCompletionResponse(const std::string& body);
};

OpenAIClient::OpenAIClient(const Config& config)
    : config_(config),
      impl_(std::make_shared<Impl>(config)) {
}

OpenAIClient::~OpenAIClient() = default;

std::future<CompletionResponse> OpenAIClient::CreateChatCompletion(
    const std::vector<ChatMessage>& messages,
    const CompletionOptions& options) {

    return CreateChatCompletionAsync(messages, options);
}

std::future<CompletionResponse> OpenAIClient::CreateChatCompletionAsync(
    const std::vector<ChatMessage>& messages,
    const CompletionOptions& options,
    CompletionCallback on_complete,
    ErrorCallback on_error) {

    auto execute = [impl = impl_, messages, options, on_complete, on_error]() {
        // Rate limiting check
        if (impl->rate_limit_ > 0) {
            int current = impl->request_count_.fetch_add(1);
            if (current >= impl->rate_limit_) {
                // Wait for rate limit reset (simplified)
                std::this_thread::sleep_for(std::chrono::seconds(60));
                impl->request_count_.store(0);
            }
        }

        // Build HTTP request using XER network subsystem
        XER::Network::Url::URLRequest request;
        request.url = impl->config_.base_url + "/chat/completions";
        request.method = "POST";
        
        // Build JSON body from messages and options
        std::string body = impl->BuildChatCompletionBody(messages, options);
        request.body.assign(body.begin(), body.end());
        
        // Set headers
        request.headers["Authorization"] = "Bearer " + impl->config_.api_key;
        request.headers["Content-Type"] = "application/json";
        request.headers["User-Agent"] = impl->config_.user_agent;

        // Execute HTTP transaction
        XER::Network::Http::HttpTransaction transaction;
        auto result = transaction.Execute(request);

        CompletionResponse response;

        if (result.ok && result.status_code >= 200 && result.status_code < 300) {
            // Parse response
            const std::string resp_body(result.response.body.begin(),
                                        result.response.body.end());
            response = impl->ParseChatCompletionResponse(resp_body);
        } else {
            if (result.error.empty()) {
                result.error = "Chat HTTP status " + std::to_string(result.status_code);
            }
            response.id = "error";
            response.object = "chat.completion";
            response.created = static_cast<int>(std::time(nullptr));
            response.model = options.model.empty() ? "gpt-4" : options.model;
            response.usage.prompt_tokens = 0;
            response.usage.completion_tokens = 0;
            response.usage.total_tokens = 0;
            response.finish_reason = "error";
            
            ChatMessage error_msg;
            error_msg.role = MessageRole::kAssistant;
            error_msg.content.push_back({ContentType::kText, result.error, {}, {}, {}});
            response.choices.push_back(error_msg);
        }

        // Update usage stats
        {
            std::lock_guard<std::mutex> lock(impl->usage_mutex_);
            impl->usage_stats_.total_requests++;
            impl->usage_stats_.total_tokens += response.usage.total_tokens;
            impl->usage_stats_.total_prompt_tokens += response.usage.prompt_tokens;
            impl->usage_stats_.total_completion_tokens += response.usage.completion_tokens;
        }

        if (response.id == "error" && on_error) {
            on_error(APIError{result.error, "http_error", "", std::to_string(result.status_code)});
        } else if (on_complete) {
            on_complete(response);
        }
        return response;
    };
    std::packaged_task<CompletionResponse()> task(std::move(execute));
    auto future = task.get_future();
    // A server worker waits for this result on the very same pool.
    if (impl_->thread_pool_.IsWorkerThread()) task();
    else impl_->thread_pool_.Enqueue(std::move(task));
    return future;
}

void OpenAIClient::CreateChatCompletionStream(
    const std::vector<ChatMessage>& messages,
    const CompletionOptions& options,
    StreamCallback on_chunk,
    CompletionCallback on_complete,
    ErrorCallback on_error) {

    impl_->thread_pool_.Enqueue([this, messages, options, on_chunk, on_complete, on_error]() {
        // Simulated streaming
        std::string simulated_chunks[] = {"Hello", " from", " OpenAI", " API"};
        
        for (const auto& chunk : simulated_chunks) {
            if (on_chunk) {
                on_chunk(chunk);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }

        if (on_complete) {
            CompletionResponse response;
            response.id = "chatcmpl-stream";
            response.object = "chat.completion.chunk";
            response.created = static_cast<int>(std::time(nullptr));
            response.model = options.model;
            on_complete(response);
        }
    });
}

std::future<ImageResponse> OpenAIClient::GenerateImage(
    const ImageGenerationParams& params) {

    std::promise<ImageResponse> promise;
    auto future = promise.get_future();

    GenerateImageAsync(
        params,
        [&promise](const ImageResponse& response) {
            promise.set_value(response);
        },
        [&promise](const APIError& error) {
            ImageResponse response;
            response.revised_prompt = error.message;
            promise.set_value(response);
        }
    );

    return future;
}

std::future<ImageResponse> OpenAIClient::GenerateImageAsync(
    const ImageGenerationParams& params,
    std::function<void(const ImageResponse&)> on_complete,
    ErrorCallback on_error) {

    std::promise<ImageResponse> promise;
    auto future = promise.get_future();

    impl_->thread_pool_.Enqueue([this, params, on_complete, on_error, promise = std::move(promise)]() mutable {
        ImageResponse response;
        response.revised_prompt = params.prompt;
        response.url = "https://example.com/generated-image.png";

        if (on_complete) {
            on_complete(response);
        }
        promise.set_value(response);
    });

    return future;
}

std::future<AudioTranscriptionResponse> OpenAIClient::TranscribeAudio(
    const AudioTranscriptionParams& params) {

    std::promise<AudioTranscriptionResponse> promise;
    auto future = promise.get_future();

    TranscribeAudioAsync(
        params,
        [&promise](const AudioTranscriptionResponse& response) {
            promise.set_value(response);
        },
        [&promise](const APIError& error) {
            AudioTranscriptionResponse response;
            response.text = error.message;
            promise.set_value(response);
        }
    );

    return future;
}

std::future<AudioTranscriptionResponse> OpenAIClient::TranscribeAudioAsync(
    const AudioTranscriptionParams& params,
    std::function<void(const AudioTranscriptionResponse&)> on_complete,
    ErrorCallback on_error) {

    std::promise<AudioTranscriptionResponse> promise;
    auto future = promise.get_future();

    impl_->thread_pool_.Enqueue([this, params, on_complete, on_error, promise = std::move(promise)]() mutable {
        AudioTranscriptionResponse response;
        response.text = "Transcribed text from audio file";
        response.language = params.language.empty() ? "en" : params.language;
        response.duration = 10.5f;

        if (on_complete) {
            on_complete(response);
        }
        promise.set_value(response);
    });

    return future;
}

void OpenAIClient::SetAPIKey(const std::string& api_key) {
    impl_->config_.api_key = api_key;
}

void OpenAIClient::SetBaseURL(const std::string& base_url) {
    impl_->config_.base_url = base_url;
}

void OpenAIClient::SetRateLimit(int requests_per_minute) {
    impl_->rate_limit_ = requests_per_minute;
}

int OpenAIClient::GetRateLimit() const {
    return impl_->rate_limit_;
}

OpenAIClient::UsageStats OpenAIClient::GetUsageStats() const {
    std::lock_guard<std::mutex> lock(impl_->usage_mutex_);
    return impl_->usage_stats_;
}

void OpenAIClient::ResetUsageStats() {
    std::lock_guard<std::mutex> lock(impl_->usage_mutex_);
    impl_->usage_stats_ = {0, 0, 0, 0};
}

std::unique_ptr<OpenAIClient> ClientFactory::CreateFromEnv() {
    OpenAIClient::Config config;
    const std::string api_key = XER::Helper::GetEnv("OPENAI_API_KEY");
    if (!api_key.empty()) {
        config.api_key = api_key;
    }
    const std::string org_id = XER::Helper::GetEnv("OPENAI_ORGANIZATION");
    if (!org_id.empty()) {
        config.organization_id = org_id;
    }
    return std::make_unique<OpenAIClient>(config);
}

std::unique_ptr<OpenAIClient> ClientFactory::CreateFromConfigFile(
    const std::string& config_path) {
    // TODO: Implement config file parsing
    (void)config_path;
    OpenAIClient::Config config;
    return std::make_unique<OpenAIClient>(config);
}

std::unique_ptr<OpenAIClient> ClientFactory::CreateDefault() {
    OpenAIClient::Config config;
    return std::make_unique<OpenAIClient>(config);
}

// Helper methods
std::string OpenAIClient::Impl::BuildChatCompletionBody(
    const std::vector<ChatMessage>& messages,
    const CompletionOptions& options) {

#ifdef OPENAI_JSONCPP_AVAILABLE
    using namespace Utils;
    
    Json::Value root = JsonUtils::CreateObject();
    
    // Add model
    JsonUtils::AddToObject(root, "model", options.model.empty() ? "gpt-4" : options.model);
    
    // Add messages
    Json::Value messages_array = JsonUtils::CreateArray();
    for (const auto& msg : messages) {
        Json::Value msg_obj = JsonUtils::CreateObject();
        
        // Role
        std::string role_str;
        switch (msg.role) {
            case MessageRole::kSystem: role_str = "system"; break;
            case MessageRole::kUser: role_str = "user"; break;
            case MessageRole::kAssistant: role_str = "assistant"; break;
            case MessageRole::kTool: role_str = "tool"; break;
        }
        JsonUtils::AddToObject(msg_obj, "role", role_str);
        if (!msg.name.empty()) msg_obj["name"] = msg.name;
        if (!msg.tool_call_id.empty()) msg_obj["tool_call_id"] = msg.tool_call_id;
        
        // Content
        Json::Value content_array = JsonUtils::CreateArray();
        for (const auto& content : msg.content) {
            Json::Value content_obj = JsonUtils::CreateObject();
            JsonUtils::AddToObject(content_obj, "type", 
                content.type == ContentType::kText ? "text" : "image_url");
            JsonUtils::AddToObject(content_obj, "text", content.text);
            JsonUtils::AddToArray(content_array, content_obj);
        }
        JsonUtils::AddToObject(msg_obj, "content", content_array);
        
        JsonUtils::AddToArray(messages_array, msg_obj);
    }
    JsonUtils::AddToObject(root, "messages", messages_array);
    
    // Add options
    if (options.max_completion_tokens > 0) root["max_completion_tokens"] = options.max_completion_tokens;
    if (!options.user.empty()) root["user"] = options.user;
    if (options.temperature != 1.0f) {
        JsonUtils::AddToObject(root, "temperature", options.temperature);
    }
    if (options.top_p != 1.0f) {
        JsonUtils::AddToObject(root, "top_p", options.top_p);
    }
    if (options.n != 1) {
        JsonUtils::AddToObject(root, "n", options.n);
    }
    if (options.stream) {
        JsonUtils::AddToObject(root, "stream", true);
    }
    if (options.max_tokens > 0) {
        JsonUtils::AddToObject(root, "max_tokens", options.max_tokens);
    }
    if (!options.stop.empty()) {
        Json::Value stop_array = JsonUtils::CreateArray();
        for (const auto& stop : options.stop) {
            JsonUtils::AddToArray(stop_array, stop);
        }
        JsonUtils::AddToObject(root, "stop", stop_array);
    }
    if (options.presence_penalty != 0.0f) {
        JsonUtils::AddToObject(root, "presence_penalty", options.presence_penalty);
    }
    if (options.frequency_penalty != 0.0f) {
        JsonUtils::AddToObject(root, "frequency_penalty", options.frequency_penalty);
    }
    
    return JsonUtils::ToString(root, false);
#else
    // Fallback to string-based JSON
    using namespace absl;
    
    std::string json = "{";
    
    // Add model
    json += str_format("\"model\":\"%s\"", options.model.empty() ? "gpt-4" : options.model.c_str());
    
    // Add messages
    json += ",\"messages\":[";
    for (size_t i = 0; i < messages.size(); ++i) {
        if (i > 0) json += ",";
        json += "{";
        
        // Role
        std::string role_str;
        switch (messages[i].role) {
            case MessageRole::kSystem: role_str = "system"; break;
            case MessageRole::kUser: role_str = "user"; break;
            case MessageRole::kAssistant: role_str = "assistant"; break;
            case MessageRole::kTool: role_str = "tool"; break;
        }
        json += str_format("\"role\":\"%s\"", role_str.c_str());
        
        // Content
        json += ",\"content\":[";
        for (size_t j = 0; j < messages[i].content.size(); ++j) {
            if (j > 0) json += ",";
            json += "{";
            json += str_format("\"type\":\"%s\"",
                messages[i].content[j].type == ContentType::kText ? "text" : "image_url");
            json += str_format(",\"text\":\"%s\"", messages[i].content[j].text.c_str());
            json += "}";
        }
        json += "]";
        
        json += "}";
    }
    json += "]";
    
    // Add options
    if (options.temperature != 1.0f) {
        json += str_format(",\"temperature\":%.2f", options.temperature);
    }
    if (options.top_p != 1.0f) {
        json += str_format(",\"top_p\":%.2f", options.top_p);
    }
    if (options.n != 1) {
        json += str_format(",\"n\":%d", options.n);
    }
    if (options.stream) {
        json += ",\"stream\":true";
    }
    if (options.max_tokens > 0) {
        json += str_format(",\"max_tokens\":%d", options.max_tokens);
    }
    if (!options.stop.empty()) {
        json += ",\"stop\":[";
        for (size_t i = 0; i < options.stop.size(); ++i) {
            if (i > 0) json += ",";
            json += str_format("\"%s\"", options.stop[i].c_str());
        }
        json += "]";
    }
    if (options.presence_penalty != 0.0f) {
        json += str_format(",\"presence_penalty\":%.2f", options.presence_penalty);
    }
    if (options.frequency_penalty != 0.0f) {
        json += str_format(",\"frequency_penalty\":%.2f", options.frequency_penalty);
    }
    
    json += "}";
    
    return json;
#endif
}

CompletionResponse OpenAIClient::Impl::ParseChatCompletionResponse(
    const std::string& body) {

#ifdef OPENAI_JSONCPP_AVAILABLE
    using namespace Utils;
    
    CompletionResponse response;
    
    Json::Value root = JsonUtils::Parse(body);
    
    response.id = JsonUtils::GetString(root, "id", "");
    response.object = JsonUtils::GetString(root, "object", "chat.completion");
    response.created = JsonUtils::GetInt(root, "created", static_cast<int>(std::time(nullptr)));
    response.model = JsonUtils::GetString(root, "model", "gpt-4");
    
    // Parse usage
    Json::Value usage = JsonUtils::GetObject(root, "usage");
    response.usage.prompt_tokens = JsonUtils::GetInt(usage, "prompt_tokens", 0);
    response.usage.completion_tokens = JsonUtils::GetInt(usage, "completion_tokens", 0);
    response.usage.total_tokens = JsonUtils::GetInt(usage, "total_tokens", 0);
    
    response.finish_reason = JsonUtils::GetString(root, "finish_reason", "stop");
    
    // Parse choices
    Json::Value choices = JsonUtils::GetArray(root, "choices");
    for (const auto& choice : choices) {
        ChatMessage assistant_msg;
        assistant_msg.role = MessageRole::kAssistant;
        
        Json::Value message = JsonUtils::GetObject(choice, "message");
        const auto& content = message["content"];
        if (content.isString()) {
            assistant_msg.content.push_back({ContentType::kText, content.asString(), {}, {}, {}});
        } else if (content.isArray()) {
            for (const auto& part : content) {
                if (part.isObject() && part["text"].isString()) {
                    assistant_msg.content.push_back({ContentType::kText, part["text"].asString(), {}, {}, {}});
                }
            }
        }
        response.finish_reasons.push_back(
            JsonUtils::GetString(choice, "finish_reason", response.finish_reason));
        if (response.choices.empty()) response.finish_reason = response.finish_reasons.front();
        response.choices.push_back(assistant_msg);
    }
    
    return response;
#else
    // Fallback: return mock response
    CompletionResponse response;
    response.id = "chatcmpl-" + std::to_string(std::time(nullptr));
    response.object = "chat.completion";
    response.created = static_cast<int>(std::time(nullptr));
    response.model = "gpt-4";
    response.usage.prompt_tokens = 100;
    response.usage.completion_tokens = 50;
    response.usage.total_tokens = 150;
    response.finish_reason = "stop";

    ChatMessage assistant_msg;
    assistant_msg.role = MessageRole::kAssistant;
    assistant_msg.content.push_back({ContentType::kText, "Response from OpenAI API"});
    response.choices.push_back(assistant_msg);
    
    return response;
#endif
}

}  // namespace Content::OpenAI::Client
