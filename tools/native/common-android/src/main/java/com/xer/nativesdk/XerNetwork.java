package com.xer.nativesdk;

import android.util.Base64;

import org.json.JSONObject;

/** Java facade over the synchronous XER network transport. */
public final class XerNetwork {
    private XerNetwork() {
    }

    public static final class Response {
        public final int status;
        public final JSONObject headers;
        public final byte[] body;

        private Response(JSONObject object) {
            status = object.optInt("status");
            headers = object.optJSONObject("headers");
            body = Base64.decode(object.optString("bodyBase64"), Base64.NO_WRAP);
        }

        public String bodyText() {
            return new String(body, java.nio.charset.StandardCharsets.UTF_8);
        }
    }

    public static Response request(String method, String url, byte[] body, String contentType,
                                   long timeoutMs) throws XerNativeException {
        final JSONObject payload = XerNative.payload("method", method);
        XerNative.put(payload, "url", url);
        if (body != null) {
            XerNative.put(payload, "bodyBase64", Base64.encodeToString(body, Base64.NO_WRAP));
        }
        if (contentType != null) XerNative.put(payload, "contentType", contentType);
        XerNative.put(payload, "timeoutMs", timeoutMs);
        return new Response((JSONObject) XerNative.invokeResult("network", "request", payload));
    }

    public static Response get(String url, long timeoutMs) throws XerNativeException {
        final JSONObject payload = XerNative.payload("url", url);
        XerNative.put(payload, "timeoutMs", timeoutMs);
        return new Response((JSONObject) XerNative.invokeResult("network", "get", payload));
    }

    public static Response post(String url, String body, String contentType, long timeoutMs)
            throws XerNativeException {
        final JSONObject payload = XerNative.payload("url", url);
        XerNative.put(payload, "body", body);
        if (contentType != null) XerNative.put(payload, "contentType", contentType);
        XerNative.put(payload, "timeoutMs", timeoutMs);
        return new Response((JSONObject) XerNative.invokeResult("network", "post", payload));
    }

    public static Response head(String url, long timeoutMs) throws XerNativeException {
        final JSONObject payload = XerNative.payload("url", url);
        XerNative.put(payload, "timeoutMs", timeoutMs);
        return new Response((JSONObject) XerNative.invokeResult("network", "head", payload));
    }
}
