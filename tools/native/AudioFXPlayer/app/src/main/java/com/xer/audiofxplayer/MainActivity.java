package com.xer.audiofxplayer;

import android.content.ClipData;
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
import android.widget.ArrayAdapter;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.Spinner;
import android.widget.TextView;

import androidx.appcompat.app.AppCompatActivity;
import androidx.core.graphics.Insets;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowInsetsCompat;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.card.MaterialCardView;
import com.google.android.material.slider.Slider;
import com.google.android.material.switchmaterial.SwitchMaterial;
import com.xer.nativesdk.XerAudio;
import com.xer.nativesdk.XerNative;
import com.xer.nativesdk.XerV8;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.File;
import java.io.ByteArrayOutputStream;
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
    private static final int PICK_SCRIPT_REQUEST = 42;

    private final Handler handler = new Handler(Looper.getMainLooper());
    private final ExecutorService audioExecutor = Executors.newSingleThreadExecutor();
    private final List<FxDefinition> effects = new ArrayList<>();
    private final List<FxController> controllers = new ArrayList<>();
    private final List<Track> queue = new ArrayList<>();
    private final List<String> jsEffectIds = new ArrayList<>();

    private String inputPath;
    private String loadedPath;
    private String inputDisplayName;
    private String scriptPath;
    private int queueIndex = -1;
    private boolean scrubbing;
    private boolean playbackPaused;

    private TextView engineSubtitle;
    private TextView trackTitle;
    private TextView trackMeta;
    private TextView queueText;
    private TextView positionText;
    private TextView durationText;
    private TextView volumeValue;
    private TextView statusText;
    private TextView synthNoteValue;
    private TextView synthDurationValue;
    private TextView scriptStatusText;
    private TextView apiOutputText;
    private Slider seekSlider;
    private Slider volumeSlider;
    private Slider synthNoteSlider;
    private Slider synthDurationSlider;
    private SwitchMaterial loopSwitch;
    private MaterialButton selectButton;
    private MaterialButton playButton;
    private MaterialButton pauseButton;
    private MaterialButton stopButton;
    private MaterialButton prevButton;
    private MaterialButton nextButton;
    private MaterialButton renderSynthButton;
    private MaterialButton renderMidiButton;
    private MaterialButton renderCustomButton;
    private MaterialButton selectJsButton;
    private MaterialButton loadDemoJsButton;
    private MaterialButton renderJsButton;
    private MaterialButton runApiButton;
    private Spinner synthEngineSpinner;
    private Spinner customPresetSpinner;
    private Spinner jsEffectSpinner;
    private EditText jsParamsInput;
    private EditText midiNotesInput;
    private EditText apiModuleInput;
    private EditText apiOperationInput;
    private EditText apiPayloadInput;
    private LinearLayout presetRow;
    private LinearLayout effectsContainer;

    private final Runnable progressUpdater = new Runnable() {
        @Override
        public void run() {
            updatePlaybackPosition();
            handler.postDelayed(this, 400);
        }
    };

    private static final class Track {
        final String path;
        final String name;

        Track(String path, String name) {
            this.path = path;
            this.name = name;
        }
    }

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
        View rootScroll = findViewById(R.id.rootScroll);
        ViewCompat.setOnApplyWindowInsetsListener(rootScroll, (view, insets) -> {
            Insets bars = insets.getInsets(WindowInsetsCompat.Type.systemBars());
            view.setPadding(bars.left, bars.top, bars.right, bars.bottom);
            return insets;
        });
        bindViews();
        configureEffects();
        buildPresetButtons();
        buildEffectCards();
        configurePlayerControls();
        configureStudioControls();
        loadNativeCatalogs();

        String v8Version = "unavailable";
        try {
            v8Version = XerV8.available().optString("version", "available");
        } catch (Exception ignored) {
        }
        engineSubtitle.setText(XerPlayer.engineName()
                + " · AAudio realtime FX · V8 " + v8Version);
        handler.post(progressUpdater);
    }

    private void bindViews() {
        engineSubtitle = findViewById(R.id.engineSubtitle);
        trackTitle = findViewById(R.id.trackTitle);
        trackMeta = findViewById(R.id.trackMeta);
        queueText = findViewById(R.id.queueText);
        positionText = findViewById(R.id.positionText);
        durationText = findViewById(R.id.durationText);
        volumeValue = findViewById(R.id.volumeValue);
        statusText = findViewById(R.id.statusText);
        synthNoteValue = findViewById(R.id.synthNoteValue);
        synthDurationValue = findViewById(R.id.synthDurationValue);
        scriptStatusText = findViewById(R.id.scriptStatusText);
        apiOutputText = findViewById(R.id.apiOutputText);
        seekSlider = findViewById(R.id.seekSlider);
        volumeSlider = findViewById(R.id.volumeSlider);
        synthNoteSlider = findViewById(R.id.synthNoteSlider);
        synthDurationSlider = findViewById(R.id.synthDurationSlider);
        loopSwitch = findViewById(R.id.loopSwitch);
        selectButton = findViewById(R.id.selectButton);
        playButton = findViewById(R.id.playButton);
        pauseButton = findViewById(R.id.pauseButton);
        stopButton = findViewById(R.id.stopButton);
        prevButton = findViewById(R.id.prevButton);
        nextButton = findViewById(R.id.nextButton);
        renderSynthButton = findViewById(R.id.renderSynthButton);
        renderMidiButton = findViewById(R.id.renderMidiButton);
        renderCustomButton = findViewById(R.id.renderCustomButton);
        selectJsButton = findViewById(R.id.selectJsButton);
        loadDemoJsButton = findViewById(R.id.loadDemoJsButton);
        renderJsButton = findViewById(R.id.renderJsButton);
        runApiButton = findViewById(R.id.runApiButton);
        synthEngineSpinner = findViewById(R.id.synthEngineSpinner);
        customPresetSpinner = findViewById(R.id.customPresetSpinner);
        jsEffectSpinner = findViewById(R.id.jsEffectSpinner);
        jsParamsInput = findViewById(R.id.jsParamsInput);
        midiNotesInput = findViewById(R.id.midiNotesInput);
        apiModuleInput = findViewById(R.id.apiModuleInput);
        apiOperationInput = findViewById(R.id.apiOperationInput);
        apiPayloadInput = findViewById(R.id.apiPayloadInput);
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
        value.setTextColor(getColor(R.color.xer_accent));
        value.setTextSize(12f);
        value.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        rowLabels.addView(value);
        parent.addView(rowLabels);

        Slider slider = new Slider(this);
        slider.setValueFrom(parameter.min);
        slider.setValueTo(parameter.max);
        if (parameter.step > 0f) slider.setStepSize(parameter.step);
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
            intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
            startActivityForResult(intent, PICK_AUDIO_REQUEST);
        });

        playButton.setOnClickListener(v -> loadAndPlay());
        pauseButton.setOnClickListener(v -> pauseOrResume());
        stopButton.setOnClickListener(v -> stopPlayback());
        prevButton.setOnClickListener(v -> stepQueue(-1));
        nextButton.setOnClickListener(v -> stepQueue(1));

        volumeSlider.addOnChangeListener((slider, value, fromUser) -> {
            volumeValue.setText(String.format(Locale.US, "%.0f%%", value * 100f));
            XerPlayer.setVolume(value);
        });
        XerPlayer.setVolume(volumeSlider.getValue());
        XerPlayer.setLooping(loopSwitch.isChecked());
        loopSwitch.setOnCheckedChangeListener((buttonView, isChecked) -> XerPlayer.setLooping(isChecked));

        seekSlider.addOnSliderTouchListener(new Slider.OnSliderTouchListener() {
            @Override
            public void onStartTrackingTouch(Slider slider) {
                scrubbing = true;
            }

            @Override
            public void onStopTrackingTouch(Slider slider) {
                double duration = XerPlayer.duration();
                if (duration > 0.0) XerPlayer.seek(duration * slider.getValue() / 1000.0);
                scrubbing = false;
                updatePlaybackPosition();
            }
        });
    }

    private void configureStudioControls() {
        synthNoteSlider.addOnChangeListener((slider, value, fromUser) ->
                synthNoteValue.setText(String.valueOf(Math.round(value))));
        synthDurationSlider.addOnChangeListener((slider, value, fromUser) ->
                synthDurationValue.setText(String.format(Locale.US, "%.1f s", value)));
        renderSynthButton.setOnClickListener(v -> renderSynth());
        renderMidiButton.setOnClickListener(v -> renderMidiMelody());
        renderCustomButton.setOnClickListener(v -> renderCustomPreset());
        selectJsButton.setOnClickListener(v -> chooseScript());
        loadDemoJsButton.setOnClickListener(v -> loadBundledDemoEffects());
        renderJsButton.setOnClickListener(v -> renderJsEffect());
        runApiButton.setOnClickListener(v -> runApiOperation());
    }

    private void loadNativeCatalogs() {
        audioExecutor.execute(() -> {
            List<String> synthEngines = new ArrayList<>();
            List<String> customPresets = new ArrayList<>();
            try {
                JSONArray engines = XerAudio.synthEngines();
                for (int i = 0; i < engines.length(); ++i) synthEngines.add(engines.optString(i));
            } catch (Exception ignored) {
            }
            try {
                JSONArray presets = XerAudio.customPresets();
                for (int i = 0; i < presets.length(); ++i) customPresets.add(presets.optString(i));
            } catch (Exception ignored) {
            }
            if (synthEngines.isEmpty()) {
                synthEngines.add("analog");
                synthEngines.add("wavetable");
                synthEngines.add("fm");
                synthEngines.add("string");
                synthEngines.add("piano");
            }
            if (customPresets.isEmpty()) customPresets.add("mastering_chain");
            runOnUiThread(() -> {
                setSpinnerItems(synthEngineSpinner, synthEngines);
                setSpinnerItems(customPresetSpinner, customPresets);
            });
        });
    }

    private void setSpinnerItems(Spinner spinner, List<String> items) {
        ArrayAdapter<String> adapter = new ArrayAdapter<>(this,
                android.R.layout.simple_spinner_item, items);
        adapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        spinner.setAdapter(adapter);
    }

    private void loadAndPlay() {
        if (inputPath == null) {
            setStatus("Import or render audio first", true);
            return;
        }
        playButton.setEnabled(false);
        setStatus("Starting native playback…", false);
        final String path = inputPath;
        audioExecutor.execute(() -> {
            String loadError = "";
            if (!path.equals(loadedPath)) {
                loadError = XerPlayer.load(path);
                loadedPath = loadError.isEmpty() ? path : null;
            }
            String startError = "";
            if (loadError.isEmpty() && !XerPlayer.isPlaying()) {
                double duration = XerPlayer.duration();
                if (duration > 0.0 && XerPlayer.position() >= duration - 0.05) XerPlayer.seek(0.0);
                startError = XerPlayer.start();
            }
            String finalError = !loadError.isEmpty() ? loadError : startError;
            runOnUiThread(() -> {
                playButton.setEnabled(true);
                playbackPaused = false;
                pauseButton.setText("❚❚");
                if (!finalError.isEmpty()) setStatus("Playback failed: " + finalError, true);
                else {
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
                pauseButton.setText("▶");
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
            pauseButton.setText("❚❚");
            setStatus("Playing through XER realtime FX", false);
        } else {
            setStatus("Resume failed: " + error, true);
        }
    }

    private void stopPlayback() {
        XerPlayer.stop();
        XerPlayer.seek(0.0);
        playbackPaused = false;
        pauseButton.setText("❚❚");
        setStatus("Stopped", false);
        updatePlaybackPosition();
    }

    private void stepQueue(int delta) {
        if (queue.isEmpty()) {
            setStatus("Playlist is empty", true);
            return;
        }
        queueIndex = Math.floorMod(queueIndex + delta, queue.size());
        loadTrack(queue.get(queueIndex), true);
    }

    private void loadTrack(Track track, boolean autoplay) {
        inputPath = track.path;
        inputDisplayName = track.name;
        setStatus("Loading " + track.name + "…", false);
        audioExecutor.execute(() -> {
            XerPlayer.stop();
            loadedPath = null;
            String loadError = XerPlayer.load(track.path);
            if (loadError.isEmpty()) loadedPath = track.path;
            String startError = "";
            if (autoplay && loadError.isEmpty()) startError = XerPlayer.start();
            final String error = !loadError.isEmpty() ? loadError : startError;
            runOnUiThread(() -> {
                playbackPaused = false;
                pauseButton.setText("❚❚");
                trackTitle.setText(track.name);
                double duration = XerPlayer.duration();
                if (error.isEmpty()) {
                    trackMeta.setText(formatTime(duration) + " · " + (autoplay ? "Playing" : "Ready"));
                    setStatus(autoplay ? "Playing through XER realtime FX" : "Audio loaded", false);
                } else {
                    trackMeta.setText("Native decoder could not load this file");
                    setStatus("Audio decode failed: " + error, true);
                }
                updateQueueText();
                updatePlaybackPosition();
            });
        });
    }

    private void addGeneratedTrack(String path, String name) {
        Track track = new Track(path, name);
        queue.add(track);
        queueIndex = queue.size() - 1;
        loadTrack(track, false);
    }

    private void renderSynth() {
        final String engine = String.valueOf(synthEngineSpinner.getSelectedItem());
        final int note = Math.round(synthNoteSlider.getValue());
        final double duration = synthDurationSlider.getValue();
        renderSynthButton.setEnabled(false);
        setStatus("Rendering " + engine + " synthesis…", false);
        audioExecutor.execute(() -> {
            final File output = new File(getCacheDir(), "xer-synth-" + engine + "-" + note + ".wav");
            String error = "";
            try {
                XerAudio.synthRender(output.getAbsolutePath(), engine, note, duration, 0.82);
            } catch (Exception failure) {
                error = failure.getMessage();
            }
            final String finalError = error == null ? "synthesis failed" : error;
            runOnUiThread(() -> {
                renderSynthButton.setEnabled(true);
                if (finalError.isEmpty()) {
                    setStatus("Synth render complete", false);
                    addGeneratedTrack(output.getAbsolutePath(), "Synth · " + engine + " · note " + note);
                } else {
                    setStatus("Synth render failed: " + finalError, true);
                }
            });
        });
    }

    private void renderMidiMelody() {
        renderMidiButton.setEnabled(false);
        setStatus("Rendering MIDI melody…", false);
        final String spec = midiNotesInput.getText().toString();
        audioExecutor.execute(() -> {
            String error = "";
            final File output = new File(getCacheDir(), "xer-midi-melody.wav");
            try {
                JSONArray notes = new JSONArray();
                for (String token : spec.split(",")) {
                    String[] parts = token.trim().split(":");
                    if (parts.length < 3) continue;
                    JSONObject note = new JSONObject();
                    note.put("note", Double.parseDouble(parts[0]));
                    note.put("start", Double.parseDouble(parts[1]));
                    note.put("duration", Double.parseDouble(parts[2]));
                    note.put("velocity", parts.length > 3 ? Double.parseDouble(parts[3]) : 0.82);
                    notes.put(note);
                }
                XerAudio.midiRender(output.getAbsolutePath(), notes, 44100.0);
            } catch (Exception failure) {
                error = failure.getMessage();
            }
            final String finalError = error == null ? "MIDI render failed" : error;
            runOnUiThread(() -> {
                renderMidiButton.setEnabled(true);
                if (finalError.isEmpty()) {
                    setStatus("MIDI melody rendered", false);
                    addGeneratedTrack(output.getAbsolutePath(), "MIDI melody");
                } else {
                    setStatus("MIDI render failed: " + finalError, true);
                }
            });
        });
    }

    private String currentAudioPath() {
        return loadedPath != null ? loadedPath : inputPath;
    }

    private void renderCustomPreset() {
        if (currentAudioPath() == null) {
            setStatus("Load audio before rendering an effect pack", true);
            return;
        }
        Object selected = customPresetSpinner.getSelectedItem();
        final String preset = selected == null ? "" : String.valueOf(selected);
        if (preset.isEmpty()) {
            setStatus("No custom preset selected", true);
            return;
        }
        final String input = currentAudioPath();
        final File output = new File(getCacheDir(), "xer-custom-" + sanitizeFilePart(preset) + ".wav");
        renderCustomButton.setEnabled(false);
        setStatus("Rendering custom effect pack…", false);
        audioExecutor.execute(() -> {
            String error = "";
            try {
                XerAudio.renderCustomPreset(input, output.getAbsolutePath(), preset);
            } catch (Exception failure) {
                error = failure.getMessage();
            }
            final String finalError = error == null ? "render failed" : error;
            runOnUiThread(() -> {
                renderCustomButton.setEnabled(true);
                if (finalError.isEmpty()) {
                    setStatus("Custom preset rendered", false);
                    addGeneratedTrack(output.getAbsolutePath(), "FX Pack · " + preset);
                } else {
                    setStatus("Custom preset failed: " + finalError, true);
                }
            });
        });
    }

    private void chooseScript() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        startActivityForResult(intent, PICK_SCRIPT_REQUEST);
    }

    private void loadScriptFile(String path, String displayName) {
        scriptStatusText.setText("Loading " + displayName + " through V8…");
        audioExecutor.execute(() -> {
            String error = "";
            List<String> ids = new ArrayList<>();
            try {
                JSONArray loaded = XerV8.loadScriptFile(path);
                for (int i = 0; i < loaded.length(); ++i) ids.add(loaded.optString(i));
            } catch (Exception failure) {
                error = failure.getMessage();
            }
            final String finalError = error == null ? "V8 load failed" : error;
            runOnUiThread(() -> {
                jsEffectIds.clear();
                jsEffectIds.addAll(ids);
                setSpinnerItems(jsEffectSpinner, jsEffectIds);
                if (finalError.isEmpty() && !ids.isEmpty()) {
                    scriptStatusText.setText(displayName + " loaded · " + ids.size() + " effect(s)");
                } else if (finalError.isEmpty()) {
                    scriptStatusText.setText(displayName + " loaded but registered no effects");
                } else {
                    scriptStatusText.setText("V8 load failed: " + finalError);
                }
            });
        });
    }

    private void loadBundledDemoEffects() {
        scriptStatusText.setText("Loading bundled JavaScript effects…");
        audioExecutor.execute(() -> {
            String error = "";
            List<String> ids = new ArrayList<>();
            try (InputStream input = getAssets().open("effects/xer_demo_effects.js")) {
                ByteArrayOutputStream bytes = new ByteArrayOutputStream();
                byte[] chunk = new byte[16 * 1024];
                int read;
                while ((read = input.read(chunk)) >= 0) bytes.write(chunk, 0, read);
                String source = new String(bytes.toByteArray(), java.nio.charset.StandardCharsets.UTF_8);
                JSONArray loaded = XerV8.loadScript("xer_demo_effects.js", source);
                for (int i = 0; i < loaded.length(); ++i) ids.add(loaded.optString(i));
            } catch (Exception failure) {
                error = failure.getMessage();
            }
            final String finalError = error == null ? "V8 load failed" : error;
            runOnUiThread(() -> {
                jsEffectIds.clear();
                jsEffectIds.addAll(ids);
                setSpinnerItems(jsEffectSpinner, jsEffectIds);
                if (finalError.isEmpty()) {
                    scriptStatusText.setText("Bundled effects loaded · " + ids.size() + " effect(s)");
                } else {
                    scriptStatusText.setText("V8 load failed: " + finalError);
                }
            });
        });
    }

    private void renderJsEffect() {
        if (currentAudioPath() == null) {
            setStatus("Load audio before rendering a JS effect", true);
            return;
        }
        Object selected = jsEffectSpinner.getSelectedItem();
        final String id = selected == null ? "" : String.valueOf(selected);
        if (id.isEmpty()) {
            setStatus("No V8 effect selected", true);
            return;
        }
        final String input = currentAudioPath();
        final File output = new File(getCacheDir(), "xer-js-" + sanitizeFilePart(id) + ".wav");
        final String paramsText = jsParamsInput.getText().toString().trim();
        final JSONObject parameters;
        try {
            parameters = new JSONObject(paramsText.isEmpty() ? "{}" : paramsText);
        } catch (JSONException failure) {
            setStatus("JS parameters must be a JSON object", true);
            return;
        }
        renderJsButton.setEnabled(false);
        setStatus("Rendering JavaScript effect through V8…", false);
        audioExecutor.execute(() -> {
            String error = "";
            try {
                XerV8.renderEffect(id, input, output.getAbsolutePath(), parameters);
            } catch (Exception failure) {
                error = failure.getMessage();
            }
            final String finalError = error == null ? "V8 render failed" : error;
            runOnUiThread(() -> {
                renderJsButton.setEnabled(true);
                if (finalError.isEmpty()) {
                    setStatus("JavaScript effect rendered", false);
                    addGeneratedTrack(output.getAbsolutePath(), "V8 FX · " + id);
                } else {
                    setStatus("V8 render failed: " + finalError, true);
                }
            });
        });
    }

    private void runApiOperation() {
        final String module = apiModuleInput.getText().toString().trim();
        final String operation = apiOperationInput.getText().toString().trim();
        final String payload = apiPayloadInput.getText().toString().trim();
        apiOutputText.setText("Running…");
        audioExecutor.execute(() -> {
            String response;
            try {
                new JSONObject(payload.isEmpty() ? "{}" : payload);
                response = XerNative.invoke(module, operation, payload.isEmpty() ? "{}" : payload);
            } catch (JSONException failure) {
                response = "{\"ok\":false,\"error\":\"invalid JSON payload\"}";
            } catch (Exception failure) {
                response = "{\"ok\":false,\"error\":" + JSONObject.quote(failure.getMessage()) + "}";
            }
            final String finalResponse = response;
            runOnUiThread(() -> apiOutputText.setText(finalResponse));
        });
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
            pauseButton.setText("❚❚");
            if (duration > 0.0 && position >= duration - 0.05) {
                setStatus("Finished. Press Play to replay or Next for another queue item.", false);
            }
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (resultCode != RESULT_OK || data == null) return;
        if (requestCode == PICK_SCRIPT_REQUEST) {
            Uri uri = data.getData();
            if (uri == null) return;
            final String displayName = queryDisplayName(uri);
            audioExecutor.execute(() -> {
                final String copied = copyUriToCache(uri, displayName, "js");
                runOnUiThread(() -> {
                    if (copied == null) scriptStatusText.setText("Could not copy selected JavaScript file");
                    else {
                        scriptPath = copied;
                        loadScriptFile(copied, displayName);
                    }
                });
            });
            return;
        }
        if (requestCode != PICK_AUDIO_REQUEST) return;

        List<Uri> uris = new ArrayList<>();
        ClipData clipData = data.getClipData();
        if (clipData != null) {
            for (int i = 0; i < clipData.getItemCount(); ++i) uris.add(clipData.getItemAt(i).getUri());
        } else if (data.getData() != null) {
            uris.add(data.getData());
        }
        if (uris.isEmpty()) return;

        selectButton.setEnabled(false);
        setStatus("Copying playlist into application cache…", false);
        audioExecutor.execute(() -> {
            List<Track> imported = new ArrayList<>();
            for (Uri uri : uris) {
                String name = queryDisplayName(uri);
                String copied = copyUriToCache(uri, name, "audio");
                if (copied != null) imported.add(new Track(copied, name));
            }
            runOnUiThread(() -> {
                selectButton.setEnabled(true);
                if (imported.isEmpty()) {
                    setStatus("Could not copy selected audio", true);
                    return;
                }
                queue.clear();
                queue.addAll(imported);
                queueIndex = 0;
                updateQueueText();
                loadTrack(queue.get(0), false);
            });
        });
    }

    private String copyUriToCache(Uri uri, String displayName, String fallbackExtension) {
        String extension = fallbackExtension;
        int dot = displayName.lastIndexOf('.');
        if (dot >= 0 && dot + 1 < displayName.length()) {
            extension = displayName.substring(dot + 1).replaceAll("[^A-Za-z0-9]", "");
        }
        if (extension.isEmpty() || extension.length() > 8) extension = fallbackExtension;
        File target = new File(getCacheDir(), "xer-input-" + uri.toString().hashCode() + "." + extension);
        try (InputStream input = getContentResolver().openInputStream(uri);
             FileOutputStream output = new FileOutputStream(target)) {
            if (input == null) return null;
            byte[] buffer = new byte[128 * 1024];
            int read;
            while ((read = input.read(buffer)) >= 0) output.write(buffer, 0, read);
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
                    if (value != null && !value.isEmpty()) return value;
                }
            }
        } catch (RuntimeException ignored) {
        }
        return "Selected file";
    }

    private void updateQueueText() {
        if (queue.isEmpty()) {
            queueText.setText("Queue empty");
            return;
        }
        StringBuilder names = new StringBuilder();
        int count = Math.min(3, queue.size());
        for (int i = 0; i < count; ++i) {
            if (i > 0) names.append(" · ");
            names.append(queue.get(i).name);
        }
        if (queue.size() > count) names.append(" · +").append(queue.size() - count);
        queueText.setText("Queue " + (queueIndex + 1) + "/" + queue.size() + " — " + names);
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

    private static String sanitizeFilePart(String value) {
        String out = value.replaceAll("[^A-Za-z0-9_.-]+", "-");
        return out.isEmpty() ? "effect" : out;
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
