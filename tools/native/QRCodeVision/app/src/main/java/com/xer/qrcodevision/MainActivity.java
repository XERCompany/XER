package com.xer.qrcodevision;

import android.Manifest;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.BitmapFactory;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Bundle;
import android.util.Log;
import android.util.Size;
import android.view.View;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.ImageView;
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

import com.google.android.material.bottomnavigation.BottomNavigationView;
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
    private BottomNavigationView bottomTabs;
    private View pageScan;
    private View pageCreate;
    private View pageStyle;

    private TextView statusText;
    private TextView resultText;
    private TextView generatedPathText;
    private TextView logoPathText;
    private TextView backdropPathText;
    private EditText qrInput;
    private EditText versionInput;
    private EditText scaleInput;
    private EditText quietInput;
    private TextView foregroundColorHex;
    private TextView backgroundColorHex;
    private TextView gradientColorHex;
    private View foregroundColorSwatch;
    private View backgroundColorSwatch;
    private View gradientColorSwatch;
    private EditText logoFractionInput;
    private EditText backdropLightenInput;
    private EditText qualityInput;
    private Spinner ecSpinner;
    private Spinner styleSpinner;
    private CheckBox invertColors;
    private CheckBox useGradient;
    private CheckBox circularFinders;
    private ImageView generatedImage;
    private MaterialButton copyButton;
    private MaterialButton openButton;
    private MaterialButton saveButton;

    private ExecutorService cameraExecutor;
    private ExecutorService ioExecutor;
    private final AtomicBoolean scanInFlight = new AtomicBoolean(false);
    private long lastScanAt;
    private int scanMisses;
    private volatile boolean photoResultPinned;
    private String lastResultText = "";
    private String lastGeneratedPath;
    private String logoPath = "";
    private String backdropPath = "";
    private int foregroundColor = 0xFF000000;
    private int backgroundColor = 0xFFFFFFFF;
    private int gradientColor = 0xFF7C3AED;
    private byte[] scanBuffer;

    private ActivityResultLauncher<String> cameraPermissionLauncher;
    private ActivityResultLauncher<String> photoPickerLauncher;
    private ActivityResultLauncher<String> logoPickerLauncher;
    private ActivityResultLauncher<String> backdropPickerLauncher;
    private ActivityResultLauncher<String> saveQrLauncher;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(R.layout.activity_main);

        previewView = findViewById(R.id.previewView);
        overlayView = findViewById(R.id.qrOverlay);
        bottomTabs = findViewById(R.id.bottomTabs);
        pageScan = findViewById(R.id.pageScan);
        pageCreate = findViewById(R.id.pageCreate);
        pageStyle = findViewById(R.id.pageStyle);
        statusText = findViewById(R.id.statusText);
        resultText = findViewById(R.id.resultText);
        generatedPathText = findViewById(R.id.generatedPathText);
        logoPathText = findViewById(R.id.logoPathText);
        backdropPathText = findViewById(R.id.backdropPathText);
        qrInput = findViewById(R.id.qrInput);
        versionInput = findViewById(R.id.versionInput);
        scaleInput = findViewById(R.id.scaleInput);
        quietInput = findViewById(R.id.quietInput);
        foregroundColorHex = findViewById(R.id.foregroundColorHex);
        backgroundColorHex = findViewById(R.id.backgroundColorHex);
        gradientColorHex = findViewById(R.id.gradientColorHex);
        foregroundColorSwatch = findViewById(R.id.foregroundColorSwatch);
        backgroundColorSwatch = findViewById(R.id.backgroundColorSwatch);
        gradientColorSwatch = findViewById(R.id.gradientColorSwatch);
        logoFractionInput = findViewById(R.id.logoFractionInput);
        backdropLightenInput = findViewById(R.id.backdropLightenInput);
        qualityInput = findViewById(R.id.qualityInput);
        ecSpinner = findViewById(R.id.ecSpinner);
        styleSpinner = findViewById(R.id.styleSpinner);
        invertColors = findViewById(R.id.invertColors);
        useGradient = findViewById(R.id.useGradient);
        circularFinders = findViewById(R.id.circularFinders);
        generatedImage = findViewById(R.id.generatedImage);
        copyButton = findViewById(R.id.copyButton);
        openButton = findViewById(R.id.openButton);
        saveButton = findViewById(R.id.saveQrButton);
        ecSpinner.setSelection(1);
        styleSpinner.setSelection(1);
        updateColorUi();

        cameraExecutor = Executors.newSingleThreadExecutor();
        ioExecutor = Executors.newSingleThreadExecutor();
        registerLaunchers();
        wireButtons();
        wireTabs();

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
                    if (granted) startCamera();
                    else setStatus("Camera permission denied — photo scanning still works");
                });
        photoPickerLauncher = registerForActivityResult(
                new ActivityResultContracts.GetContent(), uri -> {
                    if (uri != null) scanPhoto(uri);
                });
        logoPickerLauncher = registerForActivityResult(
                new ActivityResultContracts.GetContent(), uri -> {
                    if (uri != null) importStyleImage(uri, true);
                });
        backdropPickerLauncher = registerForActivityResult(
                new ActivityResultContracts.GetContent(), uri -> {
                    if (uri != null) importStyleImage(uri, false);
                });
        saveQrLauncher = registerForActivityResult(
                new ActivityResultContracts.CreateDocument("image/png"), uri -> {
                    if (uri != null) saveGeneratedQr(uri);
                });
    }

    private void wireButtons() {
        findViewById(R.id.pickPhotoButton).setOnClickListener(v -> photoPickerLauncher.launch("image/*"));
        previewView.setOnClickListener(v -> resumeLiveScan());
        findViewById(R.id.generateButton).setOnClickListener(v -> generateQr());
        findViewById(R.id.applyStyleButton).setOnClickListener(v -> {
            generateQr();
            bottomTabs.setSelectedItemId(R.id.tab_create);
        });
        findViewById(R.id.foregroundColorButton).setOnClickListener(v ->
                ColorPickerDialog.show(this, "Foreground color", foregroundColor, color -> {
                    foregroundColor = color;
                    updateColorUi();
                }));
        findViewById(R.id.backgroundColorButton).setOnClickListener(v ->
                ColorPickerDialog.show(this, "Background color", backgroundColor, color -> {
                    backgroundColor = color;
                    updateColorUi();
                }));
        findViewById(R.id.gradientColorButton).setOnClickListener(v ->
                ColorPickerDialog.show(this, "Gradient end color", gradientColor, color -> {
                    gradientColor = color;
                    updateColorUi();
                }));
        findViewById(R.id.logoPickButton).setOnClickListener(v -> logoPickerLauncher.launch("image/*"));
        findViewById(R.id.backdropPickButton).setOnClickListener(v -> backdropPickerLauncher.launch("image/*"));
        findViewById(R.id.logoClearButton).setOnClickListener(v -> {
            logoPath = "";
            logoPathText.setText("No logo selected");
        });
        findViewById(R.id.backdropClearButton).setOnClickListener(v -> {
            backdropPath = "";
            backdropPathText.setText("No backdrop selected");
        });
        copyButton.setOnClickListener(v -> copyResult());
        openButton.setOnClickListener(v -> openResult());
        saveButton.setOnClickListener(v -> {
            if (lastGeneratedPath != null) saveQrLauncher.launch("xer_qrcode.png");
        });
    }

    private void wireTabs() {
        bottomTabs.setOnItemSelectedListener(item -> {
            final int id = item.getItemId();
            pageScan.setVisibility(id == R.id.tab_scan ? View.VISIBLE : View.GONE);
            pageCreate.setVisibility(id == R.id.tab_create ? View.VISIBLE : View.GONE);
            pageStyle.setVisibility(id == R.id.tab_style ? View.VISIBLE : View.GONE);
            if (id == R.id.tab_scan) resumeLiveScan();
            return true;
        });
        bottomTabs.setSelectedItemId(R.id.tab_scan);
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
            if (BuildConfig.DEBUG && !result.optBoolean("valid", false)) {
                Log.d("XERQRVision", "scan miss " + width + "x" + height + " rotation=" + rotation
                        + " error=" + result.optString("error", ""));
            }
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
        if (photoResultPinned) {
            return;
        }
        if (!result.optBoolean("valid", false)) {
            if (++scanMisses >= 8) overlayView.clearQr();
            return;
        }
        scanMisses = 0;
        final String text = result.optString("text", "");
        final JSONArray corners = result.optJSONArray("corners");
        if (corners != null && corners.length() >= 4) {
            if (BuildConfig.DEBUG) {
                Log.d("XERQRVision", "scan hit corners=" + corners
                        + " frame=" + width + "x" + height + " rotation=" + rotation);
            }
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
                    uprightX = height - 1 - y;
                    uprightY = x;
                    break;
                case 180:
                    uprightX = width - 1 - x;
                    uprightY = height - 1 - y;
                    break;
                case 270:
                    uprightX = y;
                    uprightY = width - 1 - x;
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

    private void resumeLiveScan() {
        if (!photoResultPinned) return;
        photoResultPinned = false;
        overlayView.clearQr();
        setStatus("Scanning — point camera at a QR code");
    }

    private void scanPhoto(Uri uri) {
        photoResultPinned = true;
        overlayView.clearQr();
        setStatus("Decoding photo through src/image…");
        ioExecutor.execute(() -> {
            try {
                final File copied = copyUriToCache(uri, "xer_scan_photo");
                final JSONObject result = XerVision.decodeQr(copied.getAbsolutePath());
                runOnUiThread(() -> {
                    if (result.optBoolean("valid", false)) {
                        showResult(result.optString("text", ""), "Photo QR decoded — tap preview for live scan");
                    } else {
                        photoResultPinned = false;
                        setStatus("No QR code found in photo");
                    }
                });
            } catch (Exception error) {
                runOnUiThread(() -> {
                    photoResultPinned = false;
                    setStatus("Photo decode failed: " + error.getMessage());
                });
            }
        });
    }

    private void importStyleImage(Uri uri, boolean logo) {
        final String label = logo ? "logo" : "backdrop";
        setStatus("Importing " + label + "…");
        ioExecutor.execute(() -> {
            try {
                final File copied = copyUriToCache(uri, logo ? "xer_qr_logo" : "xer_qr_backdrop");
                runOnUiThread(() -> {
                    if (logo) {
                        logoPath = copied.getAbsolutePath();
                        logoPathText.setText(copied.getName() + " · ready");
                    } else {
                        backdropPath = copied.getAbsolutePath();
                        backdropPathText.setText(copied.getName() + " · ready");
                    }
                    setStatus("QR " + label + " imported through src/image");
                });
            } catch (Exception error) {
                runOnUiThread(() -> setStatus("Image import failed: " + error.getMessage()));
            }
        });
    }

    private File copyUriToCache(Uri uri, String baseName) throws IOException {
        final String mime = getContentResolver().getType(uri);
        final String extension;
        if ("image/png".equals(mime)) extension = ".png";
        else if ("image/webp".equals(mime)) extension = ".webp";
        else if ("image/gif".equals(mime)) extension = ".gif";
        else extension = ".jpg";
        final File output = new File(getCacheDir(), baseName + extension);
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
        final String[] styles = {"square", "dots", "rounded", "liquid", "rings"};
        final XerVision.QrCreateOptions options = new XerVision.QrCreateOptions();
        options.text = text;
        options.outputPath = new File(getCacheDir(), "xer_qrcode.png").getAbsolutePath();
        options.ecLevel = ecLevels[Math.max(0, Math.min(3, ecSpinner.getSelectedItemPosition()))];
        options.version = readInt(versionInput, 0, 0, 40);
        options.scale = readInt(scaleInput, 8, 1, 32);
        options.quiet = readInt(quietInput, 4, 0, 16);
        options.foreground = formatColor(foregroundColor);
        options.background = formatColor(backgroundColor);
        options.invert = invertColors.isChecked();
        options.style = styles[Math.max(0, Math.min(4, styleSpinner.getSelectedItemPosition()))];
        options.useGradient = useGradient.isChecked();
        options.gradient = formatColor(gradientColor);
        options.circularFinders = circularFinders.isChecked();
        options.logoPath = logoPath;
        options.logoFraction = readDouble(logoFractionInput, 0.22, 0.08, 0.35);
        options.backdropPath = backdropPath;
        options.backdropLighten = readDouble(backdropLightenInput, 0.6, 0.0, 1.0);
        options.quality = readInt(qualityInput, 95, 1, 100);

        setStatus("Creating QR code…");
        ioExecutor.execute(() -> {
            try {
                final JSONObject result = XerVision.encodeQr(options);
                runOnUiThread(() -> {
                    lastGeneratedPath = options.outputPath;
                    generatedImage.setImageBitmap(BitmapFactory.decodeFile(options.outputPath));
                    generatedPathText.setText(String.format(Locale.US,
                            "%s · %s · version %d · %d×%d px",
                            options.ecLevel, options.style, result.optInt("version"),
                            result.optInt("width"), result.optInt("height")));
                    saveButton.setEnabled(true);
                    setStatus("QR created through XER MVE + src/image");
                });
            } catch (Exception error) {
                runOnUiThread(() -> setStatus("QR create failed: " + error.getMessage()));
            }
        });
    }


    private String formatColor(int color) {
        return String.format(Locale.US, "#%06X", color & 0xFFFFFF);
    }

    private void updateColorUi() {
        setSwatch(foregroundColorSwatch, foregroundColorHex, foregroundColor);
        setSwatch(backgroundColorSwatch, backgroundColorHex, backgroundColor);
        setSwatch(gradientColorSwatch, gradientColorHex, gradientColor);
    }

    private void setSwatch(View swatch, TextView hex, int color) {
        final GradientDrawable shape = new GradientDrawable();
        shape.setColor(color);
        shape.setCornerRadius(10 * getResources().getDisplayMetrics().density);
        shape.setStroke(Math.max(1, Math.round(getResources().getDisplayMetrics().density)), 0xFF3F3F46);
        swatch.setBackground(shape);
        hex.setText(formatColor(color));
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

    private double readDouble(EditText input, double fallback, double min, double max) {
        try {
            final double value = Double.parseDouble(input.getText().toString().trim());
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
