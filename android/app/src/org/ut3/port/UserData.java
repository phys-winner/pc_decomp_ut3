package org.ut3.port;

import android.content.Context;
import android.os.Build;
import android.os.Environment;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.channels.FileLock;
import java.nio.file.FileAlreadyExistsException;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.NoSuchFileException;
import java.nio.file.attribute.BasicFileAttributes;

/** Public saves survive APK removal. Keep the app-owned originals as a rollback copy. */
final class UserData {
    private static final String MARKER = ".public-storage-v1";

    static File root(Context context) throws IOException {
        if (Build.VERSION.SDK_INT >= 30 ? Environment.isExternalStorageManager() :
                context.checkSelfPermission("android.permission.WRITE_EXTERNAL_STORAGE") == 0)
            return new File(Environment.getExternalStorageDirectory(), "UT3");
        File legacy = context.getExternalFilesDir(null);
        if (legacy == null) throw new IOException("App storage is unavailable");
        return legacy;
    }

    static File directory(Context context) throws IOException { return new File(root(context), "userdata"); }

    /** The launcher calls this on its initialization worker, before reading settings or starting the game. */
    static File prepare(Context context) throws IOException {
        File root = root(context), legacy = context.getExternalFilesDir(null);
        if (legacy == null) throw new IOException("App storage is unavailable");
        if (!root.equals(legacy))
            migrate(new File(legacy, "userdata"), new File(root, "userdata"),
                new File(context.getFilesDir(), "userdata-migration.lock"));
        return root;
    }

    static synchronized void migrate(File source, File target, File lockPath) throws IOException {
        ensureDirectory(target.getParentFile());
        ensureDirectory(target);
        // Launcher, game and crash monitor have separate processes. Only one may copy at a time.
        try (RandomAccessFile file = new RandomAccessFile(lockPath, "rw");
             FileLock lock = file.getChannel().lock()) {
            File marker = new File(target, MARKER);
            BasicFileAttributes done = attributes(marker);
            if (done != null) {
                if (!done.isRegularFile()) throw new IOException("Invalid userdata migration marker: " + marker);
                if (done.size() == 1) return;
            }
            copyMissing(source, target);
            try (FileOutputStream out = new FileOutputStream(marker)) {
                out.write(1);
                out.getFD().sync();
            }
        }
    }

    private static BasicFileAttributes attributes(File path) throws IOException {
        try { return Files.readAttributes(path.toPath(), BasicFileAttributes.class, LinkOption.NOFOLLOW_LINKS); }
        catch (NoSuchFileException missing) { return null; }
    }

    private static void ensureDirectory(File path) throws IOException {
        BasicFileAttributes attrs = attributes(path);
        if (attrs == null) {
            if (!path.mkdirs() && !path.isDirectory()) throw new IOException("Cannot create " + path);
            attrs = attributes(path);
        }
        if (attrs == null || !attrs.isDirectory()) throw new IOException("Not a userdata directory: " + path);
    }

    private static void copyMissing(File source, File target) throws IOException {
        BasicFileAttributes attrs = attributes(source);
        if (attrs == null) return;
        if (attrs.isDirectory()) {
            ensureDirectory(target);
            File[] entries = source.listFiles();
            if (entries == null) throw new IOException("Cannot list " + source);
            for (File entry : entries)
                if (!entry.getName().equals(MARKER)) copyMissing(entry, new File(target, entry.getName()));
        } else if (attrs.isRegularFile()) {
            BasicFileAttributes existing = attributes(target);
            if (existing != null) {
                if (!existing.isRegularFile()) throw new IOException("Conflicting userdata file: " + target);
                return;
            }
            // Publish only a complete file: an interrupted copy must remain retryable.
            File temporary = File.createTempFile(".ut3-migrate-", ".tmp", target.getParentFile());
            try {
                try (FileInputStream in = new FileInputStream(source);
                     FileOutputStream out = new FileOutputStream(temporary)) {
                    byte[] buffer = new byte[65536];
                    int count;
                    while ((count = in.read(buffer)) != -1) out.write(buffer, 0, count);
                    out.getFD().sync();
                }
                try { Files.move(temporary.toPath(), target.toPath()); }
                catch (FileAlreadyExistsException appeared) {
                    BasicFileAttributes winner = attributes(target);
                    if (winner == null || !winner.isRegularFile()) throw appeared;
                }
            } finally { Files.deleteIfExists(temporary.toPath()); }
        } else {
            throw new IOException("Unsupported userdata migration source: " + source);
        }
    }
}
