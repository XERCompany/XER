package com.xer.xerapiconsole;

import android.app.Activity;
import android.os.Bundle;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import com.xer.nativesdk.XerNative;
import com.xer.nativesdk.XerBuffer;
import com.xer.nativesdk.XerCache;
import com.xer.nativesdk.XerMedia;
import com.xer.nativesdk.XerPasswords;
import com.xer.nativesdk.XerSkia;
import com.xer.nativesdk.XerTerminal;
import com.xer.nativesdk.XerText;

import org.json.JSONArray;
import org.json.JSONObject;

public class MainActivity extends Activity {
    private TextView output;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(32, 32, 32, 32);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(root);
        setContentView(scroll);

        TextView title = new TextView(this);
        title.setText("XER API Console\nExtended Java/JNI surface");
        title.setTextSize(20f);
        root.addView(title);

        Button run = new Button(this);
        run.setText("Run API smoke test");
        root.addView(run);
        output = new TextView(this);
        output.setText("Ready");
        root.addView(output);

        run.setOnClickListener(v -> {
            output.setText("Running...");
            new Thread(this::runSmokeTest).start();
        });
    }

    private void runSmokeTest() {
        String resultText;
        try {
            JSONObject catalog = XerNative.catalogObject();
            JSONArray modules = catalog.getJSONArray("modules");
            String normalized = XerText.normalize("  XER Cafe  ");
            String lower = XerText.lower(normalized.trim());
            String password = XerPasswords.generate(24, true, true, true, true);
            JSONArray graphCatalog = com.xer.nativesdk.XerGraph.catalog();
            JSONObject skia = XerSkia.capabilities();
            XerCache.writeText("smoke", "api", "value", "ok", true);
            String cacheValue = XerCache.readText("smoke", "api", "value", true);
            byte[] joined = XerBuffer.concat(new byte[]{1, 2}, new byte[]{3, 4});
            XerTerminal.writeLine("api-console-smoke");
            boolean terminalOk = XerTerminal.snapshotPlainText(false).contains("api-console-smoke");
            resultText = "Catalog modules: " + modules.length()
                    + "\nText normalize/lower: " + lower
                    + "\nGenerated password length: " + password.length()
                    + "\nNodeGraph types: " + graphCatalog.length()
                    + "\nSkia native raster: " + skia.optBoolean("nativeRaster")
                    + "\nCache value/concat bytes/terminal: " + cacheValue + "/" + joined.length + "/" + terminalOk
                    + "\nFFmpeg summary: " + XerMedia.summary()
                    + "\n\n" + catalog.toString(2);
        } catch (Exception error) {
            resultText = "XER API smoke test failed:\n" + error.getMessage();
        }
        final String text = resultText;
        runOnUiThread(() -> output.setText(text));
    }
}
