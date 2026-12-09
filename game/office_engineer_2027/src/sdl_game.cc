#include "sdl_game.h"

#if defined(OFFICE_ENGINEER_HAS_SDL2) && OFFICE_ENGINEER_HAS_SDL2

#include <string>

#include <SDL.h>

#include "objectives.h"

namespace XER::Games::OfficeEngineer2027 {
namespace {

struct RoomRect {
    const char* id;
    SDL_Rect rect;
    SDL_Color color;
};

constexpr RoomRect kRooms[] = {
    {"crew_cabin", {35, 375, 220, 175}, {42, 49, 59, 255}},
    {"corridor", {300, 80, 115, 470}, {34, 39, 47, 255}},
    {"network_room", {460, 235, 270, 205}, {39, 48, 55, 255}},
    {"office", {35, 80, 230, 205}, {42, 51, 48, 255}},
};

const RoomRect* FindRoom(const std::string& id) {
    for (const RoomRect& room : kRooms) {
        if (id == room.id) {
            return &room;
        }
    }
    return nullptr;
}

void Fill(SDL_Renderer* renderer, SDL_Rect rect, SDL_Color color) {
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    SDL_RenderFillRect(renderer, &rect);
}

void Frame(SDL_Renderer* renderer, SDL_Rect rect, SDL_Color color, int thickness = 2) {
    for (int i = 0; i < thickness; ++i) {
        SDL_Rect inset{rect.x + i, rect.y + i, rect.w - i * 2, rect.h - i * 2};
        SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
        SDL_RenderDrawRect(renderer, &inset);
    }
}

SDL_Point Center(const SDL_Rect& rect) {
    return {rect.x + rect.w / 2, rect.y + rect.h / 2};
}

void UpdateTitle(SDL_Window* window, const OfficeEngineerGame& game, const std::string& message) {
    const std::string title = "Office Engineer 2027 — " + game.CurrentObjectiveText() +
                              " | " + message +
                              " | Управление: стрелки/WASD, E — действие, H — подсказка";
    SDL_SetWindowTitle(window, title.c_str());
}

std::string ContextCommand(const OfficeEngineerGame& game) {
    const PlayerState& state = game.State();
    if (state.objectiveIndex == 0) {
        if (state.location == "network_room") {
            return state.lockerOpen ? "взять провод" : "открыть шкаф";
        }
        return {};
    }
    if (state.objectiveIndex == 1 && state.location == "network_room") {
        return "подключить кабель";
    }
    if (state.objectiveIndex == 2 && state.location == "office") {
        return "проверить ноутбук";
    }
    return {};
}

std::string MoveDestination(const std::string& location, SDL_Keycode key) {
    if (location == "crew_cabin") {
        if (key == SDLK_RIGHT || key == SDLK_d || key == SDLK_UP || key == SDLK_w) return "corridor";
    } else if (location == "corridor") {
        if (key == SDLK_RIGHT || key == SDLK_d) return "network_room";
        if (key == SDLK_UP || key == SDLK_w) return "office";
        if (key == SDLK_DOWN || key == SDLK_s || key == SDLK_LEFT || key == SDLK_a) return "crew_cabin";
    } else if (location == "network_room") {
        if (key == SDLK_LEFT || key == SDLK_a) return "corridor";
    } else if (location == "office") {
        if (key == SDLK_RIGHT || key == SDLK_d || key == SDLK_DOWN || key == SDLK_s) return "corridor";
    }
    return {};
}

void RenderScene(SDL_Renderer* renderer, const OfficeEngineerGame& game) {
    SDL_SetRenderDrawColor(renderer, 12, 15, 19, 255);
    SDL_RenderClear(renderer);

    for (const RoomRect& room : kRooms) {
        Fill(renderer, room.rect, room.color);
        const bool active = game.State().location == room.id;
        Frame(renderer, room.rect, active ? SDL_Color{80, 180, 255, 255} : SDL_Color{82, 91, 101, 255}, active ? 4 : 2);
    }

    // Corridor guidance strips.
    for (int y = 120; y <= 500; y += 55) {
        Fill(renderer, {350, y, 12, 28}, {205, 150, 22, 255});
    }

    // Network equipment: router above, switch below.
    Fill(renderer, {655, 285, 48, 20}, {130, 139, 149, 255});
    Fill(renderer, {655, 355, 48, 20}, {130, 139, 149, 255});
    Fill(renderer, {648, 290, 5, 5}, game.State().cableConnected ? SDL_Color{30, 220, 80, 255} : SDL_Color{230, 48, 35, 255});
    Fill(renderer, {648, 360, 5, 5}, {30, 220, 80, 255});
    if (!game.State().hasLanCable) {
        Fill(renderer, {500, 390, 34, 22}, {20, 90, 220, 255});
    }

    // Laptop in the office.
    Fill(renderer, {115, 155, 62, 34}, {14, 18, 20, 255});
    Fill(renderer, {119, 159, 54, 24}, game.State().connectionVerified ? SDL_Color{30, 220, 90, 255} : SDL_Color{20, 120, 90, 255});

    // Player marker.
    if (const RoomRect* room = FindRoom(game.State().location)) {
        const SDL_Point center = Center(room->rect);
        Fill(renderer, {center.x - 9, center.y - 9, 18, 18}, {235, 220, 95, 255});
        Frame(renderer, {center.x - 12, center.y - 12, 24, 24}, {20, 20, 20, 255}, 2);
    }

    SDL_RenderPresent(renderer);
}

}  // namespace

int RunSdlGame() {
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }

    SDL_Window* window = SDL_CreateWindow(
        "Office Engineer 2027",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        800, 620, SDL_WINDOW_SHOWN);
    if (window == nullptr) {
        SDL_Log("SDL_CreateWindow failed: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_Renderer* renderer = SDL_CreateRenderer(
        window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (renderer == nullptr) {
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    }
    if (renderer == nullptr) {
        SDL_Log("SDL_CreateRenderer failed: %s", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    OfficeEngineerGame game;
    std::string message = game.Look();
    UpdateTitle(window, game, message);

    bool running = true;
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) {
                running = false;
            } else if (event.type == SDL_KEYDOWN && event.key.repeat == 0) {
                const SDL_Keycode key = event.key.keysym.sym;
                if (key == SDLK_ESCAPE) {
                    running = false;
                } else if (key == SDLK_h) {
                    message = game.Hint();
                } else if (key == SDLK_e || key == SDLK_RETURN || key == SDLK_SPACE) {
                    const std::string command = ContextCommand(game);
                    message = command.empty() ? game.Hint() : game.Execute(command);
                } else {
                    const std::string destination = MoveDestination(game.State().location, key);
                    if (!destination.empty()) {
                        message = game.Execute("идти " + destination);
                    }
                }
                UpdateTitle(window, game, message);
            }
        }
        RenderScene(renderer, game);
        SDL_Delay(16);
    }

    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}

}  // namespace XER::Games::OfficeEngineer2027

#endif  // OFFICE_ENGINEER_HAS_SDL2
