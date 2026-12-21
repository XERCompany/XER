package com.xer.qrcodevision;

import android.Manifest;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.text.TextUtils;
import android.view.View;
import android.widget.ImageView;
import android.widget.TextView;
import android.widget.Toast;

import androidx.activity.result.ActivityResultLauncher;
import androidx.activity.result.contract.ActivityResultContracts;
import androidx.appcompat.app.AppCompatActivity;
import androidx.core.content.ContextCompat;
import androidx.lifecycle.ViewModelProvider;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.button.MaterialButtonToggleGroup;
import com.google.android.material.chip.Chip;
import com.google.android.material.chip.ChipGroup;
import com.google.android.material.materialswitch.MaterialSwitch;

import java.io.File;

/** Connects the scanner tab to CameraX and the retained still-image session. */
final class ScanController implements ScanCamera.Listener {
    private final AppCompatActivity host;
    private final ScanCamera camera;
    private final ScanSession session;
    private final ActivityResultLauncher<String> permission;
    private final MaterialButtonToggleGroup modes, filters;
    private final MaterialButton action, torch;
    private final MaterialSwitch auto;
    private final TextView badge, status, guide, result, info;
    private final QrOverlayView overlay;
    private final ImageView photo;
    private final ChipGroup chips;
    private boolean visible;
    private boolean resumed;
    private boolean ready;
    private boolean capturing;
    private boolean canCapture;
    private ScanFrame detected;
    private ScanFrame current;
    private int selected;

    ScanController(AppCompatActivity host) {
        this.host = host;
        session = new ViewModelProvider(host).get(ScanSession.class);
        camera = new ScanCamera(host, this);
        overlay = host.findViewById(R.id.qrOverlay);
        photo = host.findViewById(R.id.photoView);
        badge = host.findViewById(R.id.sourceBadge);
        status = host.findViewById(R.id.statusText);
        guide = host.findViewById(R.id.guide);
        result = host.findViewById(R.id.resultText);
        info = host.findViewById(R.id.codeInfo);
        chips = host.findViewById(R.id.codeChips);
        modes = host.findViewById(R.id.scanModes);
        filters = host.findViewById(R.id.pageModes);
        action = host.findViewById(R.id.cameraAction);
        torch = host.findViewById(R.id.torchButton);
        auto = host.findViewById(R.id.autoCapture);
        View finder = host.findViewById(R.id.viewfinder);
        int screen = host.getResources().getConfiguration().screenHeightDp;
        float density = host.getResources().getDisplayMetrics().density;
        finder.getLayoutParams().height = Math.round(Math.max(192, Math.min(440, screen * 0.41f)) * density);

        permission = host.registerForActivityResult(new ActivityResultContracts.RequestPermission(),
                granted -> refresh());
        var picker = host.registerForActivityResult(new ActivityResultContracts.GetContent(), uri -> {
            if (uri != null) session.read(uri, null);
        });
        var save = host.registerForActivityResult(new ActivityResultContracts.CreateDocument("image/png"), uri -> {
            if (uri != null) session.save(uri);
        });
        host.findViewById(R.id.pickPhotoButton).setOnClickListener(v -> picker.launch("image/*"));
        host.findViewById(R.id.savePage).setOnClickListener(v -> save.launch("xer_document.png"));
        action.setOnClickListener(v -> {
            if (!live()) session.live();
            else if (!permitted()) permission.launch(Manifest.permission.CAMERA);
            else if (!ready) refresh();
            else capture();
        });
        torch.setOnClickListener(v -> camera.torch(torch.isChecked()));
        auto.setChecked(session.auto);
        auto.setOnCheckedChangeListener((button, checked) -> {
            session.auto = checked;
            if (ready) camera.watch(session.document);
        });
        modes.check(session.document ? R.id.documentMode : R.id.codesMode);
        modes.addOnButtonCheckedListener((group, id, checked) -> {
            if (!checked) return;
            session.document = id == R.id.documentMode;
            if (session.document && session.frame != null && session.frame.page != null && session.page == null) {
                session.filter(session.mode);
            } else {
                refresh();
            }
        });
        filters.check(filters.getChildAt(session.mode).getId());
        filters.addOnButtonCheckedListener((group, id, checked) -> {
            if (checked) session.filter(group.indexOfChild(group.findViewById(id)));
        });
        host.findViewById(R.id.copyButton).setOnClickListener(v -> {
            if (detected == null) return;
            ClipboardManager clipboard = host.getSystemService(ClipboardManager.class);
            clipboard.setPrimaryClip(ClipData.newPlainText("XER", code().text));
            Toast.makeText(host, R.string.copied, Toast.LENGTH_SHORT).show();
        });
        host.findViewById(R.id.openButton).setOnClickListener(v -> {
            if (detected != null && code().isWebLink()) launch(new Intent(Intent.ACTION_VIEW, Uri.parse(code().text)));
        });
        host.findViewById(R.id.shareButton).setOnClickListener(v -> {
            if (detected == null) return;
            Intent share = new Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, code().text);
            launch(Intent.createChooser(share, null));
        });
        session.state.observe(host, state -> refresh());
    }

    private void launch(Intent intent) {
        try {
            host.startActivity(intent);
        } catch (RuntimeException error) {
            Toast.makeText(host, R.string.action_failed, Toast.LENGTH_SHORT).show();
        }
    }

    void setVisible(boolean visible) {
        this.visible = visible;
        refresh();
    }

    void setResumed(boolean resumed) {
        this.resumed = resumed;
        refresh();
    }

    void close() {
        camera.close();
    }

    private boolean live() {
        return session.state.getValue() == ScanSession.State.LIVE;
    }

    private boolean permitted() {
        return ContextCompat.checkSelfPermission(host, Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED;
    }

    private void show(int id, boolean show) {
        host.findViewById(id).setVisibility(show ? View.VISIBLE : View.GONE);
    }

    private void busy(boolean busy) {
        show(R.id.scanProgress, busy);
        host.findViewById(R.id.pickPhotoButton).setEnabled(!busy);
        action.setEnabled(!busy);
        auto.setEnabled(!busy);
        torch.setEnabled(!busy);
        for (int i = 0; i < modes.getChildCount(); i++) modes.getChildAt(i).setEnabled(!busy);
        for (int i = 0; i < filters.getChildCount(); i++) filters.getChildAt(i).setEnabled(!busy);
        host.findViewById(R.id.savePage).setEnabled(!busy);
    }

    private void refresh() {
        camera.stop();
        ready = canCapture = capturing = false;
        if (!visible || !resumed) return;
        torch.setChecked(false);
        show(R.id.torchButton, false);
        show(R.id.autoCapture, false);
        show(R.id.previewView, live());
        show(R.id.photoView, !live());
        show(R.id.resultPanel, !session.document);
        boolean processing = session.busy();
        boolean hasPhoto = !processing && session.frame != null;
        boolean page = session.document && hasPhoto && session.page != null;
        show(R.id.pageModes, session.document && hasPhoto && session.frame.page != null);
        show(R.id.savePage, page);
        busy(processing);
        overlay.clear();
        photo.setImageBitmap(page ? session.page : processing ? null : session.photo);
        current = null;
        detected = null;
        renderSelection();
        action.setText(R.string.camera);
        badge.setText(R.string.paused);
        guide.setVisibility(page ? View.GONE : View.VISIBLE);
        if (processing) {
            status.setText(R.string.processing);
            guide.setText(R.string.processing);
        } else if (live()) {
            if (!permitted()) {
                guide.setText(R.string.permission);
                status.setText(R.string.permission);
                if (!session.permissionRequested) {
                    session.permissionRequested = true;
                    permission.launch(Manifest.permission.CAMERA);
                }
                return;
            }
            status.setText(R.string.starting);
            guide.setText(R.string.starting);
            action.setEnabled(false);
            camera.start(session.document);
        } else if (hasPhoto) {
            badge.setText(R.string.photo);
            if (page) {
                String size = host.getString(R.string.page_ready, session.page.getWidth(), session.page.getHeight());
                status.setText(size);
            } else {
                onFrame(session.frame);
            }
            if (session.message != 0) {
                Toast.makeText(host, session.message, Toast.LENGTH_SHORT).show();
                session.message = 0;
            }
        } else {
            guide.setText(R.string.read_failed);
            status.setText(R.string.read_failed);
        }
    }

    @Override
    public void onReady(boolean canCapture, boolean hasFlash) {
        ready = true;
        this.canCapture = canCapture;
        badge.setText(R.string.live);
        action.setText(R.string.capture);
        action.setEnabled(canCapture);
        show(R.id.torchButton, hasFlash);
        show(R.id.autoCapture, canCapture && session.document);
        status.setText(session.document ? R.string.live_document : R.string.live_codes);
        guide.setText(session.document ? R.string.live_document : R.string.scan_tip);
    }

    @Override
    public void onCameraError(int message) {
        camera.stop();
        ready = canCapture = capturing = false;
        busy(false);
        overlay.clear();
        badge.setText(R.string.paused);
        action.setText(R.string.retry);
        show(R.id.torchButton, false);
        show(R.id.autoCapture, false);
        status.setText(message);
        guide.setVisibility(View.VISIBLE);
        guide.setText(message);
    }

    private void capture() {
        if (!canCapture || capturing) return;
        capturing = true;
        busy(true);
        guide.setText(R.string.processing);
        camera.takePhoto();
    }

    @Override
    public void onCaptured(File file) {
        camera.stop();
        session.read(null, file);
    }

    @Override
    public void onFrame(ScanFrame frame) {
        current = frame;
        boolean live = live();
        boolean document = session.document;
        int advice = switch (frame.hint) {
            case DARK -> R.string.dark;
            case BRIGHT -> R.string.bright;
            case CONTRAST -> R.string.contrast;
            case BLUR -> R.string.blur;
            case NONE -> document ? R.string.live_document : R.string.scan_tip;
        };
        guide.setVisibility(View.VISIBLE);
        if (document) {
            overlay.show(frame, true, !live, 0);
            if (frame.page == null) {
                status.setText(live ? R.string.live_document : R.string.no_page);
                guide.setText(live ? advice : R.string.no_page);
            } else {
                status.setText(host.getString(R.string.page_confidence, frame.confidence));
                if (!live) guide.setText(R.string.page_failed);
                else if (!canCapture) guide.setText(R.string.no_capture);
                else guide.setText(frame.hint == ScanFrame.Hint.NONE ? R.string.hold : advice);
                if (live && session.auto && frame.shouldCapture) capture();
            }
        } else if (!frame.codes.isEmpty()) {
            selected = live ? frame.selectionAfter(detected, selected) : Math.min(session.selection, frame.codes.size() - 1);
            detected = frame;
            status.setText(host.getString(R.string.code_count, frame.codes.size()));
            guide.setVisibility(live && canCapture ? View.VISIBLE : View.GONE);
            guide.setText(R.string.capture_tip);
            renderSelection();
        } else {
            overlay.clear();
            status.setText(!live ? R.string.no_codes : detected == null ? R.string.live_codes : R.string.last_result);
            guide.setText(live ? advice : R.string.no_codes);
            if (!live) result.setText(R.string.no_codes);
        }
    }

    private ScanFrame.Code code() {
        return detected.codes.get(selected);
    }

    private void renderSelection() {
        int count = detected == null ? 0 : detected.codes.size();
        show(R.id.codeList, count > 1);
        show(R.id.codeActions, count > 0);
        if (count == 0) {
            info.setText(R.string.formats);
            result.setText(R.string.scan_tip);
            return;
        }
        if (current == detected) overlay.show(detected, false, !live(), selected);
        if (count > 1) {
            if (chips.getChildCount() != count) {
                chips.removeAllViews();
                for (int i = 0; i < count; ++i) {
                    final int index = i;
                    Chip chip = new Chip(host);
                    chip.setCheckable(true);
                    chip.setOnClickListener(v -> {
                        if (detected == null || index >= detected.codes.size()) return;
                        selected = index;
                        if (!live()) session.selection = index;
                        renderSelection();
                    });
                    chips.addView(chip);
                }
            }
            for (int i = 0; i < count; i++) {
                Chip chip = (Chip) chips.getChildAt(i);
                String label = (i + 1) + " · " + detected.codes.get(i).format;
                if (!TextUtils.equals(label, chip.getText())) chip.setText(label);
            }
            chips.check(chips.getChildAt(selected).getId());
        }
        ScanFrame.Code code = code();
        String label = code.format;
        if (code.version > 0) label += " · v" + code.version + " · " + code.correction;
        if (code.inverted) label += " · " + host.getString(R.string.inverted);
        if (code.mirrored) label += " · " + host.getString(R.string.mirrored);
        info.setText(label);
        if (!TextUtils.equals(result.getText(), code.text)) result.setText(code.text);
        show(R.id.openButton, code.isWebLink());
    }
}
