package com.obsidiancore.studio;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import java.io.ByteArrayOutputStream;
import java.io.File;

/**
 * Turns whatever image the user picked into a square launcher icon PNG that can be
 * dropped straight into the exported APK's mipmap entries.
 */
final class IconBuilder {
    private IconBuilder() {}

    static final int SIZE = 512;

    static byte[] png(File src) {
        if (src == null || !src.isFile()) return null;
        BitmapFactory.Options opts = new BitmapFactory.Options();
        opts.inPreferredConfig = Bitmap.Config.ARGB_8888;
        Bitmap decoded = BitmapFactory.decodeFile(src.getAbsolutePath(), opts);
        if (decoded == null) return null;
        Bitmap square = Bitmap.createBitmap(SIZE, SIZE, Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(square);
        // Centre-crop to a square so nothing is distorted, then scale to 512x512.
        int side = Math.min(decoded.getWidth(), decoded.getHeight());
        int left = (decoded.getWidth() - side) / 2;
        int top = (decoded.getHeight() - side) / 2;
        Paint paint = new Paint(Paint.FILTER_BITMAP_FLAG | Paint.ANTI_ALIAS_FLAG);
        canvas.drawBitmap(decoded, new Rect(left, top, left + side, top + side),
                          new Rect(0, 0, SIZE, SIZE), paint);
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        square.compress(Bitmap.CompressFormat.PNG, 100, out);
        if (square != decoded) square.recycle();
        decoded.recycle();
        return out.toByteArray();
    }
}
