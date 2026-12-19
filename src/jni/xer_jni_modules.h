#pragma once

#include "xer_jni_common.h"

namespace XER::Jni {

Json InvokeText(const std::string& op, const Json& in);
Json InvokeEncoding(const std::string& op, const Json& in);
Json InvokeFiles(const std::string& op, const Json& in);
Json InvokeNetwork(const std::string& op, const Json& in);
Json InvokeSql(const std::string& op, const Json& in);
Json InvokeTz(const std::string& op, const Json& in);
Json InvokeCache(const std::string& op, const Json& in);
Json InvokeBuffer(const std::string& op, const Json& in);
Json InvokeTerminal(const std::string& op, const Json& in);
Json InvokeCompression(const std::string& op, const Json& in);
Json InvokeDiff(const std::string& op, const Json& in);
Json InvokePasswords(const std::string& op, const Json& in);
Json InvokeArchive(const std::string& op, const Json& in);
Json InvokeGraph(const std::string& op, const Json& in);
Json InvokeImage(const std::string& op, const Json& in);
Json InvokeMve(const std::string& op, const Json& in);
Json InvokeAudio(const std::string& op, const Json& in);
Json InvokeAudioFxCustom(const std::string& op, const Json& in);
Json InvokeAudioSynth(const std::string& op, const Json& in);
Json InvokeAudioMidi(const std::string& op, const Json& in);
Json InvokeMedia(const std::string& op, const Json& in);
Json InvokeSkia(const std::string& op, const Json& in);
Json InvokeV8(const std::string& op, const Json& in);

Json CatalogData();
std::string CatalogJson();
std::string InvokeJson(const std::string& module, const std::string& operation, const std::string& payload);

}  // namespace XER::Jni
