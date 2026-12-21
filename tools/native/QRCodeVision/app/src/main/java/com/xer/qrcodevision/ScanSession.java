package com.xer.qrcodevision;

import android.app.Application;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Matrix;
import android.net.Uri;

import androidx.annotation.NonNull;
import androidx.exifinterface.media.ExifInterface;
import androidx.lifecycle.AndroidViewModel;
import androidx.lifecycle.MutableLiveData;

import com.xer.nativesdk.XerVision;

import org.json.JSONObject;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.UUID;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Owns one private photo and its rectified page across configuration changes. */
public final class ScanSession extends AndroidViewModel {
    enum State { LIVE, READING, PHOTO, RENDERING, SAVING, ERROR }

    static final String[] MODES = {"color", "gray", "binary"};
    final MutableLiveData<State> state = new MutableLiveData<>(State.LIVE);
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private final File source;
    private final File output;
    boolean document;
    boolean auto;
    boolean permissionRequested;
    int mode;
    int selection;
    int message;
    ScanFrame frame;
    Bitmap photo;
    Bitmap page;

    public ScanSession(@NonNull Application app) {
        super(app);
        String name = "mve_" + UUID.randomUUID();
        source = new File(app.getCacheDir(), name + ".png");
        output = new File(app.getCacheDir(), name + "_page.png");
    }

    boolean busy() {
        State current = state.getValue();
        return current == State.READING || current == State.RENDERING || current == State.SAVING;
    }

    void live() {
        if (busy()) return;
        frame = null;
        photo = null;
        page = null;
        message = 0;
        selection = 0;
        worker.execute(this::clean);
        state.setValue(State.LIVE);
    }

    void read(Uri uri, File capture) {
        if (busy()) return;
        selection = 0;
        message = 0;
        frame = null;
        photo = null;
        page = null;
        state.setValue(State.READING);
        worker.execute(() -> {
            File raw = capture;
            try {
                clean();
                if (raw == null) {
                    raw = File.createTempFile("mve_import_", ".img", getApplication().getCacheDir());
                    try (InputStream in = getApplication().getContentResolver().openInputStream(uri);
                         OutputStream out = new FileOutputStream(raw)) {
                        copy(in, out, 48 * 1024 * 1024);
                    }
                }
                photo = normalize(raw, source);
                frame = new ScanFrame(XerVision.analyzePhoto(source.getPath()), 0);
                if (document && frame.page != null) renderPage();
                else state.postValue(State.PHOTO);
            } catch (Exception error) {
                photo = null;
                frame = null;
                clean();
                state.postValue(State.ERROR);
            } finally {
                if (raw != null) raw.delete();
            }
        });
    }

    void filter(int index) {
        if (busy()) return;
        mode = index;
        if (frame == null || frame.page == null || !document) return;
        message = 0;
        page = null;
        state.setValue(State.RENDERING);
        worker.execute(this::renderPage);
    }

    private void renderPage() {
        try {
            JSONObject result = XerVision.scanDocument(source.getPath(), output.getPath(), MODES[mode]);
            if (!result.optBoolean("valid")) throw new IOException("Missing page");
            page = decode(output, 2048);
        } catch (Exception error) {
            message = R.string.page_failed;
            page = null;
        }
        state.postValue(State.PHOTO);
    }

    void save(Uri destination) {
        if (busy() || page == null) return;
        state.setValue(State.SAVING);
        worker.execute(() -> {
            try (InputStream in = new FileInputStream(output);
                 OutputStream out = getApplication().getContentResolver().openOutputStream(destination, "wt")) {
                copy(in, out, Long.MAX_VALUE);
                message = R.string.page_saved;
            } catch (Exception error) {
                message = R.string.save_failed;
            }
            state.postValue(State.PHOTO);
        });
    }

    static void copy(InputStream in, OutputStream out, long limit) throws IOException {
        if (in == null || out == null) throw new IOException("Unable to open image");
        byte[] buffer = new byte[64 * 1024];
        int read;
        while ((read = in.read(buffer)) != -1) {
            limit -= read;
            if (limit < 0) throw new IOException("Image is too large");
            out.write(buffer, 0, read);
        }
    }

    static Bitmap decode(File file, int maxSide) throws IOException {
        BitmapFactory.Options options = new BitmapFactory.Options();
        options.inJustDecodeBounds = true;
        BitmapFactory.decodeFile(file.getPath(), options);
        int side = Math.max(options.outWidth, options.outHeight);
        if (side < 1 || side > 65535) throw new IOException("Invalid image dimensions");
        options.inSampleSize = 1;
        while (side > maxSide * options.inSampleSize) options.inSampleSize *= 2;
        options.inJustDecodeBounds = false;
        Bitmap bitmap = BitmapFactory.decodeFile(file.getPath(), options);
        if (bitmap == null) throw new IOException("Cannot decode image");
        return bitmap;
    }

    // Apply EXIF rotation and reflection once so MVE, the overlay and the export agree.
    private static Bitmap normalize(File raw, File source) throws IOException {
        Bitmap bitmap = decode(raw, 2048);
        ExifInterface exif = new ExifInterface(raw);
        Matrix transform = new Matrix();
        if (exif.isFlipped()) transform.postScale(-1, 1);
        transform.postRotate(exif.getRotationDegrees());
        Bitmap upright = Bitmap.createBitmap(bitmap, 0, 0, bitmap.getWidth(), bitmap.getHeight(), transform, true);
        if (bitmap != upright) bitmap.recycle();
        try (OutputStream stream = new FileOutputStream(source)) {
            if (!upright.compress(Bitmap.CompressFormat.PNG, 100, stream)) throw new IOException("PNG failed");
        }
        return upright;
    }

    private void clean() {
        source.delete();
        output.delete();
    }

    @Override
    protected void onCleared() {
        worker.execute(this::clean);
        worker.shutdown();
    }
}
