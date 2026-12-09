"""Exercise the production one-time migration with real files and separate JVMs."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

CONTEXT = """
package android.content;
import java.io.File;
public class Context {
    public File legacy, internal; public int permission;
    public File getExternalFilesDir(String type) { return legacy; }
    public File getFilesDir() { return internal; }
    public int checkSelfPermission(String name) { return permission; }
}
"""
BUILD = """
package android.os;
public class Build { public static class VERSION { public static int SDK_INT = 30; } }
"""
ENVIRONMENT = """
package android.os;
import java.io.File;
public class Environment {
    public static boolean allowed;
    public static File external;
    public static boolean isExternalStorageManager() { return allowed; }
    public static File getExternalStorageDirectory() { return external; }
}
"""
CHECK = r"""
package org.ut3.port;
import java.io.*;
import java.nio.file.*;
import java.nio.charset.StandardCharsets;
import java.util.*;
import android.content.Context;
import android.os.Build;
import android.os.Environment;
public class UserDataCheck {
    static Path base;
    static Path put(Path path, String text) throws IOException {
        Files.createDirectories(path.getParent());
        Files.write(path, text.getBytes(StandardCharsets.UTF_8)); return path;
    }
    static String read(Path path) throws IOException { return new String(Files.readAllBytes(path), StandardCharsets.UTF_8); }
    static void migrate(Path source, Path target) throws IOException {
        UserData.migrate(source.toFile(), target.toFile(), base.resolve("migration.lock").toFile());
    }
    public static void main(String[] args) throws Exception {
        base = Paths.get(args[0]);
        if (args.length > 1) {
            migrate(base.resolve("old"), base.resolve("new"));
            return;
        }
        Path old = base.resolve("old"), target = base.resolve("new");
        String config = "Documents/My Games/Unreal Tournament 3/UTGame/Config/UTAndroidPort.ini";
        put(old.resolve(config), "[AndroidPort.AndroidPortSettings]\nrenderer=vulkan\nlanguage=RUS\n");
        put(old.resolve("save/campaign.ue3profile"), "campaign-save");
        put(old.resolve("layout.ini"), "old-layout");
        put(target.resolve("layout.ini"), "new-layout");
        put(old.resolve("empty"), "");
        Files.createDirectories(old.resolve("empty-directory"));
        // A source marker must not suppress migration on the new installation.
        put(old.resolve(".public-storage-v1"), "1");
        migrate(old, target);
        assert read(target.resolve(config)).equals(read(old.resolve(config)));
        assert read(target.resolve("save/campaign.ue3profile")).equals("campaign-save");
        assert read(target.resolve("layout.ini")).equals("new-layout");
        assert read(old.resolve("layout.ini")).equals("old-layout");
        assert Files.size(target.resolve("empty")) == 0 && Files.isDirectory(target.resolve("empty-directory"));
        assert Files.size(target.resolve(".public-storage-v1")) == 1;
        put(old.resolve("late-save"), "must not be copied after completion");
        Files.delete(target.resolve("empty"));
        migrate(old, target);
        assert !Files.exists(target.resolve("late-save")) && !Files.exists(target.resolve("empty"));

        Path retryOld = base.resolve("retry-old"), retry = base.resolve("retry");
        put(retryOld.resolve("blocked"), "file");
        Files.createDirectories(retry.resolve("blocked"));
        put(retry.resolve(".public-storage-v1"), "");
        try { migrate(retryOld, retry); throw new AssertionError("file/directory conflict accepted"); }
        catch (IOException expected) { }
        assert Files.size(retry.resolve(".public-storage-v1")) == 0;
        Files.delete(retry.resolve("blocked"));
        migrate(retryOld, retry);
        assert read(retry.resolve("blocked")).equals("file");
        assert Files.size(retry.resolve(".public-storage-v1")) == 1;

        Path fresh = base.resolve("fresh");
        migrate(base.resolve("absent"), fresh);
        put(base.resolve("absent/later"), "old data must not reappear");
        migrate(base.resolve("absent"), fresh);
        assert !Files.exists(fresh.resolve("later"));
        // A bad destination must fail without modifying the source or leaving a completion marker.
        Path bad = put(base.resolve("bad"), "occupied");
        try { migrate(old, bad); throw new AssertionError("file as root accepted"); }
        catch (IOException expected) { }
        assert read(bad).equals("occupied") && read(old.resolve("layout.ini")).equals("old-layout");

        Context context = new Context();
        context.internal = base.resolve("private").toFile(); context.internal.mkdirs();
        context.legacy = base.resolve("app-files").toFile();
        put(context.legacy.toPath().resolve("userdata/" + config), read(old.resolve(config)));
        Environment.external = base.resolve("sdcard").toFile();
        Environment.allowed = false;
        assert UserData.prepare(context).equals(context.legacy);
        assert !Files.exists(Environment.external.toPath());
        Environment.allowed = true;
        File root = UserData.prepare(context);
        assert root.equals(new File(Environment.external, "UT3"));
        assert UserData.directory(context).equals(new File(root, "userdata"));
        PortPreferences loaded = new PortPreferences(root);
        assert loaded.getString("renderer", "").equals("vulkan") && loaded.getString("language", "").equals("RUS");
        loaded.put("language", "INT"); loaded.save();
        UserData.prepare(context);
        assert new PortPreferences(root).getString("language", "").equals("INT");
        assert read(context.legacy.toPath().resolve("userdata/" + config)).contains("language=RUS");
        Build.VERSION.SDK_INT = 29; context.permission = -1;
        assert UserData.root(context).equals(context.legacy);
        context.permission = 0;
        assert UserData.prepare(context).equals(root);
        Build.VERSION.SDK_INT = 30; Environment.allowed = false; context.legacy = null;
        try { UserData.prepare(context); throw new AssertionError("missing storage accepted"); }
        catch (IOException expected) { }
        try (java.util.stream.Stream<Path> files = Files.walk(base)) {
            assert files.noneMatch(path -> path.getFileName().toString().startsWith(".ut3-migrate-"));
        }
        System.out.println("PASS userdata: nested saves, existing files, originals, one-time marker, retry, fresh install, permissions and real settings");
    }
}
"""


class UserDataTest(unittest.TestCase):
    def test_migration_and_cross_process_lock(self):
        java = Path(os.environ["JAVA_HOME"]) / "bin"
        with tempfile.TemporaryDirectory(prefix="ut3-userdata-") as temporary:
            folder = Path(temporary)
            sources = []
            for name, text in (("Context.java", CONTEXT), ("Build.java", BUILD),
                               ("Environment.java", ENVIRONMENT), ("UserDataCheck.java", CHECK)):
                path = folder / name
                path.write_text(text, encoding="utf-8")
                sources.append(path)
            subprocess.run([java / "javac.exe", "--release", "8", "-encoding", "UTF-8", "-d", folder,
                            *[ROOT / "android/app/src/org/ut3/port" / name for name in
                              ("UserData.java", "PortPreferences.java", "GameSettings.java", "GameFiles.java")],
                            *sources], check=True)
            command = [java / "java.exe", "-ea", "-cp", folder, "org.ut3.port.UserDataCheck"]
            subprocess.run([*command, folder], check=True)
            concurrent = folder / "concurrent"
            old = concurrent / "old"
            old.mkdir(parents=True)
            payload = bytes(range(256)) * 32768
            (old / "save.bin").write_bytes(payload)
            workers = [subprocess.Popen([*command, concurrent, "worker"]) for _ in range(3)]
            self.assertEqual([worker.wait(timeout=30) for worker in workers], [0, 0, 0])
            self.assertEqual((concurrent / "new/save.bin").read_bytes(), payload)
            self.assertEqual((old / "save.bin").read_bytes(), payload)


if __name__ == "__main__":
    unittest.main()
