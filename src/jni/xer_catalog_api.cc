#include "config.h"
#include "node_graph/node_graph_registry.h"
#include <initializer_list>

#include "xer_jni_common.h"

namespace XER::Jni {

void AddModule(Json* modules, const std::string& name, const std::string& status,
               std::initializer_list<const char*> operations) {
    Json module = Json::MakeObject();
    module["name"] = name;
    module["status"] = status;
    Json ops = Json::MakeArray();
    for (const char* op : operations) ops.Push(op);
    module["operations"] = ops;
    modules->Push(std::move(module));
}

Json CatalogData() {
    Json root = Json::MakeObject();
    root["api"] = "xer.native.extended";
    root["version"] = 1;
    root["implementation"] = "XER src JNI bridge";
    root["xerVersion"] = XER_VERSION_STRING;
    root["xerVersionCode"] = XER_VERSION_CODE;
    root["buildTag"] = XER_BUILD_TAG;
    root["buildCommit"] = XER_BUILD_COMMIT;
    Json dependencies = Json::MakeObject();
    dependencies["absl"] = true;
    dependencies["range-v3"] = true;
    dependencies["icu"] = true;
    dependencies["ffmpeg"] = true;
    dependencies["skia"] = true;
    dependencies["cuda"] = false;
    dependencies["v8"] = true;
    root["dependencies"] = dependencies;

    Json modules = Json::MakeArray();
    AddModule(&modules, "core", "available", {"catalog", "invoke"});
    AddModule(&modules, "text", "available", {"normalize", "trim", "lower", "upper", "canonicalToken", "default", "keyValueLine", "isBlank", "equalsIgnoreCase", "startsWith", "endsWith", "split", "splitLines", "join", "replaceAll"});
    AddModule(&modules, "encoding", "available", {"hexEncode", "hexDecode", "hexDump", "base64Encode", "base64Decode"});
    AddModule(&modules, "files", "available", {"exists", "isFile", "isDirectory", "size", "readText", "writeText", "appendText", "readBase64", "writeBase64", "delete", "mkdirs", "list", "copy", "rename"});
    AddModule(&modules, "network", "available", {"request", "get", "post", "head"});
    AddModule(&modules, "sql", "available", {"execute", "query"});
    AddModule(&modules, "tz", "available", {"packDir", "write", "verify", "list", "readEntry"});
    AddModule(&modules, "cache", "available", {"root", "path", "exists", "remove", "writeText", "readText", "writeBase64", "readBase64"});
    AddModule(&modules, "buffer", "available", {"hexEncode", "concat", "slice", "indexOf", "lastIndexOf", "compare", "equals", "swap16", "swap32", "swap64", "utf8"});
    AddModule(&modules, "terminal", "available", {"write", "writeLine", "flush", "reset", "snapshot", "snapshotPlainText"});
    AddModule(&modules, "compression", "available", {"compressText", "decompressText"});
    AddModule(&modules, "diff", "available", {"text"});
    AddModule(&modules, "passwords", "available", {"generate", "strength", "presets"});
    AddModule(&modules, "archive", "available", {"create", "probe", "list", "extract", "readEntry", "addFiles", "removeEntries"});
    AddModule(&modules, "graph", "available", {"catalog", "validate", "serialize", "run"});
    AddModule(&modules, "audio", "available", {"probe", "convert", "applyFx", "supportedEffects", "spatialRender", "voiceTransform", "playerLoad", "playerStart", "playerStop", "playerPause", "playerResume", "playerSeek", "playerIsPlaying", "playerIsLoaded", "playerPosition", "playerDuration", "playerDescribe", "playerSetVolume", "playerSetLooping", "playerSetEffectEnabled", "playerSetEffectParameter", "customPresets", "customAlgorithms", "renderCustomPreset", "validateCustomPackage", "renderCustomPackage", "synthEngines", "synthRender", "midiParse", "midiRender"});
    AddModule(&modules, "media", "available", {"summary", "configuration", "license", "inputFormats", "outputFormats", "bitstreamFilters", "protocols", "codecs", "filters", "probe", "readPackets", "decodeVideo", "decodeAudio", "remux", "transcode", "filterGraph", "extractStream", "imageToJpeg"});
    AddModule(&modules, "image", "available", {"probe", "convert", "resize", "resizeNearest", "fit", "crop", "rotate90", "rotate180", "rotate270", "flipHorizontal", "flipVertical", "straighten"});
    AddModule(&modules, "mve", "available", {"available", "capabilities", "qrEncode", "qrDecode", "scanPhoto", "scanGray", "qrDecodeGrid", "analyzePhoto", "analyzeGray", "scanDocument"});
    AddModule(&modules, "skia", "available", {"summary", "version", "available", "capabilities", "parseColor", "colorToHex", "decodeFile", "encodePngFile", "encodeJpegFile", "scale", "crop", "flipHorizontal", "flipVertical", "rotate", "composite", "adjustBrightnessContrast", "adjustHsl", "adjustExposure"});
    AddModule(&modules, "ui", "unavailable-android", {"capabilityProbe"});
    AddModule(&modules, "v8", "available", {"available", "initialize", "eval", "loadScript", "listEffects", "effectMeta", "renderEffect"});
    root["modules"] = modules;
    root["nodeGraph"] = XER::NodeGraph::NodeTypeRegistry::Shared().ToJson();
    return root;
}

std::string CatalogJson() {
    return CatalogData().Dump();
}

}  // namespace XER::Jni
