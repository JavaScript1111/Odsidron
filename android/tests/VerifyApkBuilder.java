package com.obsidiancore.studio;

import java.io.ByteArrayOutputStream;
import java.io.DataOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.zip.CRC32;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

public final class VerifyApkBuilder {
    public static void main(String[] args) throws Exception {
        if (args.length < 2) {
            System.err.println("Usage: VerifyApkBuilder <base-apk> <out-apk>");
            System.exit(2);
        }
        File baseApk = new File(args[0]);
        File outApk = new File(args[1]);
        File tmpProj = new File(outApk.getParentFile() != null ? outApk.getParentFile() : new File("."), "ci_sample_game");
        tmpProj.mkdirs();

        try (FileOutputStream fos = new FileOutputStream(new File(tmpProj, "main.obs"))) {
            fos.write("fn on_start()\nend\nfn on_update(dt)\nend\n".getBytes(StandardCharsets.UTF_8));
        }
        try (FileOutputStream fos = new FileOutputStream(new File(tmpProj, "scene.json"))) {
            fos.write("{\"is3D\":true,\"nodes\":[]}".getBytes(StandardCharsets.UTF_8));
        }

        byte[] markerIcon = markerPng();

        ApkBuilder.BuildOptions opts = new ApkBuilder.BuildOptions();
        opts.appName = "Space Demo";
        opts.versionName = "3.2.1";
        opts.versionCode = 42;
        opts.iconPng = markerIcon;

        ApkBuilder.SigningIdentity id = ApkBuilder.generateIdentity();
        ApkBuilder.BuildResult res = ApkBuilder.build(
            baseApk, tmpProj, "SpaceDemo", true, outApk, id, false, opts);

        System.out.println("Built standalone APK: " + res.apkFile.getAbsolutePath()
            + " pkg=" + res.packageId
            + " scripts=" + res.compiledScripts
            + " files=" + res.totalFiles);

        if (!"com.obsidiancore.game.space_demo".equals(res.packageId)) {
            throw new AssertionError("Unexpected packageId: " + res.packageId);
        }
        if (res.compiledScripts != 1 || res.totalFiles != 2) {
            throw new AssertionError("Unexpected counts: scripts=" + res.compiledScripts + " files=" + res.totalFiles);
        }

        List<String> iconEntries = new ArrayList<>();
        try (ZipFile zip = new ZipFile(outApk)) {
            java.util.Enumeration<? extends ZipEntry> en = zip.entries();
            while (en.hasMoreElements()) {
                ZipEntry ze = en.nextElement();
                if (ze.isDirectory()) continue;
                if (!ze.getName().startsWith("res/")) continue;
                byte[] data;
                try (InputStream in = zip.getInputStream(ze)) {
                    data = in.readAllBytes();
                }
                if (java.util.Arrays.equals(data, markerIcon)) iconEntries.add(ze.getName());
            }
        }
        System.out.println("Entries carrying the picked icon: " + iconEntries);
        if (iconEntries.isEmpty()) {
            throw new AssertionError("The chosen icon was not written into any res/ entry");
        }
    }

    // A 1x1 magenta PNG, so the verifier can prove the exporter replaced the launcher
    // icon pixels without needing the Android graphics stack.
    private static byte[] markerPng() throws Exception {
        byte[] ihdr = {
            0x00, 0x00, 0x00, 0x01,             // width 1
            0x00, 0x00, 0x00, 0x01,             // height 1
            0x08, 0x06, 0x00, 0x00, 0x00        // 8-bit RGBA, no interlace
        };
        byte[] raw = {0x00, (byte) 0xFF, 0x00, (byte) 0xFF, (byte) 0xFF}; // filter + pixel
        ByteArrayOutputStream idat = new ByteArrayOutputStream();
        java.util.zip.Deflater deflater = new java.util.zip.Deflater();
        deflater.setInput(raw);
        deflater.finish();
        byte[] buf = new byte[64];
        while (!deflater.finished()) {
            int n = deflater.deflate(buf);
            idat.write(buf, 0, n);
        }
        deflater.end();

        ByteArrayOutputStream out = new ByteArrayOutputStream();
        out.write(new byte[]{(byte) 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A});
        out.write(pngChunk("IHDR", ihdr));
        out.write(pngChunk("IDAT", idat.toByteArray()));
        out.write(pngChunk("IEND", new byte[0]));
        return out.toByteArray();
    }

    private static byte[] pngChunk(String type, byte[] data) throws Exception {
        ByteArrayOutputStream body = new ByteArrayOutputStream();
        try (DataOutputStream dos = new DataOutputStream(body)) {
            dos.write(type.getBytes(StandardCharsets.US_ASCII));
            dos.write(data);
        }
        byte[] typed = body.toByteArray();
        CRC32 crc = new CRC32();
        crc.update(typed, 0, typed.length);
        ByteArrayOutputStream chunk = new ByteArrayOutputStream();
        try (DataOutputStream dos = new DataOutputStream(chunk)) {
            dos.writeInt(data.length);
            dos.write(typed);
            dos.writeInt((int) crc.getValue());
        }
        return chunk.toByteArray();
    }
}
