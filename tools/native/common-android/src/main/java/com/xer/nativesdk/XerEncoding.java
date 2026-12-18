package com.xer.nativesdk;

import org.json.JSONArray;
import org.json.JSONObject;

/** Java facade over XER content/hex and absl encoding helpers. */
public final class XerEncoding {
    private XerEncoding() {
    }

    public static String hexEncode(String data, boolean upper) throws XerNativeException {
        final JSONObject payload = XerNative.payload("data", data);
        XerNative.put(payload, "upper", upper);
        return String.valueOf(XerNative.invokeResult("encoding", "hexEncode", payload));
    }

    public static byte[] hexDecode(String hex) throws XerNativeException {
        final JSONArray bytes = (JSONArray) XerNative.invokeResult(
                "encoding", "hexDecode", XerNative.payload("data", hex));
        return XerNative.bytes(bytes);
    }

    public static String hexDump(String data, int bytesPerLine) throws XerNativeException {
        final JSONObject payload = XerNative.payload("data", data);
        XerNative.put(payload, "bytesPerLine", bytesPerLine);
        return String.valueOf(XerNative.invokeResult("encoding", "hexDump", payload));
    }

    /** Encodes UTF-8 text. For arbitrary bytes, pass them through hexDecode first in a future byte[] JNI bridge. */
    public static String base64Encode(String utf8Text) throws XerNativeException {
        return String.valueOf(XerNative.invokeResult(
                "encoding", "base64Encode", XerNative.payload("data", utf8Text)));
    }

    public static byte[] base64Decode(String base64) throws XerNativeException {
        final JSONArray bytes = (JSONArray) XerNative.invokeResult(
                "encoding", "base64Decode", XerNative.payload("data", base64));
        return XerNative.bytes(bytes);
    }
}
