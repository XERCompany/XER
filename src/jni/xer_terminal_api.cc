#include "flux/terminal/terminal_manager.h"

#include "xer_jni_common.h"

namespace XER::Jni {

XER::Flux::Terminal::OutputStream TerminalStreamFromJson(const Json& in) {
    return StringAt(in, "stream") == "stderr" ? XER::Flux::Terminal::OutputStream::kStderr
                                              : XER::Flux::Terminal::OutputStream::kStdout;
}

Json InvokeTerminal(const std::string& op, const Json& in) {
    auto& terminal = XER::Flux::Terminal::TerminalManager::Instance();
    const auto stream = TerminalStreamFromJson(in);
    if (op == "write") {
        terminal.Write(stream, StringAt(in, "text"));
        return Success(true);
    }
    if (op == "writeLine") {
        terminal.WriteLine(stream, StringAt(in, "text"));
        return Success(true);
    }
    if (op == "flush") {
        terminal.Flush(stream);
        return Success(true);
    }
    if (op == "reset") {
        if (in.Has("stream")) terminal.ResetBuffer(stream);
        else terminal.ResetBuffer();
        return Success(true);
    }
    if (op == "snapshot") return Success(terminal.Snapshot(stream));
    if (op == "snapshotPlainText") return Success(terminal.SnapshotPlainText(stream));
    return Failure("unknown terminal operation: " + op);
}

}  // namespace XER::Jni
