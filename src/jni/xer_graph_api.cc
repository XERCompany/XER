#include "node_graph/node_graph_executor.h"
#include "node_graph/node_graph_serializer.h"

#include "xer_jni_common.h"

namespace XER::Jni {

bool LoadGraphPayload(const Json& in, XER::NodeGraph::Graph* graph, std::string* error) {
    const Json& graph_json = in.Has("graph") ? in["graph"] : in;
    return XER::NodeGraph::GraphFromJson(graph_json, graph, error);
}

Json InvokeGraph(const std::string& op, const Json& in) {
    using namespace XER::NodeGraph;
    if (op == "catalog") return Success(NodeTypeRegistry::Shared().ToJson());

    Graph graph;
    std::string error;
    if (!LoadGraphPayload(in, &graph, &error)) return Failure(error);
    if (op == "validate") {
        Json issues = Json::MakeArray();
        for (const auto& issue : graph.Validate()) {
            Json j = Json::MakeObject();
            j["severity"] = issue.severity == ValidationIssue::Severity::kError ? "error" : "warning";
            j["node"] = static_cast<uint64_t>(issue.node);
            j["message"] = issue.message;
            issues.Push(std::move(j));
        }
        return Success(issues);
    }
    if (op == "serialize") return Success(GraphToJson(graph));
    if (op == "run") {
        Executor executor(graph);
        if (in.Has("inputs") && in["inputs"].IsObject()) {
            for (const auto& [name, value] : in["inputs"].AsObject()) {
                executor.SetExternalInput(name, Value::FromJson(value));
            }
        }
        const ExecutionResult result = executor.Run();
        return Success(result.ToJson(executor));
    }
    return Failure("unknown graph operation: " + op);
}

}  // namespace XER::Jni
