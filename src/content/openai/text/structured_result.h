#pragma once
#include <json/json.h>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Content::OpenAI::Text {
inline Json::Value ReadObject(const std::string& body) {
    Json::CharReaderBuilder builder;
    Json::CharReaderBuilder::strictMode(&builder.settings_);
    std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
    Json::Value root;
    std::string errors;
    if (!reader->parse(body.data(), body.data() + body.size(), &root, &errors) || !root.isObject())
        throw std::invalid_argument("Expected a JSON object");
    return root;
}

inline std::vector<std::string> ParseEntities(const std::string& body) {
    const auto root = ReadObject(body);
    if (!root["entities"].isArray()) throw std::invalid_argument("Missing entities array");
    std::vector<std::string> entities;
    for (const auto& entity : root["entities"]) {
        if (!entity.isString() || entity.asString().empty())
            throw std::invalid_argument("Invalid entity");
        entities.push_back(entity.asString());
    }
    return entities;
}

inline std::pair<float, std::string> ParseSentiment(const std::string& body) {
    const auto root = ReadObject(body);
    if (!root["score"].isNumeric() || !root["label"].isString())
        throw std::invalid_argument("Expected sentiment score and label");
    const auto score = root["score"].asDouble();
    auto label = root["label"].asString();
    if (!std::isfinite(score) || score < -1 || score > 1 ||
        (label != "positive" && label != "negative" && label != "neutral"))
        throw std::invalid_argument("Invalid sentiment");
    return {static_cast<float>(score), label};
}
}  // namespace Content::OpenAI::Text
