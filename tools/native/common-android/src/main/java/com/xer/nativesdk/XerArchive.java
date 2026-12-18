package com.xer.nativesdk;

import org.json.JSONArray;
import org.json.JSONObject;

/** Java facade over XER::Content::Archive::ArchiveManager. */
public final class XerArchive {
    private XerArchive() {
    }

    private static JSONObject path(String path, String password) {
        final JSONObject payload = XerNative.payload("path", path);
        if (password != null) XerNative.put(payload, "password", password);
        return payload;
    }

    public static void create(String path) throws XerNativeException {
        XerNative.invokeObject("archive", "create", path(path, null));
    }

    public static JSONObject probe(String path, String password) throws XerNativeException {
        return (JSONObject) XerNative.invokeResult("archive", "probe", path(path, password));
    }

    public static JSONArray list(String path, String password) throws XerNativeException {
        return (JSONArray) XerNative.invokeResult("archive", "list", path(path, password));
    }

    public static long extract(String path, String destDir, JSONArray entries, String password)
            throws XerNativeException {
        final JSONObject payload = path(path, password);
        XerNative.put(payload, "destDir", destDir);
        if (entries != null) XerNative.put(payload, "entries", entries);
        return ((Number) XerNative.invokeResult("archive", "extract", payload)).longValue();
    }

    public static byte[] readEntry(String path, String entry, String password) throws XerNativeException {
        final JSONObject payload = path(path, password);
        XerNative.put(payload, "entry", entry);
        final String base64 = String.valueOf(XerNative.invokeResult("archive", "readEntry", payload));
        return XerEncoding.base64Decode(base64);
    }

    public static long addFile(String archivePath, String diskPath, String entryPath, String password)
            throws XerNativeException {
        final JSONObject payload = path(archivePath, password);
        XerNative.put(payload, "diskPath", diskPath);
        XerNative.put(payload, "archivePath", entryPath);
        return ((Number) XerNative.invokeResult("archive", "addFiles", payload)).longValue();
    }

    public static long removeEntries(String archivePath, JSONArray entries, String password)
            throws XerNativeException {
        final JSONObject payload = path(archivePath, password);
        XerNative.put(payload, "entries", entries);
        return ((Number) XerNative.invokeResult("archive", "removeEntries", payload)).longValue();
    }
}
