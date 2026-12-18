package com.xer.nativesdk;

/** Java facade over XER::Common::CompressionCodec. */
public final class XerCompression {
    private XerCompression() {
    }

    public static String compressText(String text) throws XerNativeException {
        return String.valueOf(XerNative.invokeResult(
                "compression", "compressText", XerNative.payload("text", text)));
    }

    public static String decompressText(String compressedBase64) throws XerNativeException {
        return String.valueOf(XerNative.invokeResult(
                "compression", "decompressText", XerNative.payload("data", compressedBase64)));
    }
}
