package com.xer.qrcodevision;

import android.graphics.Bitmap;
import android.view.View;
import android.widget.TextView;

import androidx.lifecycle.ViewModelProvider;

import com.google.android.material.bottomnavigation.BottomNavigationView;
import com.google.android.material.chip.ChipGroup;

import org.json.JSONObject;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.annotation.Config;

import static org.junit.Assert.*;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 35, qualifiers = "ru")
public class ScanActivityTest {
    @Test
    public void gallerySelectionRemainsAvailableWithoutCameraPermission() throws Exception {
        try (var controller = Robolectric.buildActivity(MainActivity.class).setup()) {
            MainActivity host = controller.get();
            assertTrue(host.findViewById(R.id.pickPhotoButton).isEnabled());
            assertEquals("Документ", ((TextView) host.findViewById(R.id.documentMode)).getText().toString());
            ScanSession session = new ViewModelProvider(host).get(ScanSession.class);
            session.frame = ScanFrameTest.frame("https://example.com", "plain");
            session.state.setValue(ScanSession.State.PHOTO);
            ChipGroup chips = host.findViewById(R.id.codeChips);
            assertEquals(2, chips.getChildCount());
            assertEquals(View.VISIBLE, host.findViewById(R.id.openButton).getVisibility());
            chips.getChildAt(1).performClick();
            assertEquals(View.GONE, host.findViewById(R.id.openButton).getVisibility());
            BottomNavigationView tabs = host.findViewById(R.id.bottomTabs);
            tabs.setSelectedItemId(R.id.tab_create);
            tabs.setSelectedItemId(R.id.tab_scan);
            assertEquals("plain", ((TextView) host.findViewById(R.id.resultText)).getText().toString());
            host.findViewById(R.id.documentMode).performClick();
            assertEquals(View.GONE, host.findViewById(R.id.savePage).getVisibility());
            assertEquals(View.GONE, host.findViewById(R.id.resultPanel).getVisibility());
            host.findViewById(R.id.cameraAction).performClick();
            assertNull(session.frame);
            assertTrue(host.findViewById(R.id.pickPhotoButton).isEnabled());
        }
    }

    @Test
    public void onlyRectifiedPagesCanBeSaved() throws Exception {
        try (var controller = Robolectric.buildActivity(MainActivity.class).setup()) {
            MainActivity host = controller.get();
            ScanSession session = new ViewModelProvider(host).get(ScanSession.class);
            session.document = true;
            session.frame = new ScanFrame(new JSONObject("{\"document\":{\"valid\":true,"
                    + "\"corners\":[[1,1],[9,1],[9,9],[1,9]]}}"), 0);
            session.page = Bitmap.createBitmap(10, 10, Bitmap.Config.ARGB_8888);
            session.state.setValue(ScanSession.State.PHOTO);
            assertEquals(View.VISIBLE, host.findViewById(R.id.savePage).getVisibility());
            assertEquals(View.VISIBLE, host.findViewById(R.id.pageModes).getVisibility());
            session.state.setValue(ScanSession.State.SAVING);
            assertFalse(host.findViewById(R.id.pickPhotoButton).isEnabled());
            assertFalse(host.findViewById(R.id.cameraAction).isEnabled());
            session.page = null;
            session.state.setValue(ScanSession.State.PHOTO);
            assertEquals(View.GONE, host.findViewById(R.id.savePage).getVisibility());
        }
    }
}
