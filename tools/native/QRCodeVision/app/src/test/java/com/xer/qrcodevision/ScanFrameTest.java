package com.xer.qrcodevision;

import org.json.JSONArray;
import org.json.JSONObject;
import org.junit.Test;

import static org.junit.Assert.*;

public class ScanFrameTest {
    static ScanFrame frame(String... codes) throws Exception {
        JSONArray qr = new JSONArray();
        for (String text : codes) qr.put(new JSONObject().put("valid", true).put("text", text));
        return new ScanFrame(new JSONObject().put("qrCodes", qr), 0);
    }

    @Test
    public void selectionSurvivesReorderingAndRepeatedPayloads() throws Exception {
        ScanFrame first = frame("a", "b", "b");
        assertEquals(3, first.codes.size());
        assertEquals(2, frame("a", "b", "b").selectionAfter(first, 2));
        assertEquals(0, frame("b", "a").selectionAfter(first, 1));
        assertEquals(1, frame("c", "a").selectionAfter(first, 0));
        assertEquals(0, frame("x").selectionAfter(first, 1));
    }

    @Test
    public void onlyWebAddressesWithHostsCanBeOpened() throws Exception {
        for (String text : new String[]{"HTTPS://example.com", "http://127.0.0.1/a?x=1"}) {
            assertTrue(frame(text).codes.get(0).isWebLink());
        }
        for (String text : new String[]{"https:///path", "tel:123", "javascript:alert(1)", "intent://example",
                "https://example.com@elsewhere.test", "http://a b", "12345670"}) {
            assertFalse(frame(text).codes.get(0).isWebLink());
        }
    }

    @Test
    public void parsesQrAndVerticalBarcodeTogether() throws Exception {
        JSONObject result = new JSONObject("{\"width\":100,\"height\":200,"
                + "\"qrCodes\":[{\"valid\":false},{\"valid\":true,\"text\":\"ABC\",\"mirrored\":true,"
                + "\"inverted\":true,\"corners\":[[1,2],[4,2],[4,4],[1,4]]}],"
                + "\"barcode\":{\"valid\":true,\"text\":\"12345670\",\"symbology\":\"EAN-8\","
                + "\"vertical\":true,\"halfWidth\":18,\"centerX\":30,\"centerY\":40}}");
        ScanFrame frame = new ScanFrame(result, 90);
        assertEquals(2, frame.codes.size());
        assertTrue(frame.codes.get(0).mirrored && frame.codes.get(0).inverted);
        assertEquals("EAN-8", frame.codes.get(1).format);
        assertArrayEquals(new float[]{30, 22, 30, 58}, frame.codes.get(1).points, 0);
    }

    @Test
    public void projectionAccountsForRotationAndPhotoLetterboxing() throws Exception {
        JSONObject size = new JSONObject().put("width", 4).put("height", 2);
        float[] corner = {0, 0};
        assertArrayEquals(new float[]{5, 15}, new ScanFrame(size, 0).project(corner, 40, 40, true), 0);
        assertArrayEquals(new float[]{15, 5}, new ScanFrame(size, 90).project(corner, 20, 40, false), 0);
        assertArrayEquals(new float[]{35, 15}, new ScanFrame(size, 180).project(corner, 40, 20, false), 0);
        assertArrayEquals(new float[]{5, 35}, new ScanFrame(size, 270).project(corner, 20, 40, false), 0);
    }

    @Test
    public void malformedCornersCannotTriggerCapture() throws Exception {
        ScanFrame frame = new ScanFrame(new JSONObject("{\"quality\":{\"tooDark\":true,\"blurry\":true},"
                + "\"document\":{\"valid\":true,\"corners\":[[1],[2],[3],[4]]},\"shouldCapture\":true}"), 0);
        assertEquals(ScanFrame.Hint.DARK, frame.hint);
        assertFalse(frame.shouldCapture);
        assertNull(frame.page);
    }
}
