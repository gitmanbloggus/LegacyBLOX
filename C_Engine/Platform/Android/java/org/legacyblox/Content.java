/*
    The client content (textures, sounds, fonts...) an app built with it carries
    in assets/content. The engine reads ordinary files, so it is unpacked into
    the app's own storage on the first start, and again after an update.
*/
package org.legacyblox;

import android.content.Context;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.Enumeration;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

final class Content {
    private static final String INSIDE = "assets/content/";

    // The folder it is unpacked in, or null if this app carries none (or there
    // was no room for it).
    static String unpack(Context context) {
        File apk = new File(context.getApplicationInfo().sourceDir);
        File folder = new File(context.getFilesDir(), "content");
        File done = new File(context.getFilesDir(), "content.done");     // written last
        String stamp = apk.length() + " " + apk.lastModified();
        if (folder.isDirectory() && stamp.equals(read(done))) return folder.getAbsolutePath();
        done.delete();
        remove(folder);
        ZipFile zip = null;
        try {
            // (read from the APK itself: before Android 2.3 the asset manager
            // couldn't open compressed files over 1 MB)
            zip = new ZipFile(apk);
            byte[] block = new byte[16384];
            int files = 0;
            for (Enumeration<? extends ZipEntry> e = zip.entries(); e.hasMoreElements(); ) {
                ZipEntry entry = e.nextElement();
                String name = entry.getName();
                if (!name.startsWith(INSIDE) || entry.isDirectory() || name.indexOf("..") >= 0) continue;
                File to = new File(folder, name.substring(INSIDE.length()));
                to.getParentFile().mkdirs();
                InputStream in = zip.getInputStream(entry);
                try {
                    OutputStream out = new FileOutputStream(to);
                    try {
                        for (int n; (n = in.read(block)) > 0; ) out.write(block, 0, n);
                    } finally {
                        out.close();
                    }
                } finally {
                    in.close();
                }
                files++;
            }
            if (files == 0) return null;
            OutputStream out = new FileOutputStream(done);
            try {
                out.write(stamp.getBytes());
            } finally {
                out.close();
            }
            Log.i("LegacyBLOX", "Unpacked " + files + " content files");
            return folder.getAbsolutePath();
        } catch (IOException ex) {
            Log.e("LegacyBLOX", "Couldn't unpack the content: " + ex);
            remove(folder);
            return null;
        } finally {
            if (zip != null) try { zip.close(); } catch (IOException ignored) { }
        }
    }

    private static String read(File file) {
        try {
            InputStream in = new FileInputStream(file);
            try {
                byte[] text = new byte[100];
                int n = in.read(text);
                return n > 0 ? new String(text, 0, n) : "";
            } finally {
                in.close();
            }
        } catch (IOException ex) {
            return "";
        }
    }

    private static void remove(File file) {
        File[] inside = file.listFiles();
        if (inside != null) for (File f : inside) remove(f);
        file.delete();
    }
}
