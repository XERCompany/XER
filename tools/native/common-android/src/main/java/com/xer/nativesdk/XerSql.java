package com.xer.nativesdk;

import org.json.JSONArray;
import org.json.JSONObject;

/** Java facade over the XER SQLite storage API. Calls are stateless and open the database per operation. */
public final class XerSql {
    private XerSql() {
    }

    public static JSONObject execute(String path, String sql, JSONArray parameters) throws XerNativeException {
        final JSONObject payload = payload(path, sql, parameters);
        return (JSONObject) XerNative.invokeResult("sql", "execute", payload);
    }

    public static JSONArray query(String path, String sql, JSONArray parameters) throws XerNativeException {
        final JSONObject payload = payload(path, sql, parameters);
        return (JSONArray) XerNative.invokeResult("sql", "query", payload);
    }

    public static JSONObject execute(String path, String sql) throws XerNativeException {
        return execute(path, sql, new JSONArray());
    }

    public static JSONArray query(String path, String sql) throws XerNativeException {
        return query(path, sql, new JSONArray());
    }

    private static JSONObject payload(String path, String sql, JSONArray parameters) {
        final JSONObject payload = XerNative.payload("path", path);
        XerNative.put(payload, "sql", sql);
        XerNative.put(payload, "parameters", parameters == null ? new JSONArray() : parameters);
        return payload;
    }
}
