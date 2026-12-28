#pragma once
#include <algorithm>
#include <cmath>
#include <json/json.h>
#include "timeline_model.h"

namespace XER::VideoEditor {
inline Json::Value SpatialJson(const SpatialPlacement& s) {
    auto encode = [](SpatialPoint p) {
        Json::Value v(Json::objectValue);
        v["x"] = p.x;
        v["y"] = p.y;
        v["z"] = p.z;
        return v;
    };
    auto result = encode(s.position);
    result["enabled"] = s.enabled;
    result["keys"] = Json::Value(Json::arrayValue);
    for (auto& k : s.keys) {
        auto v = encode(k.position);
        v["time"] = k.time;
        result["keys"].append(v);
    }
    return result;
}

inline bool ReadSpatial(const Json::Value& v, SpatialPlacement& out) {
    auto decode = [](const Json::Value& a, SpatialPoint& p) {
        if (!a.isObject()) return false;
        for (const char* axis : {"x", "y", "z"}) {
            if (!a[axis].isNumeric() || !std::isfinite(a[axis].asDouble()) ||
                std::abs(a[axis].asDouble()) > 50)
                return false;
        }
        p = {a["x"].asDouble(), a["y"].asDouble(), a["z"].asDouble()};
        return true;
    };
    SpatialPlacement tmp;
    if (!decode(v, tmp.position) || !v["enabled"].isBool()) return false;
    tmp.enabled = v["enabled"].asBool();
    const auto& keys = v["keys"];
    if (!keys.isNull() && (!keys.isArray() || keys.size() > 1024)) return false;
    for (const auto& k : keys) {
        SpatialKey key;
        if (!decode(k, key.position) || !k["time"].isNumeric()) return false;
        key.time = k["time"].asDouble();
        if (!std::isfinite(key.time) || key.time < 0 ||
            (!tmp.keys.empty() && key.time <= tmp.keys.back().time))
            return false;
        tmp.keys.push_back(key);
    }
    out = std::move(tmp);
    return true;
}

inline SpatialPoint PositionAt(const SpatialPlacement& s, double t) {
    if (s.keys.empty()) return s.position;
    auto b = std::lower_bound(s.keys.begin(), s.keys.end(), t,
                              [](const SpatialKey& k, double v) { return k.time < v; });
    if (b == s.keys.end()) return s.keys.back().position;
    if (b == s.keys.begin()) return b->position;
    const auto& a = *(b - 1);
    double f = (t - a.time) / (b->time - a.time);
    return {std::lerp(a.position.x, b->position.x, f),
            std::lerp(a.position.y, b->position.y, f),
            std::lerp(a.position.z, b->position.z, f)};
}
}  // namespace XER::VideoEditor
