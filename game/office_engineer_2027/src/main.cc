#include <iostream>
#include <string>
#include <vector>

#include "feature_support.h"
#include "objectives.h"
#include "resource_pack.h"
#include "script_host.h"

#if defined(OFFICE_ENGINEER_HAS_SDL2) && OFFICE_ENGINEER_HAS_SDL2
#include "sdl_game.h"
#endif

namespace {

using XER::Games::OfficeEngineer2027::DetectEngineFeatures;
using XER::Games::OfficeEngineer2027::FormatEngineFeatures;
using XER::Games::OfficeEngineer2027::InspectResourcePack;
using XER::Games::OfficeEngineer2027::OfficeEngineerGame;
using XER::Games::OfficeEngineer2027::ResourcePackIndex;
using XER::Games::OfficeEngineer2027::ResourceTypeName;
using XER::Games::OfficeEngineer2027::ScriptHost;

int LoadScripts(const std::string& path) {
    ScriptHost host;
    std::string error;
    if (!host.LoadScriptsResource(path, error)) {
        std::cerr << "load-scripts failed: " << error << '\n';
        return 1;
    }
    std::cout << path << ": loaded " << host.Loaded().size() << " script DLL(s)\n";
    for (const auto& script : host.Loaded()) {
        std::cout << "  " << script.scriptName << "  abi=" << script.abiVersion
                  << "  file=" << script.extractedPath << '\n';
    }
    return 0;
}

int InspectPack(const std::string& path) {
    ResourcePackIndex index;
    std::string error;
    if (!InspectResourcePack(path, index, error)) {
        std::cerr << "inspect-pack failed: " << error << '\n';
        return 1;
    }
    std::cout << path << ": " << index.entries.size() << " entries\n";
    for (const auto& entry : index.entries) {
        std::cout << "  " << entry.name << "  type=" << ResourceTypeName(entry.type)
                  << "  offset=" << entry.offset << "  size=" << entry.size << '\n';
    }
    return 0;
}

int RunSelfTest() {
    OfficeEngineerGame game;
    const std::vector<std::string> commands = {
        "идти коридор", "идти серверная", "открыть шкаф", "взять провод",
        "подключить кабель", "идти офис", "проверить ноутбук",
    };
    for (const std::string& command : commands) {
        const std::string result = game.Execute(command);
        std::cout << "> " << command << '\n' << result << "\n\n";
    }
    if (!game.IsComplete()) {
        std::cerr << "selftest failed: training scenario is not complete\n";
        return 1;
    }
    std::cout << "office-engineer selftest passed\n";
    return 0;
}

int RunConsoleGame() {
    OfficeEngineerGame game;
    std::cout << game.Intro() << "\n\n";
    std::cout << FormatEngineFeatures(DetectEngineFeatures()) << '\n';

    std::string line;
    while (!game.IsComplete()) {
        std::cout << "\n> ";
        if (!std::getline(std::cin, line)) {
            break;
        }
        if (line == "quit" || line == "exit" || line == "выход") {
            break;
        }
        std::cout << game.Execute(line) << '\n';
    }

    if (game.IsComplete()) {
        std::cout << "\n" << game.CurrentObjectiveText() << '\n';
    }
    return 0;
}

void PrintUsage() {
    std::cout << "Office Engineer 2027 prototype\n"
                 "usage:\n"
                 "  office_engineer_2027 [--console] [--features] [--selftest]\n"
                 "  office_engineer_2027 --inspect-pack <scripts.res|texture.res|shaders.res|vlevels.resmap>\n"
                 "  office_engineer_2027 --load-scripts <scripts.res>\n";
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1) {
        const std::string mode = argv[1];
        if (mode == "--help" || mode == "-h") {
            PrintUsage();
            return 0;
        }
        if (mode == "--console") {
            return RunConsoleGame();
        }
        if (mode == "--features") {
            std::cout << FormatEngineFeatures(DetectEngineFeatures());
            return 0;
        }
        if (mode == "--selftest") {
            return RunSelfTest();
        }
        if (mode == "--inspect-pack" && argc == 3) {
            return InspectPack(argv[2]);
        }
        if (mode == "--load-scripts" && argc == 3) {
            return LoadScripts(argv[2]);
        }
        PrintUsage();
        return 2;
    }

#if defined(OFFICE_ENGINEER_HAS_SDL2) && OFFICE_ENGINEER_HAS_SDL2
    return XER::Games::OfficeEngineer2027::RunSdlGame();
#else
    return RunConsoleGame();
#endif
}
