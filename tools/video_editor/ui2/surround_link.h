#pragma once
#include <memory>
#include <string>
namespace XER::VideoEditor {

struct Project;
class TimelineHistory;

namespace Ui2 {

class SurroundLink {
    struct State;
    std::unique_ptr<State> state_;

   public:
    SurroundLink();
    ~SurroundLink();
    bool Pump(Project&, TimelineHistory&, unsigned long long revision, double time,
              std::string& status);
};

bool LaunchSurround();

}  // namespace Ui2
}  // namespace XER::VideoEditor
