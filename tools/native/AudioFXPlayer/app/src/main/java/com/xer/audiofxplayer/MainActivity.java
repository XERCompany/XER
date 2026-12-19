package com.xer.audiofxplayer;

import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.OpenableColumns;
import android.view.Gravity;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.appcompat.app.AppCompatActivity;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.card.MaterialCardView;
import com.google.android.material.slider.Slider;
import com.google.android.material.switchmaterial.SwitchMaterial;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public class MainActivity extends AppCompatActivity {
    private static final int PICK_AUDIO_REQUEST = 41;

    private final Handler handler = new Handler(Looper.getMainLooper());
    private final ExecutorService audioExecutor = Executors.newSingleThreadExecutor();
    private final List<FxDefinition> effects = new ArrayList<>();
    private final List<FxController> controllers = new ArrayList<>();

    private String inputPath;
    private String loadedPath;
    private String inputDisplayName;
    private boolean scrubbing;
    private boolean playbackPaused;

    private TextView engineSubtitle;
    private TextView trackTitle;
    private TextView trackMeta;
    private TextView positionText;
    private TextView durationText;
    private TextView volumeValue;
    private TextView statusText;
    private Slider seekSlider;
    private Slider volumeSlider;
    private SwitchMaterial loopSwitch;
    private MaterialButton selectButton;
    private MaterialButton playButton;
    private MaterialButton pauseButton;
    private MaterialButton stopButton;
    private LinearLayout presetRow;
    private LinearLayout effectsContainer;

    private final Runnable progressUpdater = new Runnable() {
        @Override
        public void run() {
            updatePlaybackPosition();
            handler.postDelayed(this, 400);
        }
    };

    private static final class FxParameter {
        final String id;
        final String label;
        final float min;
        final float max;
        final float defaultValue;
        final float step;
        final String unit;
        final int decimals;

        FxParameter(String id, String label, float min, float max, float defaultValue,
                    float step, String unit, int decimals) {
            this.id = id;
            this.label = label;
            this.min = min;
            this.max = max;
            this.defaultValue = defaultValue;
            this.step = step;
            this.unit = unit;
            this.decimals = decimals;
        }
    }

    private static final class FxDefinition {
        final String id;
        final String title;
        final String subtitle;
        final FxParameter[] parameters;

        FxDefinition(String id, String title, String subtitle, FxParameter... parameters) {
            this.id = id;
            this.title = title;
            this.subtitle = subtitle;
            this.parameters = parameters;
        }
    }

    private static final class FxParamController {
        final FxParameter parameter;
        final Slider slider;
        final TextView value;

        FxParamController(FxParameter parameter, Slider slider, TextView value) {
            this.parameter = parameter;
            this.slider = slider;
            this.value = value;
        }
    }

    private static final class FxController {
        final FxDefinition definition;
        final SwitchMaterial enabled;
        final List<FxParamController> parameters = new ArrayList<>();

        FxController(FxDefinition definition, SwitchMaterial enabled) {
            this.definition = definition;
            this.enabled = enabled;
        }
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(R.layout.activity_main);
        bindViews();
        configureEffects();
        buildPresetButtons();
        buildEffectCards();
        configurePlayerControls();

        engineSubtitle.setText("Native " + XerPlayer.engineName()
                + " · AAudio realtime FX chain");
        handler.post(progressUpdater);
    }

    private void bindViews() {
        engineSubtitle = findViewById(R.id.engineSubtitle);
        trackTitle = findViewById(R.id.trackTitle);
        trackMeta = findViewById(R.id.trackMeta);
        positionText = findViewById(R.id.positionText);
        durationText = findViewById(R.id.durationText);
        volumeValue = findViewById(R.id.volumeValue);
        statusText = findViewById(R.id.statusText);
        seekSlider = findViewById(R.id.seekSlider);
        volumeSlider = findViewById(R.id.volumeSlider);
        loopSwitch = findViewById(R.id.loopSwitch);
        selectButton = findViewById(R.id.selectButton);
        playButton = findViewById(R.id.playButton);
        pauseButton = findViewById(R.id.pauseButton);
        stopButton = findViewById(R.id.stopButton);
        presetRow = findViewById(R.id.presetRow);
        effectsContainer = findViewById(R.id.effectsContainer);
    }

    private void configureEffects() {
        effects.add(new FxDefinition("compressor", "Compressor", "Glue dynamics with threshold, ratio and envelope controls.",
                new FxParameter("threshold", "Threshold", -36f, 0f, -14f, 0f, " dB", 1),
                new FxParameter("ratio", "Ratio", 1f, 12f, 3f, 0f, ":1", 1),
                new FxParameter("attack", "Attack", 1f, 80f, 8f, 0f, " ms", 0),
                new FxParameter("release", "Release", 20f, 400f, 80f, 0f, " ms", 0)));
        effects.add(new FxDefinition("graphic_eq", "Graphic EQ", "Low, mid and air bands from the ten-band XER equalizer.",
                new FxParameter("band2", "Low 125 Hz", -12f, 12f, 0f, 0f, " dB", 1),
                new FxParameter("band5", "Mid 1 kHz", -12f, 12f, 0f, 0f, " dB", 1),
                new FxParameter("band8", "Air 8 kHz", -12f, 12f, 0f, 0f, " dB", 1)));
        effects.add(new FxDefinition("parametric_eq", "Parametric EQ", "Sweepable mid band with frequency, Q and gain.",
                new FxParameter("frequency", "Frequency", 120f, 8000f, 1000f, 0f, " Hz", 0),
                new FxParameter("q", "Q", 0.2f, 4f, 1f, 0f, "", 2),
                new FxParameter("gain", "Gain", -12f, 12f, 0f, 0f, " dB", 1)));
        effects.add(new FxDefinition("distortion", "Tube distortion", "Harmonic saturation with independent output trim.",
                new FxParameter("drive", "Drive", 0.5f, 8f, 2f, 0f, "×", 1),
                new FxParameter("gain", "Output", 0.1f, 1.2f, 0.8f, 0f, "", 2)));
        effects.add(new FxDefinition("bitcrush", "Bitcrusher", "Lo-fi bit depth and sample-rate reduction.",
                new FxParameter("bits", "Bit depth", 3f, 16f, 10f, 1f, " bit", 0),
                new FxParameter("downsample", "Downsample", 1f, 12f, 2f, 1f, "×", 0)));
        effects.add(new FxDefinition("gate", "Noise gate", "Silences low-level noise below the selected threshold.",
                new FxParameter("threshold", "Threshold", -72f, -12f, -46f, 0f, " dB", 1)));
        effects.add(new FxDefinition("expander", "Expander", "Expands dynamics for a cleaner and more open signal.",
                new FxParameter("threshold", "Threshold", -72f, -12f, -42f, 0f, " dB", 1),
                new FxParameter("ratio", "Ratio", 1f, 5f, 1.8f, 0f, ":1", 1),
                new FxParameter("range", "Range", 0f, 48f, 18f, 0f, " dB", 0)));
        effects.add(new FxDefinition("autotune", "AutoTune", "Realtime pitch correction amount, speed and humanize.",
                new FxParameter("amount", "Correction", 0f, 1f, 0.88f, 0f, "", 2),
                new FxParameter("speed", "Speed", 0f, 1f, 0.55f, 0f, "", 2),
                new FxParameter("humanize", "Humanize", 0f, 1f, 0.25f, 0f, "", 2)));
        effects.add(new FxDefinition("tremolo", "Tremolo", "Rhythmic amplitude modulation.",
                new FxParameter("rate", "Rate", 0.1f, 12f, 4.5f, 0f, " Hz", 1),
                new FxParameter("depth", "Depth", 0f, 1f, 0.55f, 0f, "", 2),
                new FxParameter("mix", "Mix", 0f, 1f, 1f, 0f, "", 2)));
        effects.add(new FxDefinition("phaser", "Phaser", "Sweeping all-pass phase motion.",
                new FxParameter("rate", "Rate", 0.05f, 2f, 0.45f, 0f, " Hz", 2),
                new FxParameter("depth", "Depth", 0f, 1f, 0.62f, 0f, "", 2),
                new FxParameter("feedback", "Feedback", 0f, 0.95f, 0.25f, 0f, "", 2),
                new FxParameter("mix", "Mix", 0f, 1f, 0.5f, 0f, "", 2)));
        effects.add(new FxDefinition("chorus", "Chorus", "Wide modulated doubling with millisecond depth.",
                new FxParameter("rate", "Rate", 0.05f, 3f, 0.8f, 0f, " Hz", 2),
                new FxParameter("depthms", "Depth", 0.5f, 12f, 6f, 0f, " ms", 1),
                new FxParameter("mix", "Mix", 0f, 1f, 0.45f, 0f, "", 2)));
        effects.add(new FxDefinition("flanger", "Flanger", "Short modulated delay with feedback.",
                new FxParameter("rate", "Rate", 0.05f, 2f, 0.35f, 0f, " Hz", 2),
                new FxParameter("depthms", "Depth", 0.2f, 8f, 3f, 0f, " ms", 1),
                new FxParameter("feedback", "Feedback", 0f, 0.95f, 0.35f, 0f, "", 2),
                new FxParameter("mix", "Mix", 0f, 1f, 0.5f, 0f, "", 2)));
        effects.add(new FxDefinition("reverb", "Algorithmic reverb", "Room size, damping and wet mix.",
                new FxParameter("room", "Room", 0f, 1f, 0.55f, 0f, "", 2),
                new FxParameter("damping", "Damping", 0f, 1f, 0.35f, 0f, "", 2),
                new FxParameter("mix", "Mix", 0f, 1f, 0.32f, 0f, "", 2)));
    }

    private void buildPresetButtons() {
        addPresetButton("Clean", () -> setPresetEnabled());
        addPresetButton("Studio", () -> setPresetEnabled("compressor", "parametric_eq"));
        addPresetButton("Space", () -> setPresetEnabled("reverb", "chorus", "phaser"));
        addPresetButton("Voice", () -> setPresetEnabled("autotune", "compressor", "gate"));
        addPresetButton("Crunch", () -> setPresetEnabled("distortion", "bitcrush"));
    }

    private interface PresetAction {
        void apply();
    }

    private void addPresetButton(String label, PresetAction action) {
        MaterialButton button = new MaterialButton(this, null,
                com.google.android.material.R.attr.materialButtonOutlinedStyle);
        button.setText(label);
        button.setAllCaps(false);
        button.setOnClickListener(v -> action.apply());
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        params.setMarginEnd(dp(8));
        presetRow.addView(button, params);
    }

    private void setPresetEnabled(String... enabledIds) {
        for (FxController controller : controllers) {
            boolean enabled = false;
            for (String id : enabledIds) {
                if (controller.definition.id.equals(id)) {
                    enabled = true;
                    break;
                }
            }
            controller.enabled.setChecked(enabled);
            pushEffectEnabled(controller.definition, enabled);
        }
        statusText.setText(enabledIds.length == 0
                ? "Clean chain: all realtime effects disabled"
                : "Preset applied to realtime FX chain");
    }

    private void buildEffectCards() {
        LayoutInflater inflater = LayoutInflater.from(this);
        for (FxDefinition definition : effects) {
            MaterialCardView card = (MaterialCardView) inflater.inflate(
                    R.layout.item_effect, effectsContainer, false);
            TextView title = card.findViewById(R.id.effectTitle);
            TextView subtitle = card.findViewById(R.id.effectSubtitle);
            SwitchMaterial enabled = card.findViewById(R.id.effectEnabled);
            LinearLayout parametersContainer = card.findViewById(R.id.parametersContainer);

            title.setText(definition.title);
            subtitle.setText(definition.subtitle);
            FxController controller = new FxController(definition, enabled);
            controllers.add(controller);

            enabled.setOnCheckedChangeListener((buttonView, isChecked) ->
                    pushEffectEnabled(definition, isChecked));

            for (FxParameter parameter : definition.parameters) {
                addParameterControl(controller, parametersContainer, parameter);
                pushEffectParameter(definition, parameter, parameter.defaultValue);
            }
            effectsContainer.addView(card);
        }
    }

    private void addParameterControl(FxController controller, LinearLayout parent, FxParameter parameter) {
        LinearLayout rowLabels = new LinearLayout(this);
        rowLabels.setOrientation(LinearLayout.HORIZONTAL);
        rowLabels.setGravity(Gravity.CENTER_VERTICAL);
        rowLabels.setPadding(0, dp(8), 0, 0);

        TextView label = new TextView(this);
        label.setText(parameter.label);
        label.setTextColor(getColor(R.color.xer_text));
        label.setTextSize(13f);
        LinearLayout.LayoutParams labelParams = new LinearLayout.LayoutParams(
                0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f);
        rowLabels.addView(label, labelParams);

        TextView value = new TextView(this);
        value.setText(formatParameter(parameter, parameter.defaultValue));
        value.setTextColor(getColor(R.color.xer_secondary));
        value.setTextSize(12f);
        value.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        rowLabels.addView(value);
        parent.addView(rowLabels);

        Slider slider = new Slider(this);
        slider.setValueFrom(parameter.min);
        slider.setValueTo(parameter.max);
        if (parameter.step > 0f) {
            slider.setStepSize(parameter.step);
        }
        slider.setValue(parameter.defaultValue);
        parent.addView(slider, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));

        FxParamController paramController = new FxParamController(parameter, slider, value);
        controller.parameters.add(paramController);
        slider.addOnChangeListener((changedSlider, sliderValue, fromUser) -> {
            value.setText(formatParameter(parameter, sliderValue));
            pushEffectParameter(controller.definition, parameter, sliderValue);
        });
    }

    private void configurePlayerControls() {
        selectButton.setOnClickListener(v -> {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("audio/*");
            startActivityForResult(intent, PICK_AUDIO_REQUEST);
        });

        playButton.setOnClickListener(v -> loadAndPlay());
        pauseButton.setOnClickListener(v -> pauseOrResume());
        stopButton.setOnClickListener(v -> stopPlayback());

        volumeSlider.addOnChangeListener((slider, value, fromUser) -> {
            volumeValue.setText(String.format(Locale.US, "%.0f%%", value * 100f));
            XerPlayer.setVolume(value);
        });
        XerPlayer.setVolume(volumeSlider.getValue());
        XerPlayer.setLooping(loopSwitch.isChecked());

        loopSwitch.setOnCheckedChangeListener((buttonView, isChecked) ->
                XerPlayer.setLooping(isChecked));

        seekSlider.addOnSliderTouchListener(new Slider.OnSliderTouchListener() {
            @Override
            public void onStartTrackingTouch(Slider slider) {
                scrubbing = true;
            }

            @Override
            public void onStopTrackingTouch(Slider slider) {
                double duration = XerPlayer.duration();
                if (duration > 0.0) {
                    XerPlayer.seek(duration * slider.getValue() / 1000.0);
                }
                scrubbing = false;
                updatePlaybackPosition();
            }
        });
    }

    private void loadAndPlay() {
        if (inputPath == null) {
            setStatus("Select an audio file first", true);
            return;
        }
        playButton.setEnabled(false);
        setStatus("Decoding and starting native playback…", false);
        final String path = inputPath;
        audioExecutor.execute(() -> {
            String loadError = "";
            if (!path.equals(loadedPath)) {
                loadError = XerPlayer.load(path);
                loadedPath = loadError.isEmpty() ? path : null;
            }
            String startError = "";
            if (loadError.isEmpty()) {
                if (!XerPlayer.isPlaying()) {
                    double duration = XerPlayer.duration();
                    if (duration > 0.0 && XerPlayer.position() >= duration - 0.05) {
                        XerPlayer.seek(0.0);
                    }
                    startError = XerPlayer.start();
                }
            }
            String finalError = !loadError.isEmpty() ? loadError : startError;
            runOnUiThread(() -> {
                playButton.setEnabled(true);
                if (!finalError.isEmpty()) {
                    playbackPaused = false;
                    pauseButton.setText("Pause");
                    setStatus("Playback failed: " + finalError, true);
                } else {
                    playbackPaused = false;
                    pauseButton.setText("Pause");
                    setStatus("Playing through XER realtime FX", false);
                    updatePlaybackPosition();
                }
            });
        });
    }

    private void pauseOrResume() {
        if (XerPlayer.isPlaying()) {
            if (XerPlayer.pause()) {
                playbackPaused = true;
                pauseButton.setText("Resume");
                setStatus("Paused", false);
            }
            return;
        }
        if (!playbackPaused) {
            loadAndPlay();
            return;
        }
        String error = XerPlayer.resume();
        if (error.isEmpty()) {
            playbackPaused = false;
            pauseButton.setText("Pause");
            setStatus("Playing through XER realtime FX", false);
        } else {
            setStatus("Resume failed: " + error, true);
        }
    }

    private void stopPlayback() {
        XerPlayer.stop();
        XerPlayer.seek(0.0);
        playbackPaused = false;
        pauseButton.setText("Pause");
        setStatus("Stopped", false);
        updatePlaybackPosition();
    }

    private void pushEffectEnabled(FxDefinition definition, boolean enabled) {
        XerPlayer.setEffectEnabled(definition.id, enabled);
    }

    private void pushEffectParameter(FxDefinition definition, FxParameter parameter, float value) {
        XerPlayer.setEffectParameter(definition.id, parameter.id, value);
    }

    private void updatePlaybackPosition() {
        double duration = XerPlayer.duration();
        double position = XerPlayer.position();
        positionText.setText(formatTime(position));
        durationText.setText(formatTime(duration));
        if (!scrubbing && duration > 0.0) {
            seekSlider.setValue((float) Math.min(1000.0, Math.max(0.0, position * 1000.0 / duration)));
        } else if (!scrubbing) {
            seekSlider.setValue(0f);
        }
        boolean playing = XerPlayer.isPlaying();
        if (!playing && !playbackPaused) {
            pauseButton.setText("Pause");
            if (duration > 0.0 && position >= duration - 0.05) {
                setStatus("Finished. Press Play to replay.", false);
            }
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != PICK_AUDIO_REQUEST || resultCode != RESULT_OK || data == null) {
            return;
        }
        Uri uri = data.getData();
        if (uri == null) {
            return;
        }
        inputDisplayName = queryDisplayName(uri);
        selectButton.setEnabled(false);
        setStatus("Copying selected audio into application cache…", false);
        audioExecutor.execute(() -> {
            XerPlayer.stop();
            loadedPath = null;
            String copied = copyUriToCache(uri);
            String loadError = "";
            if (copied != null) {
                loadError = XerPlayer.load(copied);
                loadedPath = loadError.isEmpty() ? copied : null;
            }
            final String finalLoadError = loadError;
            runOnUiThread(() -> {
                selectButton.setEnabled(true);
                inputPath = copied;
                playbackPaused = false;
                pauseButton.setText("Pause");
                if (copied == null) {
                    trackTitle.setText("No track loaded");
                    trackMeta.setText("Could not copy selected file");
                    setStatus("Could not copy selected audio", true);
                } else if (!finalLoadError.isEmpty()) {
                    trackTitle.setText(inputDisplayName);
                    trackMeta.setText("Native decoder could not load this file");
                    setStatus("Audio decode failed: " + finalLoadError, true);
                } else {
                    double duration = XerPlayer.duration();
                    trackTitle.setText(inputDisplayName);
                    trackMeta.setText(duration > 0.0
                            ? formatTime(duration) + " · Ready"
                            : "Ready for realtime playback");
                    setStatus("Audio loaded. Press Play to start.", false);
                }
                updatePlaybackPosition();
            });
        });
    }

    private String copyUriToCache(Uri uri) {
        String displayName = inputDisplayName == null ? "input.audio" : inputDisplayName;
        String extension = "audio";
        int dot = displayName.lastIndexOf('.');
        if (dot >= 0 && dot + 1 < displayName.length()) {
            extension = displayName.substring(dot + 1).replaceAll("[^A-Za-z0-9]", "");
        }
        if (extension.isEmpty() || extension.length() > 8) {
            extension = "audio";
        }
        File target = new File(getCacheDir(), "xer-input-" + uri.toString().hashCode() + "." + extension);
        try (InputStream input = getContentResolver().openInputStream(uri);
             FileOutputStream output = new FileOutputStream(target)) {
            if (input == null) {
                return null;
            }
            byte[] buffer = new byte[128 * 1024];
            int read;
            while ((read = input.read(buffer)) >= 0) {
                output.write(buffer, 0, read);
            }
            return target.getAbsolutePath();
        } catch (IOException | RuntimeException error) {
            return null;
        }
    }

    private String queryDisplayName(Uri uri) {
        try (Cursor cursor = getContentResolver().query(uri, null, null, null, null)) {
            if (cursor != null) {
                int index = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                if (index >= 0 && cursor.moveToFirst()) {
                    String value = cursor.getString(index);
                    if (value != null && !value.isEmpty()) {
                        return value;
                    }
                }
            }
        } catch (RuntimeException ignored) {
        }
        return "Selected audio";
    }

    private String formatParameter(FxParameter parameter, float value) {
        String format = "%." + parameter.decimals + "f";
        return String.format(Locale.US, format, value) + parameter.unit;
    }

    private static String formatTime(double seconds) {
        long total = Math.max(0L, Math.round(seconds));
        long minutes = total / 60L;
        long remainder = total % 60L;
        return String.format(Locale.US, "%02d:%02d", minutes, remainder);
    }

    private void setStatus(String text, boolean error) {
        statusText.setText(text);
        statusText.setTextColor(getColor(error ? R.color.xer_error : R.color.xer_text_muted));
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    @Override
    protected void onDestroy() {
        handler.removeCallbacks(progressUpdater);
        XerPlayer.stop();
        audioExecutor.shutdownNow();
        super.onDestroy();
    }
}
