package com.xer.qrcodevision;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.util.AttributeSet;
import android.view.View;

/** Numbered QR outlines, barcode scan axes and the live document boundary. */
public final class QrOverlayView extends View {
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path path = new Path();
    private final float dp = getResources().getDisplayMetrics().density;
    private ScanFrame frame;
    private boolean document;
    private boolean photo;
    private int selected;

    public QrOverlayView(Context context, AttributeSet attrs) {
        super(context, attrs);
        paint.setStrokeJoin(Paint.Join.ROUND);
        paint.setStrokeCap(Paint.Cap.ROUND);
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTextSize(13 * dp);
        paint.setFakeBoldText(true);
    }

    void show(ScanFrame frame, boolean document, boolean photo, int selected) {
        this.frame = frame;
        this.document = document;
        this.photo = photo;
        this.selected = selected;
        invalidate();
    }

    void clear() {
        frame = null;
        invalidate();
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        if (frame == null) return;
        if (document) {
            drawShape(canvas, frame.page, -1, frame.stableFrames > 0);
        } else {
            for (int i = 0; i < frame.codes.size(); ++i) {
                drawShape(canvas, frame.codes.get(i).points, i, selected == i);
            }
        }
    }

    private void drawShape(Canvas canvas, float[] raw, int index, boolean active) {
        float[] points = frame.project(raw, getWidth(), getHeight(), photo);
        if (points == null) return;
        path.rewind();
        path.moveTo(points[0], points[1]);
        for (int i = 2; i < points.length; i += 2) path.lineTo(points[i], points[i + 1]);
        if (points.length == 8) path.close();
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth((active ? 5 : 4) * dp);
        paint.setColor(0x99000000);
        canvas.drawPath(path, paint);
        paint.setStrokeWidth((active ? 3 : 2) * dp);
        paint.setColor(getContext().getColor(active ? R.color.xer_success : R.color.xer_secondary));
        canvas.drawPath(path, paint);
        if (index < 0 || frame.codes.size() == 1) return;
        float r = 12 * dp;
        float x = Math.max(r, Math.min(getWidth() - r, points[0]));
        float y = Math.max(r, Math.min(getHeight() - r, points[1]));
        paint.setStyle(Paint.Style.FILL);
        canvas.drawCircle(x, y, r, paint);
        paint.setColor(0xff09090b);
        canvas.drawText(String.valueOf(index + 1), x, y - (paint.ascent() + paint.descent()) / 2, paint);
    }
}
