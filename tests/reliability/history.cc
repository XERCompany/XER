#include "node_graph/node_graph_history.h"
#include "flux/history/action_history.h"
#include "check.h"

// Only the standalone target needs these registry hooks. These tests
// supply their own nodes, without loading optional graph extensions.
#ifdef XER_TEST_LOCAL_REGISTRY
namespace XER::NodeGraph {
void RegisterBuiltinNodes(NodeTypeRegistry&) {}
void RegisterExtendedNodes(NodeTypeRegistry&) {}
}
#endif

int main() {
    using namespace XER::NodeGraph;
    NodeTypeRegistry registry;
    Graph g(&registry);
    History h(g);
    Node first, second;
    first.id = 1;
    second.id = 2;
    CHECK(g.InsertNode(first) && g.InsertNode(second));
    CHECK(h.SetParam(1, "gain", Value(1.0)));
    CHECK(h.Undo() && !g.FindNode(1)->params.contains("gain"));
    CHECK(h.Redo() && g.FindNode(1)->params.contains("gain"));
    h.BeginMacro("move");
    CHECK(h.MoveNode(1, 10, 10) && h.MoveNode(2, 20, 20));
    h.EndMacro();
    auto saved = *g.FindNode(1);
    CHECK(g.RemoveNode(1));
    CHECK(!h.Undo() && h.UndoLabel() == "move" && !h.CanRedo());
    CHECK(g.FindNode(2)->x == 20);
    CHECK(g.InsertNode(saved) && h.Undo());
    CHECK(g.FindNode(2)->x == 0 && g.RemoveNode(2));
    CHECK(!h.Redo() && h.RedoLabel() == "move");
    CHECK(g.FindNode(1)->x == 0);
    CHECK(g.InsertNode(second) && h.Redo());
    CHECK(g.FindNode(1)->x == 10 && g.FindNode(2)->x == 20);

    XER::Flux::History::ActionHistory log(2);
    for (int i = 0; i < 3; ++i) log.Push("move", std::to_string(i));
    CHECK(log.size() == 2 && log.Recent(1).front().sequence == 3);
    log.Clear();
    CHECK(log.empty() && !log.Latest());
}
