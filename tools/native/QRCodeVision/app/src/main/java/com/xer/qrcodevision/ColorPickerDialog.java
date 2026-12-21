package com.xer.qrcodevision;

import android.app.AlertDialog;
import android.content.Context;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import android.widget.TextView;

import java.util.Locale;

/** Compact HSV color picker used by the QR style panel. */
public final class ColorPickerDialog {
    public interface Listener {
        void onColor(int color);
    }

    private ColorPickerDialog() {
    }

    public static void show(Context context, String title, int initialColor, Listener listener) {
        final float[] hsv = new float[3];
        Color.colorToHSV(initialColor, hsv);

        final LinearLayout root = new LinearLayout(context);
        root.setOrientation(LinearLayout.VERTICAL);
        final int pad = dp(context, 18);
        root.setPadding(pad, pad, pad, dp(context, 8));

        final View preview = new View(context);
        final LinearLayout.LayoutParams previewParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(context, 62));
        preview.setLayoutParams(previewParams);
        root.addView(preview);

        final TextView hex = new TextView(context);
        hex.setTextSize(14);
        hex.setPadding(0, dp(context, 8), 0, dp(context, 4));
        root.addView(hex);

        final SeekBar hue = slider(context, root, context.getString(R.string.hue), 360, Math.round(hsv[0]));
        final SeekBar saturation = slider(context, root, context.getString(R.string.saturation), 100, Math.round(hsv[1] * 100));
        final SeekBar value = slider(context, root, context.getString(R.string.brightness), 100, Math.round(hsv[2] * 100));

        final int[] selected = {initialColor};
        final Runnable refresh = () -> {
            hsv[0] = hue.getProgress() % 360;
            hsv[1] = saturation.getProgress() / 100.0f;
            hsv[2] = value.getProgress() / 100.0f;
            selected[0] = Color.HSVToColor(hsv);
            final GradientDrawable swatch = new GradientDrawable();
            swatch.setColor(selected[0]);
            swatch.setCornerRadius(dp(context, 14));
            swatch.setStroke(dp(context, 1), 0xFF3F3F46);
            preview.setBackground(swatch);
            hex.setText(String.format(Locale.US, "#%06X", selected[0] & 0xFFFFFF));
        };
        final SeekBar.OnSeekBarChangeListener watcher = new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                refresh.run();
            }
            @Override public void onStartTrackingTouch(SeekBar seekBar) {
            }
            @Override public void onStopTrackingTouch(SeekBar seekBar) {
            }
        };
        hue.setOnSeekBarChangeListener(watcher);
        saturation.setOnSeekBarChangeListener(watcher);
        value.setOnSeekBarChangeListener(watcher);
        refresh.run();

        new AlertDialog.Builder(context)
                .setTitle(title)
                .setView(root)
                .setNegativeButton(context.getString(R.string.cancel), null)
                .setPositiveButton(context.getString(R.string.select), (dialog, which) -> listener.onColor(selected[0]))
                .show();
    }

    private static SeekBar slider(Context context, LinearLayout root, String label, int max, int progress) {
        final TextView text = new TextView(context);
        text.setText(label);
        text.setTextSize(12);
        text.setPadding(0, dp(context, 7), 0, 0);
        root.addView(text);
        final SeekBar bar = new SeekBar(context);
        bar.setMax(max);
        bar.setProgress(progress);
        root.addView(bar);
        return bar;
    }

    private static int dp(Context context, int value) {
        return Math.round(value * context.getResources().getDisplayMetrics().density);
    }
}
