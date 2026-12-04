#include "json_report.h"
#include <json/json.h>

namespace asf {
namespace {

Json::Value EmitParams(const std::vector<ParamInfo>& ps) {
    Json::Value arr(Json::arrayValue);
    for (const auto& p : ps) {
        Json::Value jp;
        jp["name"] = p.name;
        jp["type"] = p.type;
        arr.append(jp);
    }
    return arr;
}

Json::Value EmitFunction(const FunctionInfo& f) {
    Json::Value jf;
    jf["name"] = f.name;
    if (!f.return_type.empty()) jf["return_type"] = f.return_type;
    jf["params"] = EmitParams(f.params);
    if (f.is_method) {
        jf["is_method"] = true;
        if (!f.record_name.empty()) jf["record"] = f.record_name;
        if (!f.access.empty()) jf["access"] = f.access;
        if (f.is_virtual) jf["virtual"] = true;
        if (f.is_const) jf["const"] = true;
    }
    if (f.is_static) jf["static"] = true;
    if (f.is_template) jf["template"] = true;
    if (f.is_constructor) jf["constructor"] = true;
    if (f.is_destructor) jf["destructor"] = true;
    if (f.line) jf["line"] = f.line;
    return jf;
}

Json::Value EmitFile(const ResultAnalysisDataSource& r,
                     const AnalysisOptions& options) {
    Json::Value jf;
    jf["path"] = r.path;
    jf["parsed"] = r.parsed;
    if (!r.error.empty()) jf["error"] = r.error;

    if (options.want_includes) {
        jf["include_count"] = static_cast<Json::UInt>(r.include_count);
        Json::Value arr(Json::arrayValue);
        for (const auto& i : r.includes) {
            Json::Value ji;
            ji["name"] = i.name;
            ji["angled"] = i.angled;
            if (i.line) ji["line"] = i.line;
            arr.append(ji);
        }
        jf["includes"] = arr;
    }
    if (options.want_defines) {
        jf["define_count"] = static_cast<Json::UInt>(r.define_count);
        Json::Value arr(Json::arrayValue);
        for (const auto& d : r.defines) {
            Json::Value jd;
            jd["name"] = d.name;
            jd["value"] = d.value;
            if (d.function_like) jd["function_like"] = true;
            if (d.line) jd["line"] = d.line;
            arr.append(jd);
        }
        jf["defines"] = arr;
    }
    if (options.want_records) {
        jf["record_count"] = static_cast<Json::UInt>(r.record_count);
        Json::Value arr(Json::arrayValue);
        for (const auto& rec : r.records) {
            Json::Value jr;
            jr["name"] = rec.name;
            jr["kind"] = rec.kind;
            if (rec.is_template) jr["template"] = true;
            if (rec.line) jr["line"] = rec.line;
            if (!rec.base_classes.empty()) {
                Json::Value jb(Json::arrayValue);
                for (const auto& b : rec.base_classes) jb.append(b);
                jr["base_classes"] = jb;
            }
            jr["method_count"] = static_cast<Json::UInt>(rec.methods.size());
            Json::Value jm(Json::arrayValue);
            for (const auto& m : rec.methods) jm.append(EmitFunction(m));
            jr["methods"] = jm;
            if (!rec.fields.empty()) {
                Json::Value jfld(Json::arrayValue);
                for (const auto& f : rec.fields) jfld.append(f);
                jr["fields"] = jfld;
            }
            arr.append(jr);
        }
        jf["records"] = arr;
    }
    if (options.want_functions) {
        Json::Value arr(Json::arrayValue);
        for (const auto& f : r.free_functions) arr.append(EmitFunction(f));
        jf["free_functions"] = arr;
        jf["function_count"] = static_cast<Json::UInt>(r.function_count);
        jf["method_count"] = static_cast<Json::UInt>(r.method_count);
    }
    if (options.want_enums) {
        jf["enum_count"] = static_cast<Json::UInt>(r.enum_count);
        Json::Value arr(Json::arrayValue);
        for (const auto& e : r.enums) {
            Json::Value je;
            je["name"] = e.name;
            je["scoped"] = e.scoped;
            if (e.line) je["line"] = e.line;
            Json::Value jv(Json::arrayValue);
            for (const auto& v : e.values) {
                Json::Value jvi;
                jvi["name"] = v.first;
                if (!v.second.empty()) jvi["value"] = v.second;
                jv.append(jvi);
            }
            je["values"] = jv;
            arr.append(je);
        }
        jf["enums"] = arr;
    }
    if (options.want_typedefs) {
        jf["typedef_count"] = static_cast<Json::UInt>(r.typedef_count);
        Json::Value arr(Json::arrayValue);
        for (const auto& t : r.typedefs) {
            Json::Value jt;
            jt["name"] = t.name;
            jt["underlying"] = t.underlying;
            jt["kind"] = t.is_using ? "using" : "typedef";
            if (t.line) jt["line"] = t.line;
            arr.append(jt);
        }
        jf["typedefs"] = arr;
    }
    if (options.want_variables) {
        jf["variable_count"] = static_cast<Json::UInt>(r.variable_count);
        Json::Value arr(Json::arrayValue);
        for (const auto& v : r.variables) {
            Json::Value jv;
            jv["name"] = v.name;
            jv["type"] = v.type;
            if (v.is_static) jv["static"] = true;
            if (v.is_constexpr) jv["constexpr"] = true;
            if (v.line) jv["line"] = v.line;
            arr.append(jv);
        }
        jf["variables"] = arr;
    }
    if (options.want_namespaces) {
        jf["namespace_count"] = static_cast<Json::UInt>(r.namespace_count);
        Json::Value arr(Json::arrayValue);
        for (const auto& n : r.namespaces) {
            Json::Value jn;
            jn["name"] = n.name;
            jn["depth"] = n.depth;
            arr.append(jn);
        }
        jf["namespaces"] = arr;
    }
    if (options.want_stats) {
        Json::Value js;
        js["lines"] = static_cast<Json::UInt>(r.line_count);
        js["non_empty_lines"] = static_cast<Json::UInt>(r.non_empty_lines);
        js["comment_lines"] = static_cast<Json::UInt>(r.comment_lines);
        jf["stats"] = js;
    }
    if (r.template_count)
        jf["template_count"] = static_cast<Json::UInt>(r.template_count);
    return jf;
}

}  // namespace

std::string BuildJsonReport(const std::vector<ResultAnalysisDataSource>& results,
                            const AnalysisOptions& options) {
    Json::Value root;
    root["tool"] = "analysis_source_file";
    root["file_count"] = static_cast<Json::UInt>(results.size());

    Json::Value totals;
    size_t ti = 0, td = 0, tf = 0, tm = 0, tr = 0, te = 0, tt = 0, tv = 0,
           tn = 0, lines = 0;
    for (const auto& r : results) {
        ti += r.include_count; td += r.define_count; tf += r.function_count;
        tm += r.method_count; tr += r.record_count; te += r.enum_count;
        tt += r.typedef_count; tv += r.variable_count; tn += r.namespace_count;
        lines += r.line_count;
    }
    totals["includes"] = static_cast<Json::UInt>(ti);
    totals["defines"] = static_cast<Json::UInt>(td);
    totals["functions"] = static_cast<Json::UInt>(tf);
    totals["methods"] = static_cast<Json::UInt>(tm);
    totals["records"] = static_cast<Json::UInt>(tr);
    totals["enums"] = static_cast<Json::UInt>(te);
    totals["typedefs"] = static_cast<Json::UInt>(tt);
    totals["variables"] = static_cast<Json::UInt>(tv);
    totals["namespaces"] = static_cast<Json::UInt>(tn);
    totals["lines"] = static_cast<Json::UInt>(lines);
    root["totals"] = totals;

    if (!options.summary_only) {
        Json::Value jfiles(Json::arrayValue);
        for (const auto& r : results) jfiles.append(EmitFile(r, options));
        root["files"] = jfiles;
    }

    Json::StreamWriterBuilder wb;
    wb["indentation"] = options.compact_json ? "" : "  ";
    return Json::writeString(wb, root);
}

}  // namespace asf
