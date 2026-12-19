package com.xer.qrcodevision;

import android.Manifest;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.BitmapFactory;
import android.net.Uri;
import android.os.Bundle;
import android.util.Size;
import android.view.View;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.Spinner;
import android.widget.TextView;
import android.widget.Toast;

import androidx.activity.result.ActivityResultLauncher;
import androidx.activity.result.contract.ActivityResultContracts;
import androidx.annotation.NonNull;
import androidx.appcompat.app.AppCompatActivity;
import androidx.camera.core.CameraSelector;
import androidx.camera.core.ImageAnalysis;
import androidx.camera.core.ImageProxy;
import androidx.camera.core.Preview;
import androidx.camera.lifecycle.ProcessCameraProvider;
import androidx.camera.view.PreviewView;
import androidx.core.content.ContextCompat;

import com.google.android.material.button.MaterialButton;
import com.google.common.util.concurrent.ListenableFuture;
import com.xer.nativesdk.XerVision;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.util.Locale;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;

public final class MainActivity extends AppCompatActivity {
    private PreviewView previewView;
    private QrOverlayView overlayView;
    private TextView statusText;
    private TextView resultText;
    private TextView generatedPathText;
    private EditText qrInput;
    private EditText versionInput;
    private EditText scaleInput;
    private EditText quietInput;
    private EditText foregroundInput;
    private EditText backgroundInput;
    private Spinner ecSpinner;
    private CheckBox invertColors;
    private LinearLayout advancedPanel;
    private ImageView generatedImage;
    private MaterialButton copyButton;
    private MaterialButton openButton;
    private MaterialButton saveButton;

    private ExecutorService cameraExecutor;
    private ExecutorService ioExecutor;
    private final AtomicBoolean scanInFlight = new AtomicBoolean(false);
    private long lastScanAt;
    private String lastResultText = "";
    private String lastGeneratedPath;
    private byte[] scanBuffer;

    private ActivityResultLauncher<String> cameraPermissionLauncher;
    private ActivityResultLauncher<String> photoPickerLauncher;
    private ActivityResultLauncher<String> saveQrLauncher;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(R.layout.activity_main);

        previewView = findViewById(R.id.previewView);
        overlayView = findViewById(R.id.qrOverlay);
        statusText = findViewById(R.id.statusText);
        resultText = findViewById(R.id.resultText);
        generatedPathText = findViewById(R.id.generatedPathText);
        qrInput = findViewById(R.id.qrInput);
        versionInput = findViewById(R.id.versionInput);
        scaleInput = findViewById(R.id.scaleInput);
        quietInput = findViewById(R.id.quietInput);
        foregroundInput = findViewById(R.id.foregroundInput);
        backgroundInput = findViewById(R.id.backgroundInput);
        ecSpinner = findViewById(R.id.ecSpinner);
        invertColors = findViewById(R.id.invertColors);
        advancedPanel = findViewById(R.id.advancedPanel);
        generatedImage = findViewById(R.id.generatedImage);
        ecSpinner.setSelection(1);
        copyButton = findViewById(R.id.copyButton);
        openButton = findViewById(R.id.openButton);
        saveButton = findViewById(R.id.saveQrButton);

        cameraExecutor = Executors.newSingleThreadExecutor();
        ioExecutor = Executors.newSingleThreadExecutor();
        registerLaunchers();
        wireButtons();

        if (ContextCompat.checkSelfPermission(this, Manifest.permission.CAMERA)
                == PackageManager.PERMISSION_GRANTED) {
            startCamera();
        } else {
            setStatus("Camera permission required");
            cameraPermissionLauncher.launch(Manifest.permission.CAMERA);
        }
    }

    private void registerLaunchers() {
        cameraPermissionLauncher = registerForActivityResult(
                new ActivityResultContracts.RequestPermission(), granted -> {
                    if (granted) {
                        startCamera();
                    } else {
                        setStatus("Camera permission denied — photo scanning still works");
                    }
                });
        photoPickerLauncher = registerForActivityResult(
                new ActivityResultContracts.GetContent(), uri -> {
                    if (uri != null) scanPhoto(uri);
                });
        saveQrLauncher = registerForActivityResult(
                new ActivityResultContracts.CreateDocument("image/png"), uri -> {
                    if (uri != null) saveGeneratedQr(uri);
                });
    }

    private void wireButtons() {
        findViewById(R.id.pickPhotoButton).setOnClickListener(v -> photoPickerLauncher.launch("image/*"));
        findViewById(R.id.generateButton).setOnClickListener(v -> generateQr());
        findViewById(R.id.advancedToggle).setOnClickListener(v -> {
            final boolean show = advancedPanel.getVisibility() != View.VISIBLE;
            advancedPanel.setVisibility(show ? View.VISIBLE : View.GONE);
        });
        copyButton.setOnClickListener(v -> copyResult());
        openButton.setOnClickListener(v -> openResult());
        saveButton.setOnClickListener(v -> {
            if (lastGeneratedPath != null) saveQrLauncher.launch("xer_qrcode.png");
        });
    }

    private void startCamera() {
        final ListenableFuture<ProcessCameraProvider> providerFuture = ProcessCameraProvider.getInstance(this);
        providerFuture.addListener(() -> {
            try {
                final ProcessCameraProvider provider = providerFuture.get();
                final Preview preview = new Preview.Builder().build();
                preview.setSurfaceProvider(previewView.getSurfaceProvider());

                final ImageAnalysis analysis = new ImageAnalysis.Builder()
                        .setTargetResolution(new Size(1280, 720))
                        .setBackpressureStrategy(ImageAnalysis.STRATEGY_KEEP_ONLY_LATEST)
                        .build();
                analysis.setAnalyzer(cameraExecutor, this::analyzeFrame);

                provider.unbindAll();
                provider.bindToLifecycle(this, CameraSelector.DEFAULT_BACK_CAMERA, preview, analysis);
                setStatus("Scanning — point camera at a QR code");
            } catch (ExecutionException | InterruptedException | IllegalArgumentException error) {
                setStatus("Camera start failed: " + error.getMessage());
            }
        }, ContextCompat.getMainExecutor(this));
    }

    private void analyzeFrame(@NonNull ImageProxy image) {
        final long now = System.currentTimeMillis();
        if (scanInFlight.get() || now - lastScanAt < 120) {
            image.close();
            return;
        }
        lastScanAt = now;
        scanInFlight.set(true);
        try {
            final int width = image.getWidth();
            final int height = image.getHeight();
            final int rotation = image.getImageInfo().getRotationDegrees();
            final byte[] gray = copyYPlane(image);
            final JSONObject result = XerVision.scanGray(gray, width, height);
            runOnUiThread(() -> handleCameraResult(result, width, height, rotation));
        } catch (Exception error) {
            final String message = error.getMessage();
            runOnUiThread(() -> setStatus("Vision error: " + message));
        } finally {
            image.close();
            scanInFlight.set(false);
        }
    }

    private byte[] copyYPlane(ImageProxy image) {
        final int width = image.getWidth();
        final int height = image.getHeight();
        final ImageProxy.PlaneProxy plane = image.getPlanes()[0];
        final ByteBuffer buffer = plane.getBuffer();
        final int rowStride = plane.getRowStride();
        final int pixelStride = plane.getPixelStride();
        if (scanBuffer == null || scanBuffer.length != width * height) {
            scanBuffer = new byte[width * height];
        }
        final byte[] out = scanBuffer;
        if (pixelStride == 1) {
            for (int row = 0; row < height; ++row) {
                buffer.position(row * rowStride);
                buffer.get(out, row * width, width);
            }
        } else {
            for (int row = 0; row < height; ++row) {
                int inputOffset = row * rowStride;
                for (int col = 0; col < width; ++col) {
                    out[row * width + col] = buffer.get(inputOffset);
                    inputOffset += pixelStride;
                }
            }
        }
        return out;
    }

    private void handleCameraResult(JSONObject result, int width, int height, int rotation) {
        if (!result.optBoolean("valid", false)) return;
        final String text = result.optString("text", "");
        final JSONArray corners = result.optJSONArray("corners");
        if (corners != null && corners.length() >= 4) {
            final float[] viewPoints = mapCornersToView(corners, width, height, rotation);
            if (viewPoints != null) overlayView.setQr(viewPoints);
        }
        showResult(text, "QR detected");
    }

    private float[] mapCornersToView(JSONArray corners, int width, int height, int rotation) {
        final float[] out = new float[8];
        final boolean swap = rotation == 90 || rotation == 270;
        final int frameWidth = swap ? height : width;
        final int frameHeight = swap ? width : height;
        for (int i = 0; i < 4; ++i) {
            final JSONArray point = corners.optJSONArray(i);
            if (point == null) return null;
            final float x = (float) point.optDouble(0, 0.0);
            final float y = (float) point.optDouble(1, 0.0);
            final float uprightX;
            final float uprightY;
            switch (rotation) {
                case 90:
                    uprightX = height - y;
                    uprightY = x;
                    break;
                case 180:
                    uprightX = width - x;
                    uprightY = height - y;
                    break;
                case 270:
                    uprightX = y;
                    uprightY = width - x;
                    break;
                default:
                    uprightX = x;
                    uprightY = y;
                    break;
            }
            out[i * 2] = uprightX;
            out[i * 2 + 1] = uprightY;
        }

        final int viewWidth = previewView.getWidth();
        final int viewHeight = previewView.getHeight();
        if (viewWidth <= 0 || viewHeight <= 0 || frameWidth <= 0 || frameHeight <= 0) return null;
        final float scale = Math.max(viewWidth / (float) frameWidth, viewHeight / (float) frameHeight);
        final float dx = (viewWidth - frameWidth * scale) * 0.5f;
        final float dy = (viewHeight - frameHeight * scale) * 0.5f;
        for (int i = 0; i < 4; ++i) {
            out[i * 2] = out[i * 2] * scale + dx;
            out[i * 2 + 1] = out[i * 2 + 1] * scale + dy;
        }
        return out;
    }

    private void scanPhoto(Uri uri) {
        setStatus("Decoding photo through src/image…");
        ioExecutor.execute(() -> {
            try {
                final File copied = copyUriToCache(uri);
                final JSONObject result = XerVision.decodeQr(copied.getAbsolutePath());
                runOnUiThread(() -> {
                    if (result.optBoolean("valid", false)) {
                        showResult(result.optString("text", ""), "Photo QR decoded");
                    } else {
                        setStatus("No QR code found in photo");
                    }
                });
            } catch (Exception error) {
                runOnUiThread(() -> setStatus("Photo decode failed: " + error.getMessage()));
            }
        });
    }

    private File copyUriToCache(Uri uri) throws IOException {
        final String mime = getContentResolver().getType(uri);
        final String extension;
        if ("image/png".equals(mime)) extension = ".png";
        else if ("image/webp".equals(mime)) extension = ".webp";
        else if ("image/gif".equals(mime)) extension = ".gif";
        else extension = ".jpg";
        final File output = new File(getCacheDir(), "xer_scan_photo" + extension);
        try (InputStream input = getContentResolver().openInputStream(uri);
             OutputStream out = new FileOutputStream(output)) {
            if (input == null) throw new IOException("cannot open selected image");
            final byte[] buffer = new byte[64 * 1024];
            int read;
            while ((read = input.read(buffer)) != -1) out.write(buffer, 0, read);
        }
        return output;
    }

    private void generateQr() {
        final String text = qrInput.getText().toString().trim();
        if (text.isEmpty()) {
            setStatus("Enter text to create a QR code");
            return;
        }
        final String[] ecLevels = {"L", "M", "Q", "H"};
        final String ecLevel = ecLevels[Math.max(0, Math.min(3, ecSpinner.getSelectedItemPosition()))];
        final int version = readInt(versionInput, 0, 0, 40);
        final int scale = readInt(scaleInput, 8, 1, 32);
        final int quiet = readInt(quietInput, 4, 0, 16);
        final String foreground = foregroundInput.getText().toString().trim();
        final String background = backgroundInput.getText().toString().trim();
        final boolean invert = invertColors.isChecked();
        setStatus("Creating QR code…");
        ioExecutor.execute(() -> {
            try {
                final File output = new File(getCacheDir(), "xer_qrcode.png");
                final JSONObject result = XerVision.encodeQr(text, output.getAbsolutePath(), ecLevel,
                        version, scale, quiet, foreground, background, invert);
                runOnUiThread(() -> {
                    lastGeneratedPath = output.getAbsolutePath();
                    generatedImage.setImageBitmap(BitmapFactory.decodeFile(output.getAbsolutePath()));
                    generatedPathText.setText(String.format(Locale.US,
                            "%s · version %d · scale %d · quiet %d · %d×%d px",
                            ecLevel, result.optInt("version"), result.optInt("scale"),
                            result.optInt("quiet"), result.optInt("width"), result.optInt("height")));
                    saveButton.setEnabled(true);
                    setStatus("QR created through XER MVE + src/image");
                });
            } catch (Exception error) {
                runOnUiThread(() -> setStatus("QR create failed: " + error.getMessage()));
            }
        });
    }

    private int readInt(EditText input, int fallback, int min, int max) {
        try {
            final int value = Integer.parseInt(input.getText().toString().trim());
            return Math.max(min, Math.min(max, value));
        } catch (NumberFormatException error) {
            input.setText(String.valueOf(fallback));
            return fallback;
        }
    }

    private void saveGeneratedQr(Uri uri) {
        if (lastGeneratedPath == null) return;
        ioExecutor.execute(() -> {
            try (InputStream input = new java.io.FileInputStream(lastGeneratedPath);
                 OutputStream output = getContentResolver().openOutputStream(uri)) {
                if (output == null) throw new IOException("cannot open destination");
                final byte[] buffer = new byte[64 * 1024];
                int read;
                while ((read = input.read(buffer)) != -1) output.write(buffer, 0, read);
                runOnUiThread(() -> setStatus("QR PNG saved"));
            } catch (Exception error) {
                runOnUiThread(() -> setStatus("Save failed: " + error.getMessage()));
            }
        });
    }

    private void showResult(String text, String status) {
        if (text == null || text.isEmpty()) return;
        if (!text.equals(lastResultText)) {
            lastResultText = text;
            resultText.setText(text);
        }
        copyButton.setEnabled(true);
        openButton.setEnabled(text.startsWith("http://") || text.startsWith("https://"));
        setStatus(status);
    }

    private void copyResult() {
        if (lastResultText.isEmpty()) return;
        final ClipboardManager clipboard = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
        clipboard.setPrimaryClip(ClipData.newPlainText("QR result", lastResultText));
        Toast.makeText(this, "QR text copied", Toast.LENGTH_SHORT).show();
    }

    private void openResult() {
        if (lastResultText.isEmpty()) return;
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(lastResultText)));
        } catch (Exception error) {
            setStatus("Cannot open result: " + error.getMessage());
        }
    }

    private void setStatus(String text) {
        statusText.setText(text);
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        if (cameraExecutor != null) cameraExecutor.shutdown();
        if (ioExecutor != null) ioExecutor.shutdown();
    }
}
