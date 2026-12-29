package com.obsidiancore.studio;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.view.MotionEvent;
import android.view.View;

/**
 * Power slider: the same card as the reference screenshot - rounded card, bolt badge, a title in
 * accent blue, the active model under it, and a track whose filled part is blue with a white thumb.
 * Dragging shows a bubble above the thumb ("Speed 1.5x / More usage").
 *
 * The stop is not decoration: {@link #tokensFor(int)} is the answer budget handed to the local
 * model, so "Low" answers quickly and "Very high" thinks longer.
 */
final class EffortSliderView extends View {

    interface OnStopChanged {
        void onStopChanged(int stop);
    }

    static final String[] TITLES = {"Low", "Normal", "High", "Very high"};
    static final String[] SPEEDS = {"2.0x", "1.5x", "1.0x", "0.7x"};
    private static final int[] TOKENS = {256, 512, 1024, 2048};

    static int tokensFor(int stop) {
        return TOKENS[Math.max(0, Math.min(TOKENS.length - 1, stop))];
    }

    private static final int BG = Color.rgb(24, 28, 36);
    private static final int TRACK = Color.rgb(48, 56, 70);
    private static final int ACCENT = Color.rgb(59, 130, 246);
    private static final int TEXT = Color.rgb(226, 232, 240);
    private static final int MUTED = Color.rgb(148, 163, 184);

    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF rect = new RectF();
    private final Path bolt = new Path();
    private final float density;
    private int stop;
    private String modelName = "local model";
    private String samplingNote = "";
    private boolean dragging;
    private OnStopChanged listener;

    EffortSliderView(Context context, int startStop, String model) {
        super(context);
        density = context.getResources().getDisplayMetrics().density;
        stop = Math.max(0, Math.min(3, startStop));
        if (model != null && !model.isEmpty()) modelName = model;
    }

    void setOnStopChanged(OnStopChanged l) { listener = l; }

    void setModelName(String name) {
        if (name != null && !name.isEmpty()) {
            modelName = name;
            invalidate();
        }
    }

    /** Short line under the model name, e.g. "T 0.59 · 512 tokens", so a changed setting is visible. */
    void setSamplingNote(String note) {
        samplingNote = note == null ? "" : note;
        invalidate();
    }

    int getStop() { return stop; }

    private float dp(float v) { return v * density; }

    @Override
    protected void onMeasure(int widthSpec, int heightSpec) {
        setMeasuredDimension(MeasureSpec.getSize(widthSpec), (int) dp(74));
    }

    private float trackTop() { return dp(42); }
    private float trackLeft() { return dp(12); }
    private float trackRight() { return getWidth() - dp(12); }

    @Override
    protected void onDraw(Canvas c) {
        float w = getWidth();
        rect.set(0, 0, w, dp(66));
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(BG);
        c.drawRoundRect(rect, dp(12), dp(12), paint);

        // Badge with a bolt.
        float b = dp(28);
        rect.set(dp(10), dp(9), dp(10) + b, dp(9) + b);
        paint.setColor(Color.rgb(37, 44, 56));
        c.drawRoundRect(rect, dp(8), dp(8), paint);
        float cx = rect.centerX(), cy = rect.centerY(), s = b * 0.42f;
        bolt.reset();
        bolt.moveTo(cx + 0.10f * s, cy - 1.05f * s);
        bolt.lineTo(cx - 0.62f * s, cy + 0.16f * s);
        bolt.lineTo(cx - 0.02f * s, cy + 0.16f * s);
        bolt.close();
        bolt.moveTo(cx - 0.10f * s, cy + 1.05f * s);
        bolt.lineTo(cx + 0.62f * s, cy - 0.16f * s);
        bolt.lineTo(cx + 0.02f * s, cy - 0.16f * s);
        bolt.close();
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(ACCENT);
        c.drawPath(bolt, paint);

        // Title and model.
        float textX = dp(10) + b + dp(9);
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(ACCENT);
        paint.setTextSize(dp(15));
        c.drawText(TITLES[stop], textX, dp(24), paint);
        paint.setColor(MUTED);
        paint.setTextSize(dp(11));
        String sub = modelName.length() > 26 ? modelName.substring(0, 25) + ".." : modelName;
        String note = samplingNote.isEmpty() ? "" : "  " + samplingNote;
        String full = sub + note + "  >";
        float maxW = trackRight() - textX;
        while (paint.measureText(full) > maxW && sub.length() > 6) {
            sub = sub.substring(0, sub.length() - 1);
            full = sub + ".." + note + "  >";
        }
        c.drawText(full, textX, dp(38), paint);

        // Track.
        float top = trackTop(), h = dp(15), left = trackLeft(), right = trackRight();
        rect.set(left, top, right, top + h);
        paint.setColor(TRACK);
        c.drawRoundRect(rect, h / 2, h / 2, paint);
        float t = stop / 3f;
        float fillRight = Math.max(left + h, left + (right - left) * t);
        rect.set(left, top, fillRight, top + h);
        paint.setColor(ACCENT);
        c.drawRoundRect(rect, h / 2, h / 2, paint);
        for (int i = 0; i < 3 && fillRight - left > dp(46); i++) {
            paint.setColor(Color.argb(120, 255, 255, 255));
            c.drawCircle(left + dp(16) + i * dp(9), top + h / 2, dp(1.3f), paint);
        }
        // Thumb.
        float thumbR = Math.max(dp(9), h * 0.62f);
        float thumbX = left + (right - left) * t;
        thumbX = Math.max(left + thumbR * 0.5f, Math.min(right - thumbR * 0.5f, thumbX));
        float thumbY = top + h / 2;
        paint.setColor(Color.argb(60, 0, 0, 0));
        c.drawCircle(thumbX, thumbY, thumbR + dp(1), paint);
        paint.setColor(Color.WHITE);
        c.drawCircle(thumbX, thumbY, thumbR, paint);

        if (dragging) {
            float bw = dp(132), bh = dp(36);
            float bx = Math.max(0, Math.min(w - bw, thumbX - bw / 2));
            float by = dp(2);
            rect.set(bx, by, bx + bw, by + bh);
            paint.setColor(Color.rgb(15, 20, 28));
            c.drawRoundRect(rect, dp(9), dp(9), paint);
            paint.setColor(TEXT);
            paint.setTextSize(dp(12));
            c.drawText("Speed " + SPEEDS[stop], bx + dp(9), by + dp(14), paint);
            paint.setColor(MUTED);
            paint.setTextSize(dp(10));
            c.drawText("More usage", bx + dp(9), by + dp(28), paint);
        }
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        float left = trackLeft(), right = trackRight();
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_MOVE: {
                dragging = true;
                float span = Math.max(1f, right - left);
                float t = Math.max(0f, Math.min(1f, (e.getX() - left) / span));
                int next = Math.round(t * 3f);
                if (next != stop) {
                    stop = next;
                    if (listener != null) listener.onStopChanged(stop);
                }
                invalidate();
                return true;
            }
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_CANCEL:
                dragging = false;
                invalidate();
                return true;
            default:
                return super.onTouchEvent(e);
        }
    }
}
