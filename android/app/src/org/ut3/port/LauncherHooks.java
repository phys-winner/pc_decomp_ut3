package org.ut3.port;

import android.content.Context;
import java.io.File;
import java.io.IOException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Locale;
import org.ut3.port.launcher.Launch;
import org.ut3.port.launcher.PortHooks;

/** The launcher's link to UT3's own settings (port.json "app.hooks"): the renderer is an option of
 *  the ANDROID tab in the game's settings, stored in UTAndroidPort.ini, so the launcher reads and
 *  writes it there and both always agree; the game language chosen there decides which
 *  localization GameSettings.validateLanguage requires. Runs in the launcher's process: no
 *  GameActivity, no native library. */
public final class LauncherHooks implements PortHooks {
    @Override public void migrate(Context context) {
        try { UserData.prepare(context); }
        catch (IOException error) { throw new IllegalStateException("Could not migrate UT3 userdata", error); }
    }

    @Override public String renderer(Context context) {
        try {
            return new PortPreferences(UserData.root(context)).getString("renderer", null);
        } catch (IOException error) {
            return null;
        }
    }

    @Override public void setRenderer(Context context, String mode) {
        try {
            PortPreferences preferences = new PortPreferences(UserData.prepare(context));
            preferences.put("renderer", mode);
            preferences.save();
        } catch (IOException error) {
            android.util.Log.w("UT3", "launcher: renderer setting: " + error);
        }
    }

    @Override public String rendererWarning(Context context, String mode, String gpu, String driver) {
        if (!"vulkan".equals(mode) || !gpu.toLowerCase(Locale.ROOT).contains("powervr")) return null;
        switch (Launch.language(context)) {
        case "ru": return "При сбое драйвера PowerVR глубина и трафарет очищаются отдельным проходом.";
        case "de": return "Bei betroffenen PowerVR-Treibern werden Tiefen- und Schablonenpuffer getrennt gelöscht.";
        case "pl": return "Na sterownikach PowerVR z tym błędem bufory głębi i szablonu są czyszczone w osobnym przebiegu.";
        default: return "Affected PowerVR drivers clear depth and stencil in a separate pass.";
        }
    }

    /** The chosen language's localization folder and startup package, as GameActivity checks them. */
    @Override public List<String> missing(Context context, String distribution, String part, File folder) {
        if (!"game".equals(part) || folder == null || !folder.isDirectory()) return Collections.emptyList();
        String language = "INT";
        try {
            String preferred = new PortPreferences(UserData.root(context)).getString("language", null);
            language = GameSettings.languageForLaunch(folder, preferred, java.util.Locale.getDefault());
        } catch (IOException error) {
            android.util.Log.w("UT3", "launcher: language setting: " + error);
        }
        List<String> missing = new ArrayList<>();
        File game = child(folder, "UTGame");
        File localization = child(child(game, "Localization"), language);
        if (localization == null || !localization.isDirectory()) missing.add("UTGame/Localization/" + language + "/");
        File startup = child(child(game, "CookedPC"), "Startup_" + language + ".upk");
        if (startup == null || !startup.isFile()) missing.add("UTGame/CookedPC/Startup_" + language + ".upk");
        return missing;
    }

    /** A child by name ignoring case, as Windows games expect; null if absent. */
    private static File child(File parent, String name) {
        if (parent == null) return null;
        File direct = new File(parent, name);
        if (direct.exists()) return direct;
        File[] children = parent.listFiles();
        if (children != null) for (File item : children) if (item.getName().equalsIgnoreCase(name)) return item;
        return null;
    }
}
