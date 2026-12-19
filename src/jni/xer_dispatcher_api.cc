#include "xer_jni_modules.h"

#include "xer_jni_common.h"

namespace XER::Jni {

std::string InvokeJson(const std::string& module, const std::string& operation, const std::string& payload) {
    Json input;
    std::string parse_error;
    if (payload.empty()) {
        input = Json::MakeObject();
    } else if (!Json::Parse(payload, &input, &parse_error)) {
        return Failure("invalid JSON payload: " + parse_error).Dump();
    }
    if (!input.IsObject()) input = EmptyJsonObject();

    Json result;
    if (module == "text") result = InvokeText(operation, input);
    else if (module == "encoding") result = InvokeEncoding(operation, input);
    else if (module == "files") result = InvokeFiles(operation, input);
    else if (module == "network") result = InvokeNetwork(operation, input);
    else if (module == "sql") result = InvokeSql(operation, input);
    else if (module == "tz") result = InvokeTz(operation, input);
    else if (module == "cache") result = InvokeCache(operation, input);
    else if (module == "buffer") result = InvokeBuffer(operation, input);
    else if (module == "terminal") result = InvokeTerminal(operation, input);
    else if (module == "compression") result = InvokeCompression(operation, input);
    else if (module == "diff") result = InvokeDiff(operation, input);
    else if (module == "passwords") result = InvokePasswords(operation, input);
    else if (module == "archive") result = InvokeArchive(operation, input);
    else if (module == "graph") result = InvokeGraph(operation, input);
    else if (module == "image") result = InvokeImage(operation, input);
    else if (module == "mve") result = InvokeMve(operation, input);
    else if (module == "audio") result = InvokeAudio(operation, input);
    else if (module == "media") result = InvokeMedia(operation, input);
    else if (module == "skia") result = InvokeSkia(operation, input);
    else if (module == "v8") result = InvokeV8(operation, input);
    else if (module == "core" && operation == "catalog") result = Success(CatalogData());
    else result = Failure("unknown module or operation: " + module + "." + operation);
    return result.Dump();
}

}  // namespace XER::Jni
