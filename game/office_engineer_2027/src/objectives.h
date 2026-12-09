#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace XER::Games::OfficeEngineer2027 {

enum class ObjectiveId {
    FindLanCable,
    ConnectRouterToSwitch,
    VerifyConnection,
    Complete,
};

struct ObjectiveStep {
    ObjectiveId id;
    std::string title;
    std::string briefing;
    std::vector<std::string> hints;
};

struct PlayerState {
    std::string location = "crew_cabin";
    bool hasLanCable = false;
    bool lockerOpen = false;
    bool cableConnected = false;
    bool connectionVerified = false;
    std::size_t objectiveIndex = 0;
    std::size_t hintIndex = 0;
};

class OfficeEngineerGame {
public:
    OfficeEngineerGame();

    std::string Intro() const;
    std::string CurrentObjectiveText() const;
    std::string Hint();
    std::string Execute(std::string_view command);
    std::string Look() const;
    bool IsComplete() const;
    const PlayerState& State() const { return state_; }

private:
    std::string GoTo(std::string_view command);
    std::string Interact(std::string_view command);
    std::string Help() const;
    void AdvanceObjective();
    const ObjectiveStep& CurrentObjective() const;

    std::vector<ObjectiveStep> objectives_;
    PlayerState state_;
};

}  // namespace XER::Games::OfficeEngineer2027
