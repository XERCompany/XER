#pragma once

// Shared math-node registration helpers extracted from copy-pasted
// anonymous-namespace copies in node_graph_builtins.cc and node_graph_ext.cc:
// Binary/Unary register a number->number node type with the standard
// in/out pin layout.


#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "node_graph/node_graph_registry.h"

namespace XER::NodeGraph::Detail {

inline NodeTypeDescriptor Make(std::string type, std::string title, std::string category,
                               std::string description, std::vector<PortSpec> inputs,
                               std::vector<PortSpec> outputs, EvaluateFn fn,
                               std::vector<ParamSpec> params = {}, bool pure = true) {
    NodeTypeDescriptor d;
    d.type = std::move(type);
    d.title = std::move(title);
    d.category = std::move(category);
    d.description = std::move(description);
    d.inputs = std::move(inputs);
    d.outputs = std::move(outputs);
    d.evaluate = std::move(fn);
    d.params = std::move(params);
    d.pure = pure;
    return d;
}

inline PortSpec In(const std::string& name, ValueType type, Value def = Value()) {
    return {name, type, std::move(def)};
}

inline PortSpec Out(const std::string& name, ValueType type) {
    return {name, type, Value()};
}

using MathBinaryOp = std::function<double(double, double)>;
using MathUnaryOp = std::function<double(double)>;

inline void RegisterBinaryMathNode(NodeTypeRegistry& r, const std::string& type,
                                   const std::string& title, const std::string& desc,
                                   MathBinaryOp op, double default_b = 0.0) {
    r.Register(Make(type, title, "Math", desc,
                    {In("a", ValueType::kNumber, Value(0.0)), In("b", ValueType::kNumber, Value(default_b))},
                    {Out("result", ValueType::kNumber)}, [op](EvalContext& c) {
                        c.Output("result", op(c.Input("a").AsNumber(), c.Input("b").AsNumber()));
                        return true;
                    }));
}

inline void RegisterUnaryMathNode(NodeTypeRegistry& r, const std::string& type,
                                  const std::string& title, const std::string& desc,
                                  MathUnaryOp op) {
    r.Register(Make(type, title, "Math", desc, {In("x", ValueType::kNumber, Value(0.0))},
                    {Out("result", ValueType::kNumber)}, [op](EvalContext& c) {
                        c.Output("result", op(c.Input("x").AsNumber()));
                        return true;
                    }));
}

}  // namespace XER::NodeGraph::Detail
