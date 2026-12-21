package com.xer.qrcodevision;

import com.xer.nativesdk.XerNativeException;
import com.xer.nativesdk.XerVision;

import org.junit.Test;

import java.nio.ByteBuffer;

import static org.junit.Assert.*;

/** Exercises the actual native MVE entry point with deterministic CameraX-like planes. */
public class CameraStreamTest {
    @Test
    public void documentUsesCroppedPaddedPlaneAndResetsBetweenStreams() throws Exception {
        int offset = 29, stride = 645;
        ByteBuffer pixels = ByteBuffer.allocateDirect(offset + 240 * stride);
        for (int y = 32; y < 200; ++y) {
            for (int x = 48; x < 275; ++x) pixels.put(offset + y * stride + x * 2, (byte) 240);
        }
        pixels.position(offset);
        XerVision.CameraStream stream = new XerVision.CameraStream(true);
        for (int i = 1; i <= 6; ++i) {
            ScanFrame frame = new ScanFrame(stream.analyze(pixels, 320, 240, stride, 2), 0);
            assertEquals(i == 4, frame.shouldCapture);
            assertEquals(Math.min(i, 4), frame.stableFrames);
            assertEquals(offset, pixels.position());
        }
        stream = new XerVision.CameraStream(true);
        assertEquals(1, stream.analyze(pixels, 320, 240, stride, 2).getInt("stableFrames"));
        pixels.limit(offset + 320);
        try {
            stream.analyze(pixels, 320, 240, stride, 2);
            fail("short slice");
        } catch (XerNativeException expected) {
            assertNotNull(expected.getMessage());
        }
        pixels.limit(pixels.capacity());
        assertEquals(1, stream.analyze(pixels, 320, 240, stride, 2).getInt("stableFrames"));
    }

    @Test
    public void codeModeReadsEan8AndSkipsDocumentPass() throws Exception {
        String bars = "1010011001001001101111010100011010101001110101000010001001110010101";
        ByteBuffer pixels = ByteBuffer.allocateDirect(97 * 60);
        for (int y = 0; y < 60; ++y) {
            for (int x = 0; x < 97; ++x) {
                boolean dark = x >= 15 && x < 82 && bars.charAt(x - 15) == '1';
                pixels.put((byte) (dark ? 0 : 255));
            }
        }
        pixels.flip();
        ScanFrame frame = new ScanFrame(new XerVision.CameraStream(false).analyze(pixels, 97, 60, 97, 1), 0);
        assertEquals("12345670", frame.codes.get(0).text);
        assertNull(frame.page);
    }
}
