// Single entry point for the VideoEditor headless-core suites. Each
// suite .cc exposes XER_VideoEditor_Run<Suite>Tests(); the shared
// XER_VE_CHECK macro counts failures in
// XER::VideoEditor::Test::g_failures (video_editor_test_util.h).
#include <cstdio>
#include <string_view>

#include "video_editor_test_util.h"

int XER_VideoEditor_RunModelTests();
int XER_VideoEditor_RunHistoryTests();
int XER_VideoEditor_RunStoreTests();
int XER_VideoEditor_RunCatalogTests();
int XER_VideoEditor_RunPosterTests();
int XER_VideoEditor_RunDecoderTests();
int XER_VideoEditor_RunCompositorTests();
int XER_VideoEditor_RunCompositor2Tests();
int XER_VideoEditor_RunMixerTests();
int XER_VideoEditor_RunExportTests();
int XER_VideoEditor_RunExportPresetTests();
int XER_VideoEditor_RunVst3Tests();
int XER_VideoEditor_RunLabTests();
int XER_VideoEditor_RunLab2Tests();
int XER_VideoEditor_RunPlaybackTests();
int XER_VideoEditor_RunOpsTests();
int XER_VideoEditor_RunGeneratedExportTests();
int XER_VideoEditor_RunModel2Tests();
int XER_VideoEditor_RunTimecodeTests();
int XER_VideoEditor_RunAudioEditTests();
int XER_VideoEditor_RunAutosaveTests();
int XER_VideoEditor_RunMediaPrepTests();
int XER_VideoEditor_RunSourceEditTests();
int XER_VideoEditor_RunPluginHostTests();
int XER_VideoEditor_RunAppRuntimeTests();
int XER_VideoEditor_RunNetClientTests();
int XER_VideoEditor_RunScriptHostTests();
int XER_VideoEditor_RunExtHostTests();

// Runs one suite by lowercase name (e.g. "export", "model"). Returns
// false when the name is unknown. Exists so CI/stress harnesses can
// isolate or repeat a single suite without paying for the full run —
// the mux export instability is nondeterministic and needs repetition.
static bool XER_VideoEditor_RunSuiteByName(std::string_view suite) {
    if (suite == "model") { XER_VideoEditor_RunModelTests(); return true; }
    if (suite == "history") { XER_VideoEditor_RunHistoryTests(); return true; }
    if (suite == "store") { XER_VideoEditor_RunStoreTests(); return true; }
    if (suite == "catalog") { XER_VideoEditor_RunCatalogTests(); return true; }
    if (suite == "poster") { XER_VideoEditor_RunPosterTests(); return true; }
    if (suite == "decoder") { XER_VideoEditor_RunDecoderTests(); return true; }
    if (suite == "compositor") { XER_VideoEditor_RunCompositorTests(); return true; }
    if (suite == "compositor2") { XER_VideoEditor_RunCompositor2Tests(); return true; }
    if (suite == "mixer") { XER_VideoEditor_RunMixerTests(); return true; }
    if (suite == "export") { XER_VideoEditor_RunExportTests(); return true; }
    if (suite == "exportpreset") { XER_VideoEditor_RunExportPresetTests(); return true; }
    if (suite == "vst3") { XER_VideoEditor_RunVst3Tests(); return true; }
    if (suite == "lab") { XER_VideoEditor_RunLabTests(); return true; }
    if (suite == "lab2") { XER_VideoEditor_RunLab2Tests(); return true; }
    if (suite == "playback") { XER_VideoEditor_RunPlaybackTests(); return true; }
    if (suite == "ops") { XER_VideoEditor_RunOpsTests(); return true; }
    if (suite == "generatedexport") { XER_VideoEditor_RunGeneratedExportTests(); return true; }
    if (suite == "model2") { XER_VideoEditor_RunModel2Tests(); return true; }
    if (suite == "timecode") { XER_VideoEditor_RunTimecodeTests(); return true; }
    if (suite == "audio_edit") { XER_VideoEditor_RunAudioEditTests(); return true; }
    if (suite == "autosave") { XER_VideoEditor_RunAutosaveTests(); return true; }
    if (suite == "mediaprep") { XER_VideoEditor_RunMediaPrepTests(); return true; }
    if (suite == "sourceedit") { XER_VideoEditor_RunSourceEditTests(); return true; }
    if (suite == "pluginhost") { XER_VideoEditor_RunPluginHostTests(); return true; }
    if (suite == "appruntime") { XER_VideoEditor_RunAppRuntimeTests(); return true; }
    if (suite == "scripthost") { XER_VideoEditor_RunScriptHostTests(); return true; }
    if (suite == "exthost") { XER_VideoEditor_RunExtHostTests(); return true; }
    if (suite == "netclient") { XER_VideoEditor_RunNetClientTests(); return true; }
    return false;
}

int main(int argc, char** argv) {
    // The CRT fully buffers stderr when it is redirected to a file (as the
    // CI test step does). Everything the suites print then lives in the
    // userspace buffer and dies with the process when the mux teardown
    // crashes — the capture files stay empty and the failure point is
    // invisible. Forcing both streams unbuffered trades a little I/O for
    // output that survives any crash.
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    // Keep a short feedback loop for asset/runtime regressions without
    // running the codec and real-time playback suites on every edit.
    if (argc == 3 && std::string_view(argv[1]) == "--suite" &&
        std::string_view(argv[2]) == "runtime") {
        XER_VideoEditor_RunAppRuntimeTests();
        const int failures = XER::VideoEditor::Test::Failures();
        std::printf("app_runtime_tests: %d failure(s)\n", failures);
        return failures > 255 ? 255 : failures;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--suite" &&
        std::string_view(argv[2]) == "net") {
        XER_VideoEditor_RunNetClientTests();
        const int failures = XER::VideoEditor::Test::Failures();
        std::printf("net_client_tests: %d failure(s)\n", failures);
        return failures > 255 ? 255 : failures;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--suite" &&
        std::string_view(argv[2]) == "mediaprep") {
        XER_VideoEditor_RunMediaPrepTests();
        const int failures = XER::VideoEditor::Test::Failures();
        std::printf("media_prep_tests: %d failure(s)\n", failures);
        return failures > 255 ? 255 : failures;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--suite") {
        const std::string_view name(argv[2]);
        if (!XER_VideoEditor_RunSuiteByName(name)) {
            std::fprintf(stderr, "unknown suite: %.*s\n",
                         static_cast<int>(name.size()), name.data());
            return 2;
        }
        const int failures = XER::VideoEditor::Test::Failures();
        std::printf("suite %.*s: %d failure(s)\n",
                    static_cast<int>(name.size()), name.data(), failures);
        return failures > 255 ? 255 : failures;
    }
    if (argc != 1) {
        std::fprintf(stderr,
                     "Usage: XER_VideoEditor_Tests"
                     " [--suite runtime|net|mediaprep|<name>]\n");
        return 2;
    }
    std::fprintf(stderr, "suite: Model\n");
    XER_VideoEditor_RunModelTests();
    std::fprintf(stderr, "suite: History\n");
    XER_VideoEditor_RunHistoryTests();
    std::fprintf(stderr, "suite: Store\n");
    XER_VideoEditor_RunStoreTests();
    std::fprintf(stderr, "suite: Catalog\n");
    XER_VideoEditor_RunCatalogTests();
    std::fprintf(stderr, "suite: Poster\n");
    XER_VideoEditor_RunPosterTests();
    std::fprintf(stderr, "suite: Decoder\n");
    XER_VideoEditor_RunDecoderTests();
    std::fprintf(stderr, "suite: Compositor\n");
    XER_VideoEditor_RunCompositorTests();
    std::fprintf(stderr, "suite: Compositor2\n");
    XER_VideoEditor_RunCompositor2Tests();
    std::fprintf(stderr, "suite: Mixer\n");
    XER_VideoEditor_RunMixerTests();
    std::fprintf(stderr, "suite: Export\n");
    XER_VideoEditor_RunExportTests();
    std::fprintf(stderr, "suite: ExportPreset\n");
    XER_VideoEditor_RunExportPresetTests();
    std::fprintf(stderr, "suite: Vst3\n");
    XER_VideoEditor_RunVst3Tests();
    std::fprintf(stderr, "suite: Lab\n");
    XER_VideoEditor_RunLabTests();
    std::fprintf(stderr, "suite: Lab2\n");
    XER_VideoEditor_RunLab2Tests();
    std::fprintf(stderr, "suite: Playback\n");
    XER_VideoEditor_RunPlaybackTests();
    std::fprintf(stderr, "suite: Ops\n");
    XER_VideoEditor_RunOpsTests();
    std::fprintf(stderr, "suite: GeneratedExport\n");
    XER_VideoEditor_RunGeneratedExportTests();
    std::fprintf(stderr, "suite: Model2\n");
    XER_VideoEditor_RunModel2Tests();
    std::fprintf(stderr, "suite: Timecode\n");
    XER_VideoEditor_RunTimecodeTests();
    std::fprintf(stderr, "suite: AudioEdit\n");
    XER_VideoEditor_RunAudioEditTests();
    std::fprintf(stderr, "suite: Autosave\n");
    XER_VideoEditor_RunAutosaveTests();
    std::fprintf(stderr, "suite: MediaPrep\n");
    XER_VideoEditor_RunMediaPrepTests();
    std::fprintf(stderr, "suite: SourceEdit\n");
    XER_VideoEditor_RunSourceEditTests();
    std::fprintf(stderr, "suite: PluginHost\n");
    XER_VideoEditor_RunPluginHostTests();
    std::fprintf(stderr, "suite: AppRuntime\n");
    XER_VideoEditor_RunAppRuntimeTests();
    std::fprintf(stderr, "suite: ScriptHost\n");
    XER_VideoEditor_RunScriptHostTests();
    std::fprintf(stderr, "suite: ExtHost\n");
    XER_VideoEditor_RunExtHostTests();
    std::fprintf(stderr, "suite: NetClient\n");
    XER_VideoEditor_RunNetClientTests();
    const int failures = XER::VideoEditor::Test::Failures();
    if (failures == 0) {
        std::printf("xer_video_editor_tests: all checks passed\n");
        return 0;
    }
    std::fprintf(stderr, "xer_video_editor_tests: %d check(s) failed\n",
                 failures);
    return failures > 255 ? 255 : failures;
}
