package com.xer.qrcodevision;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.util.AttributeSet;
import android.view.View;

import androidx.annotation.Nullable;

/** Draws the QR crop window: everything outside the detected code is dimmed. */
public final class QrOverlayView extends View {
    private final Paint dimPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint fillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint strokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path overlayPath = new Path();
    private final Path cropPath = new Path();
    private float[] points;
    private long updatedAt;

    public QrOverlayView(Context context) {
        super(context);
        init();
    }

    public QrOverlayView(Context context, @Nullable AttributeSet attrs) {
        super(context, attrs);
        init();
    }

    public QrOverlayView(Context context, @Nullable AttributeSet attrs, int defStyleAttr) {
        super(context, attrs, defStyleAttr);
        init();
    }

    private void init() {
        dimPaint.setColor(0xB3000000);
        dimPaint.setStyle(Paint.Style.FILL);
        fillPaint.setColor(0x22A78BFA);
        fillPaint.setStyle(Paint.Style.FILL);
        strokePaint.setColor(0xFFA78BFA);
        strokePaint.setStyle(Paint.Style.STROKE);
        strokePaint.setStrokeWidth(5.0f);
        strokePaint.setStrokeJoin(Paint.Join.ROUND);
        setLayerType(View.LAYER_TYPE_SOFTWARE, null);
    }

    public void setQr(float[] viewPoints) {
        if (viewPoints != null && viewPoints.length >= 8) {
            float cx = 0.0f;
            float cy = 0.0f;
            for (int i = 0; i < 4; ++i) {
                cx += viewPoints[i * 2] * 0.25f;
                cy += viewPoints[i * 2 + 1] * 0.25f;
            }
            points = new float[8];
            for (int i = 0; i < 4; ++i) {
                points[i * 2] = cx + (viewPoints[i * 2] - cx) * 1.16f;
                points[i * 2 + 1] = cy + (viewPoints[i * 2 + 1] - cy) * 1.16f;
            }
        } else {
            points = null;
        }
        updatedAt = System.currentTimeMillis();
        invalidate();
    }

    public void clearQr() {
        points = null;
        invalidate();
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        final float[] active = points;
        if (active == null || active.length < 8) return;
        if (System.currentTimeMillis() - updatedAt > 1200) {
            points = null;
            invalidate();
            return;
        }

        cropPath.reset();
        cropPath.moveTo(active[0], active[1]);
        cropPath.lineTo(active[2], active[3]);
        cropPath.lineTo(active[4], active[5]);
        cropPath.lineTo(active[6], active[7]);
        cropPath.close();

        overlayPath.reset();
        overlayPath.addRect(0, 0, getWidth(), getHeight(), Path.Direction.CW);
        overlayPath.addPath(cropPath);
        overlayPath.setFillType(Path.FillType.EVEN_ODD);

        canvas.drawPath(overlayPath, dimPaint);
        canvas.drawPath(cropPath, fillPaint);
        canvas.drawPath(cropPath, strokePaint);
    }
}
