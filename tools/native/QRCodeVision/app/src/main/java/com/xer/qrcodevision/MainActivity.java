package com.xer.qrcodevision;

import android.graphics.Bitmap;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Bundle;
import android.view.View;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.ImageView;
import android.widget.Spinner;
import android.widget.TextView;

import androidx.activity.result.ActivityResultLauncher;
import androidx.activity.result.contract.ActivityResultContracts;
import androidx.appcompat.app.AppCompatActivity;

import com.google.android.material.bottomnavigation.BottomNavigationView;
import com.google.android.material.button.MaterialButton;
import com.xer.nativesdk.XerVision;

import org.json.JSONObject;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class MainActivity extends AppCompatActivity {
    private ScanController scanner;
    private BottomNavigationView bottomTabs;
    private View pageScan;
    private View pageCreate;
    private View pageStyle;

    private TextView statusText;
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
    private MaterialButton saveButton;

    private ExecutorService ioExecutor;
    private String lastGeneratedPath;
    private String logoPath = "";
    private String backdropPath = "";
    private int foregroundColor = 0xFF000000;
    private int backgroundColor = 0xFFFFFFFF;
    private int gradientColor = 0xFF7C3AED;

    private ActivityResultLauncher<String> logoPickerLauncher;
    private ActivityResultLauncher<String> backdropPickerLauncher;
    private ActivityResultLauncher<String> saveQrLauncher;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(R.layout.activity_main);

        scanner = new ScanController(this);
        bottomTabs = findViewById(R.id.bottomTabs);
        pageScan = findViewById(R.id.pageScan);
        pageCreate = findViewById(R.id.pageCreate);
        pageStyle = findViewById(R.id.pageStyle);
        statusText = findViewById(R.id.statusText);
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
        saveButton = findViewById(R.id.saveQrButton);
        ecSpinner.setSelection(1);
        styleSpinner.setSelection(1);
        updateColorUi();

        ioExecutor = Executors.newSingleThreadExecutor();
        registerLaunchers();
        wireButtons();
        wireTabs();
    }

    private void registerLaunchers() {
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
        findViewById(R.id.generateButton).setOnClickListener(v -> generateQr());
        findViewById(R.id.applyStyleButton).setOnClickListener(v -> {
            bottomTabs.setSelectedItemId(R.id.tab_create);
            generateQr();
        });
        findViewById(R.id.foregroundColorButton).setOnClickListener(v ->
                ColorPickerDialog.show(this, getString(R.string.foreground), foregroundColor, color -> {
                    foregroundColor = color;
                    updateColorUi();
                }));
        findViewById(R.id.backgroundColorButton).setOnClickListener(v ->
                ColorPickerDialog.show(this, getString(R.string.background), backgroundColor, color -> {
                    backgroundColor = color;
                    updateColorUi();
                }));
        findViewById(R.id.gradientColorButton).setOnClickListener(v ->
                ColorPickerDialog.show(this, getString(R.string.gradient), gradientColor, color -> {
                    gradientColor = color;
                    updateColorUi();
                }));
        findViewById(R.id.logoPickButton).setOnClickListener(v -> logoPickerLauncher.launch("image/*"));
        findViewById(R.id.backdropPickButton).setOnClickListener(v -> backdropPickerLauncher.launch("image/*"));
        findViewById(R.id.logoClearButton).setOnClickListener(v -> {
            logoPath = "";
            logoPathText.setText(getString(R.string.no_logo));
        });
        findViewById(R.id.backdropClearButton).setOnClickListener(v -> {
            backdropPath = "";
            backdropPathText.setText(getString(R.string.no_backdrop));
        });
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
            scanner.setVisible(id == R.id.tab_scan);
            if (id != R.id.tab_scan) {
                ((TextView) findViewById(R.id.sourceBadge)).setText("MVE");
                setStatus(getString(id == R.id.tab_create ? R.string.create_tab : R.string.style_tab));
            }
            return true;
        });
        bottomTabs.setSelectedItemId(R.id.tab_scan);
    }

    private void importStyleImage(Uri uri, boolean logo) {
        setStatus(getString(R.string.importing));
        ioExecutor.execute(() -> {
            try {
                final File copied = copyUriToCache(uri, logo ? "xer_qr_logo" : "xer_qr_backdrop");
                runOnUiThread(() -> {
                    if (logo) {
                        logoPath = copied.getAbsolutePath();
                        logoPathText.setText(copied.getName());
                    } else {
                        backdropPath = copied.getAbsolutePath();
                        backdropPathText.setText(copied.getName());
                    }
                    setStatus(getString(R.string.imported));
                });
            } catch (Exception error) {
                runOnUiThread(() -> setStatus(getString(R.string.read_failed)));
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
            ScanSession.copy(input, out, 48 * 1024 * 1024);
        }
        return output;
    }

    private void generateQr() {
        final String text = qrInput.getText().toString().trim();
        if (text.isEmpty()) {
            setStatus(getString(R.string.enter_text));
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

        setStatus(getString(R.string.creating));
        ioExecutor.execute(() -> {
            try {
                final JSONObject result = XerVision.encodeQr(options);
                final Bitmap preview = ScanSession.decode(new File(options.outputPath), 1024);
                runOnUiThread(() -> {
                    lastGeneratedPath = options.outputPath;
                    generatedImage.setImageBitmap(preview);
                    generatedPathText.setText(getString(R.string.metadata, options.ecLevel,
                            options.style, result.optInt("version"),
                            result.optInt("width"), result.optInt("height")));
                    saveButton.setEnabled(true);
                    setStatus(getString(R.string.created));
                });
            } catch (Exception error) {
                runOnUiThread(() -> setStatus(getString(R.string.create_failed)));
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
            final double value = Double.parseDouble(input.getText().toString().trim().replace(',', '.'));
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
                ScanSession.copy(input, output, Long.MAX_VALUE);
                runOnUiThread(() -> setStatus(getString(R.string.qr_saved)));
            } catch (Exception error) {
                runOnUiThread(() -> setStatus(getString(R.string.save_failed)));
            }
        });
    }

    private void setStatus(String text) {
        if (!isDestroyed() && pageScan.getVisibility() != View.VISIBLE) statusText.setText(text);
    }

    @Override
    protected void onResume() {
        super.onResume();
        scanner.setResumed(true);
    }

    @Override
    protected void onPause() {
        scanner.setResumed(false);
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        scanner.close();
        super.onDestroy();
        if (ioExecutor != null) ioExecutor.shutdown();
    }
}
