package org.ut3.port;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.charset.Charset;
import java.nio.ByteBuffer;
import java.nio.file.AtomicMoveNotSupportedException;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Arrays;
import java.util.Collections;

final class GameSettings {
    // First match wins; percentages affect the scene, never ResX/ResY or the HUD.
    private static final String[][] RENDER_SCALE_TIERS = {
        {"50", ".*\\bmali[ -]?t[0-9]+\\b.*|.*\\badreno\\D*(?:[34][0-9]{2}|505|506)\\b.*|.*\\bpowervr\\s+(?:rogue\\s+)?(?:ge[0-9]+|gx6[0-9]*)\\b.*"},
        {"75", ".*\\bmali[ -]?g(?:51|52|57|71|72|76)\\b.*\\b(?:mc|mp)\\s*[1-4]\\b.*|.*\\badreno\\D*(?:5[0-9]{2}|610|612)\\b.*"},
        {"100", ".*"}
    };

    static int defaultRenderScale(String gpu) {
        String name = gpu == null ? "" : gpu.toLowerCase(Locale.ROOT);
        for (String[] tier : RENDER_SCALE_TIERS)
            if (name.matches(tier[1])) return Integer.parseInt(tier[0]);
        return 100;
    }

    /** Reuse the launcher's existing Gpu.get detection, including its per-process cache.
     *  Reflection bridges its package-private API without changing the shared launcher or
     *  making this plain-Java INI adapter depend on Android classes in host checks. */
    private static String detectedGpu() {
        try {
            Class<?> activity = Class.forName("org.ut3.port.GameActivity");
            java.lang.reflect.Field current = activity.getDeclaredField("current");
            current.setAccessible(true);
            Object context = ((java.lang.ref.Reference<?>)current.get(null)).get();
            if (context == null) return "";
            // launcher.py relocates port.launcher into the application's package.
            Class<?> gpu = Class.forName(GameSettings.class.getPackage().getName() + ".launcher.Gpu");
            java.lang.reflect.Method get = gpu.getDeclaredMethod("get", Class.forName("android.content.Context"));
            get.setAccessible(true);
            java.lang.reflect.Field renderer = gpu.getDeclaredField("renderer");
            renderer.setAccessible(true);
            return (String)renderer.get(get.invoke(null, context));
        } catch (ReflectiveOperationException | LinkageError unavailable) {
            return "";
        }
    }

    private static String screenPercentage(String text) {
        String saved = null;
        if (text != null) for (String line : ini(text).getOrDefault("systemsettings", Collections.emptyList()))
            if (key(line).equalsIgnoreCase("ScreenPercentage")) saved = value(line);
        return saved;
    }

    static String seedRenderScale(String current, String previous, boolean seeded, String gpu) {
        // Even a saved 100 is a player choice; legacy config repair must preserve it too.
        String saved = screenPercentage(previous);
        if (saved != null)
            return section(current, "SystemSettings", Collections.singletonMap("ScreenPercentage", saved));
        if (seeded) return current;
        Map<String, String> video = new LinkedHashMap<>();
        video.put("ScreenPercentage", Integer.toString(defaultRenderScale(gpu)));
        video.put("UpscaleScreenPercentage", "True");
        return section(current, "SystemSettings", video);
    }

    static String overrideRenderScale(String current, File userdata) {
        try {
            File override = new File(userdata, "render-scale");
            if (!override.isFile()) return current;
            String text = new String(Files.readAllBytes(override.toPath()), StandardCharsets.US_ASCII).trim();
            if (!text.matches("[0-9]+")) return current;
            int scale = Integer.parseInt(text);
            if (scale < 25 || scale > 100) return current;
            Map<String, String> video = new LinkedHashMap<>();
            video.put("ScreenPercentage", Integer.toString(scale));
            video.put("UpscaleScreenPercentage", "True");
            return section(current, "SystemSettings", video);
        } catch (IOException | NumberFormatException ignored) {
            return current;
        }
    }

    static int renderWidth(int displayWidth, int displayHeight) {
        return renderWidth(displayWidth, displayHeight, 480);
    }

    static int renderWidth(int displayWidth, int displayHeight, int height) {
        if (displayWidth <= 0 || displayHeight <= 0 || displayWidth < displayHeight) throw new IllegalArgumentException("Invalid landscape display size");
        if (height < 8 || height > 8192) throw new IllegalArgumentException("Invalid render height");
        long width = ((Math.round((double)height * displayWidth / displayHeight) + 7) / 8) * 8;
        if (width < 8 || width > 8192) throw new IllegalArgumentException("Unsupported display aspect ratio");
        return (int)width;
    }

    static int[] renderSize(File engine, int displayWidth, int displayHeight) throws IOException {
        int width = renderWidth(displayWidth, displayHeight, displayHeight);
        if (engine.isFile()) {
            String current = read(engine);
            if (!legacySeed(current)) {
                String savedX = "", savedY = "";
                for (String line : ini(current).getOrDefault("systemsettings", Collections.emptyList())) {
                    if (key(line).equalsIgnoreCase("ResX")) savedX = value(line);
                    if (key(line).equalsIgnoreCase("ResY")) savedY = value(line);
                }
                try {
                    int savedWidth = Integer.parseInt(savedX);
                    int savedHeight = Integer.parseInt(savedY);
                    if (savedHeight >= 8 && savedWidth >= savedHeight &&
                        savedWidth <= width && savedHeight <= displayHeight)
                        return new int[]{savedWidth, savedHeight};
                } catch (NumberFormatException ignored) {
                    // The next launch replaces incomplete or malformed dimensions with the display size.
                }
            }
        }
        return new int[]{width, displayHeight};
    }

    // UTEngine is a resolved runtime INI: copying DefaultEngine skips its BaseEngine
    // inheritance, and LoadFile then treats +Paths/.Package as literal key names.
    static void prepare(File engine, File game, int width) throws IOException {
        prepare(engine, game, width, 480, 60, "INT");
    }

    static void prepare(File engine, File game, int width, int height, int fps, String language) throws IOException {
        prepare(engine, game, width, height, fps, language, "gles");
    }

    static void prepare(File engine, File game, int width, int height, int fps, String language, String renderer) throws IOException {
        boolean nativePacer = nativeFramePacer(renderer);
        validateVideo(width, height, fps);
        validateLanguage(game, language);
        retireConfigBackups(engine.getParentFile());
        String previous = engine.isFile() ? read(engine) : null;
        boolean repair = previous != null && legacySeed(previous);
        String current = previous;
        if (previous == null || repair) {
            String defaults = read(game, "UTGame/Config/DefaultEngine.ini");
            current = bootstrap(previous, read(game, "Engine/Config/BaseEngine.ini"), defaults);
        }
        String defaults = read(game, "UTGame/Config/DefaultCompat.ini");
        if (previous == null || repair)
            current = section(current, "SystemSettings", minimumVideo(defaults, width, height));
        String result = minimum(current, defaults, width, height, fps, nativePacer);
        // Read startup packages through the normal archive path instead of copying each whole file up front.
        result = section(result, "Engine.StartupPackages", Collections.singletonMap("bSerializeStartupPackagesFromMemory", "False"));
        LinkedHashMap<String, String> locale = new LinkedHashMap<>();
        locale.put("Language", language);
        result = section(result, "Engine.Engine", locale);
        LinkedHashMap<String, String> input = new LinkedHashMap<>();
        input.put("AllowJoystickInput", "1");
        result = section(result, "WinDrv.WindowsClient", input);
        LinkedHashMap<String, String> appraisal = new LinkedHashMap<>();
        // The native appraisal is bypassed; matching saved levels stop automatic preset changes.
        for (String field : new String[]{"CompatLevelComposite", "CompatLevelCPU", "CompatLevelGPU"})
            appraisal.put(field, "5");
        result = section(result, "AppCompat", appraisal);
        File compatibility = new File(engine.getParentFile(), "UTCompat.ini");
        String compat = compatibility.isFile() ? read(compatibility) : null;
        if (compat == null) {
            if (!basedOn(defaults, "..\\Engine\\Config\\BaseCompat.ini"))
                throw new IllegalArgumentException("Unsupported DefaultCompat inheritance");
            compat = combine(read(game, "Engine/Config/BaseCompat.ini"), defaults);
        }
        // Older ports replaced every quality preset with bucket 1, so changing
        // the game's graphics level could never select a higher preset.
        if (uniformMinimum(compat, defaults)) {
            String original = combine(read(game, "Engine/Config/BaseCompat.ini"), defaults);
            for (int bucket = 1; bucket <= 5; bucket++)
                compat = section(compat, "AppCompatBucket" + bucket, profile(original, bucket));
        }
        // Android shares RAM with the GPU; even maximum quality must let unused mips leave memory.
        for (int bucket = 1; bucket <= 5; bucket++)
            compat = section(compat, "AppCompatBucket" + bucket, Collections.singletonMap("OnlyStreamInTextures", "False"));
        write(compatibility, compat);
        if (repair) {
            File backup = new File(engine.getParentFile(), "UTEngine.before-bootstrap-repair.ini.bak");
            if (!backup.exists()) Files.copy(engine.toPath(), backup.toPath());
        }
        File renderScaleSeed = new File(engine.getParentFile(), ".render-scale-seeded");
        result = seedRenderScale(result, previous, renderScaleSeed.isFile(),
            !renderScaleSeed.isFile() && screenPercentage(previous) == null ? detectedGpu() : "");
        write(engine, result);
        if (!renderScaleSeed.isFile())
            Files.write(renderScaleSeed.toPath(), "1\n".getBytes(StandardCharsets.US_ASCII));
    }

    private static void retireConfigBackups(File directory) throws IOException {
        File[] files = directory.listFiles();
        if (files == null) return;
        for (File file : files) {
            String name = file.getName();
            if (!file.isFile() || !name.matches("UT(Engine|Compat|Game)\\.before-(widescreen-120|bootstrap-repair)\\.ini")) continue;
            File backup = new File(directory, name + ".bak");
            if (backup.exists()) {
                if (!Arrays.equals(Files.readAllBytes(file.toPath()), Files.readAllBytes(backup.toPath())))
                    throw new IOException("Conflicting legacy config backups: " + name);
                Files.delete(file.toPath());
            } else Files.move(file.toPath(), backup.toPath());
        }
    }

    private static boolean baseEngine(String text) {
        return basedOn(text, "..\\Engine\\Config\\BaseEngine.ini");
    }

    private static boolean basedOn(String text, String path) {
        for (String line : ini(text).getOrDefault("configuration", new ArrayList<>())) {
            int equals = line.indexOf('=');
            if (equals > 0 && line.substring(0, equals).trim().equalsIgnoreCase("BasedOn"))
                return line.substring(equals + 1).trim().replace('/', '\\').equalsIgnoreCase(path);
        }
        return false;
    }

    static boolean legacySeed(String text) {
        if (!baseEngine(text)) return false;
        // The old Android seed retained this directive; valid merged PC configs
        // can retain BasedOn too, but their arrays have ordinary Paths keys.
        for (String line : ini(text).getOrDefault("core.system", new ArrayList<>())) {
            int equals = line.indexOf('=');
            if (equals > 0 && line.substring(0, equals).trim().equalsIgnoreCase("+Paths")) return true;
        }
        return false;
    }

    private static LinkedHashMap<String, List<String>> ini(String text) {
        LinkedHashMap<String, List<String>> sections = new LinkedHashMap<>();
        List<String> lines = null;
        for (String line : text.split("\\r?\\n")) {
            String trimmed = line.trim();
            if (trimmed.startsWith("[") && trimmed.endsWith("]"))
                lines = sections.computeIfAbsent(trimmed.substring(1, trimmed.length() - 1).toLowerCase(Locale.ROOT), key -> new ArrayList<>());
            else if (lines != null) lines.add(line);
        }
        return sections;
    }

    private static String key(String line) {
        String trimmed = line.trim();
        int equals = trimmed.indexOf('=');
        return equals > 0 && !trimmed.startsWith(";") && !trimmed.startsWith("#") ? trimmed.substring(0, equals).trim() : "";
    }

    private static String value(String line) {
        String result = line.substring(line.indexOf('=') + 1).trim();
        return result.length() >= 2 && result.startsWith("\"") && result.endsWith("\"") ? result.substring(1, result.length() - 1) : result;
    }

    static String bootstrap(String current, String base, String defaults) {
        if (current != null && !legacySeed(current)) return current;
        if (!baseEngine(defaults)) throw new IllegalArgumentException("Unsupported DefaultEngine inheritance");
        // An old seed's edited derived layer takes precedence over stock defaults.
        return combine(base, current == null ? defaults : current);
    }

    private static String combine(String base, String layer) {
        LinkedHashMap<String, List<String>> result = ini(base.replace("%GAME%", "UT"));
        if (result.isEmpty()) throw new IllegalArgumentException("Base config is empty");
        // Keep .Map/.Package interleaving; grouping arrays loses it.
        for (Map.Entry<String, List<String>> section : ini(layer).entrySet()) {
            List<String> lines = result.computeIfAbsent(section.getKey(), name -> new ArrayList<>());
            for (String line : section.getValue()) {
                String name = key(line);
                if (name.isEmpty()) { lines.add(line); continue; }
                char operation = name.charAt(0);
                boolean directive = operation == '+' || operation == '.' || operation == '-' || operation == '!';
                String resolved = directive ? name.substring(1) : name;
                int first = -1;
                boolean exists = false;
                for (int index = 0; index < lines.size(); index++) {
                    String old = lines.get(index);
                    if (!key(old).equalsIgnoreCase(resolved)) continue;
                    if (first < 0) first = index;
                    if (value(old).equals(value(line))) exists = true;
                }
                if (operation == '+') {
                    if (!exists) lines.add(resolved + line.substring(line.indexOf('=')));
                } else if (operation == '.') lines.add(resolved + line.substring(line.indexOf('=')));
                else if (operation == '-' || operation == '!')
                    lines.removeIf(old -> key(old).equalsIgnoreCase(resolved) && (operation == '!' || value(old).equals(value(line))));
                else {
                    // shortcut: repeated plain derived keys keep the last value;
                    // revisit for non-PC cooker configs.
                    lines.removeIf(old -> key(old).equalsIgnoreCase(resolved));
                    lines.add(first < 0 ? lines.size() : first, line);
                }
            }
        }
        LinkedHashMap<String, String> names = new LinkedHashMap<>();
        for (String text : new String[]{base, layer})
            for (String line : text.split("\\r?\\n")) {
                String trimmed = line.trim();
                if (trimmed.startsWith("[") && trimmed.endsWith("]")) {
                    String name = trimmed.substring(1, trimmed.length() - 1);
                    names.putIfAbsent(name.toLowerCase(Locale.ROOT), name);
                }
            }
        StringBuilder out = new StringBuilder();
        for (Map.Entry<String, List<String>> section : result.entrySet()) {
            out.append('[').append(names.get(section.getKey())).append("]\r\n");
            for (String line : section.getValue()) out.append(line).append("\r\n");
        }
        return out.toString();
    }

    static String minimum(String current, String compatibility, int width) {
        return minimum(current, compatibility, width, 480, 60);
    }

    static String minimum(String current, String compatibility, int width, int height, int fps) {
        return minimum(current, compatibility, width, height, fps, false);
    }

    static boolean nativeFramePacer(String renderer) {
        if ("gles".equals(renderer) || "vulkan".equals(renderer) || "vulkan-turnip".equals(renderer) ||
            "vulkan-panvk".equals(renderer)) return false;
        if ("dxvk".equals(renderer) || "dxvk-turnip".equals(renderer)) return true;
        throw new IllegalArgumentException("Unsupported renderer");
    }

    static String minimum(String current, String compatibility, int width, int height, int fps, boolean nativePacer) {
        validateVideo(width, height, fps);
        Map<String, String> video = new LinkedHashMap<>();
        if (legacySeed(current) || !ini(current).containsKey("systemsettings"))
            video.putAll(minimumVideo(compatibility, width, height));
        List<String> currentVideo = ini(current).getOrDefault("systemsettings", new ArrayList<>());
        if (currentVideo.stream().noneMatch(line -> key(line).equalsIgnoreCase("ScreenPercentage")))
            video.put("ScreenPercentage", "100");
        if (currentVideo.stream().noneMatch(line -> key(line).equalsIgnoreCase("UseVsync")))
            video.put("UseVsync", "False");
        video.put("ResX", Integer.toString(width));
        video.put("ResY", Integer.toString(height));
        video.put("OnlyStreamInTextures", "False");
        LinkedHashMap<String, String> timing = new LinkedHashMap<>();
        // DXVK delays its frame-latency signal at the selected native rate.
        // Keep UE3's independent adaptive limiter for the GLES path.
        timing.put("bSmoothFrameRate", nativePacer ? "FALSE" : "TRUE");
        timing.put("MinSmoothedFrameRate", "22");
        timing.put("MaxSmoothedFrameRate", Integer.toString(fps));
        return section(section(current, "SystemSettings", video), "Engine.GameEngine", timing);
    }

    private static void validateVideo(int width, int height, int fps) {
        if (height < 8 || width < height || width > 8192 || height > 8192 || fps < 1 || fps > 1000)
            throw new IllegalArgumentException("Unsupported graphics mode");
    }

    static final String[] LANGUAGES = {"INT", "RUS", "DEU", "FRA", "ESN", "ITA", "POL", "CZE", "HUN"};
    static final String[] LANGUAGE_NAMES = {"English", "Русский", "Deutsch", "Français", "Español", "Italiano", "Polski", "Čeština", "Magyar"};

    static String defaultLanguage(File game, Locale locale) {
        String[] languages = {"en", "ru", "de", "fr", "es", "it", "pl", "cs", "hu"};
        for (int i = 0; i < languages.length; i++) if (languages[i].equals(locale.getLanguage())) {
            try { validateLanguage(game, LANGUAGES[i]); return LANGUAGES[i]; }
            catch (IOException missing) { return "INT"; }
        }
        return "INT";
    }

    /** A language saved with another installation must not prevent opening the options. */
    static String languageForLaunch(File game, String preferred, Locale locale) {
        if (preferred == null) return defaultLanguage(game, locale);
        try {
            validateLanguage(game, preferred);
            return preferred;
        } catch (IOException | IllegalArgumentException unavailable) {
            return "INT";
        }
    }

    static int[] displayRates(float[] rates) {
        return java.util.stream.IntStream.range(0, rates.length)
            .filter(i -> Float.isFinite(rates[i]) && rates[i] >= 1 && rates[i] <= 1000)
            .map(i -> Math.round(rates[i])).distinct().sorted().toArray();
    }

    static int nearestRate(int requested, int[] rates) {
        if (rates.length == 0) return 60;
        int best = rates[rates.length - 1];
        if (requested == 0) return best;
        for (int rate : rates) if (Math.abs(rate - requested) < Math.abs(best - requested)) best = rate;
        return best;
    }

    static String displayOptions(String options, int[] rates) {
        return displayOptions(options, rates, true);
    }

    /** openAl false: the game's Hardware OpenAL option cannot be switched on (AndroidPortDataStore.OpenALAvailable). */
    static String displayOptions(String options, int[] rates, boolean openAl) {
        StringBuilder out = new StringBuilder(options);
        out.append("\n[AndroidPort.AndroidPortDataStore]\n!DisplayFps=ClearArray\n");
        for (int rate : rates) out.append(".DisplayFps=").append(rate).append('\n');
        out.append("OpenALAvailable=").append(openAl ? "True" : "False").append('\n');
        return out.toString();
    }

    /** OpenAL (AAudio / EAX) needs Android 10 (API 29), the owner's decision of 24 November 2026; a number in
     *  userdata/openal-effects-api replaces the threshold for a check, as in the native bridge (openal.c). */
    static boolean openAlSupported(File userdata, int api) {
        int need = 29;
        try {
            File override = new File(userdata, "openal-effects-api");
            if (override.isFile()) need = Integer.parseInt(new String(Files.readAllBytes(override.toPath()), StandardCharsets.US_ASCII).trim());
        } catch (IOException | NumberFormatException ignored) {
            need = 29;
        }
        return api >= need;
    }

    /** The refusal of OpenAL (AAudio / EAX) below Android 10 in the game's language (the settings it was chosen in). */
    static String openAlUnsupported(String language, String release) {
        String text;
        switch (language == null ? "INT" : language) {
        case "RUS": text = "Ваша версия Android — %s. Эта функция поддерживается начиная с Android 10"; break;
        case "DEU": text = "Ihre Android-Version ist %s. Diese Funktion wird ab Android 10 unterstützt"; break;
        case "FRA": text = "Votre version d'Android est %s. Cette fonction est prise en charge à partir d'Android 10"; break;
        case "ITA": text = "La tua versione di Android è %s. Questa funzione è supportata a partire da Android 10"; break;
        case "ESN": text = "Tu versión de Android es %s. Esta función es compatible a partir de Android 10"; break;
        case "POL": text = "Twoja wersja Androida to %s. Ta funkcja jest obsługiwana od Androida 10"; break;
        case "CZE": text = "Vaše verze Androidu je %s. Tato funkce je podporována od Androidu 10"; break;
        case "HUN": text = "Az Android verziója: %s. Ez a funkció Android 10-től támogatott"; break;
        default: text = "Your Android version is %s. This feature is supported starting with Android 10"; break;
        }
        return String.format(java.util.Locale.ROOT, text, release);
    }

    static void validateLanguage(File game, String language) throws IOException {
        boolean supported = false;
        for (String candidate : LANGUAGES) if (candidate.equals(language)) supported = true;
        if (!supported) throw new IllegalArgumentException("Unsupported game language");
        boolean startup = false;
        for (String name : GameFiles.files(game, "UTGame/CookedPC"))
            if (name.equalsIgnoreCase("Startup_" + language + ".upk")) startup = true;
        if (!GameFiles.isDirectory(game, "UTGame/Localization/" + language) || !startup)
            throw new IOException("Game language files are missing: " + language);
    }

    static void prepareNativeUi(File engine, File game, File userdata, byte[] script, String options) throws IOException {
        if (script.length < 32 || (script[0] & 255) != 0xC1 || (script[1] & 255) != 0x83 ||
            (script[2] & 255) != 0x2A || (script[3] & 255) != 0x9E)
            throw new IOException("Invalid AndroidPort UnrealScript package");
        File published = new File(userdata, "Documents/My Games/Unreal Tournament 3/UTGame/Published/CookedPC/Script");
        if (!published.isDirectory() && !published.mkdirs()) throw new IOException("Cannot create mod directory");
        File target = new File(published, "AndroidPort.u");
        if (!target.isFile() || !Arrays.equals(Files.readAllBytes(target.toPath()), script)) {
            File temporary = new File(published, "AndroidPort.u.tmp");
            Files.write(temporary.toPath(), script);
            if (!Arrays.equals(Files.readAllBytes(temporary.toPath()), script)) throw new IOException("Mod package verification failed");
            try {
                Files.move(temporary.toPath(), target.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
            } catch (AtomicMoveNotSupportedException unsupported) {
                Files.move(temporary.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING);
            }
        }
        String path = "C:\\Users\\Player\\Documents\\My Games\\Unreal Tournament 3\\UTGame\\Published\\CookedPC\\Script";
        String originalEngine = read(engine);
        StringBuilder paths = new StringBuilder("[Core.System]\n");
        for (String name : new String[]{"Paths", "SeekFreePCPaths"}) {
            paths.append('!').append(name).append("=ClearArray\n.").append(name).append('=').append(path).append('\n');
            for (String line : ini(originalEngine).getOrDefault("core.system", new ArrayList<>()))
                if (key(line).equalsIgnoreCase(name) && !value(line).equalsIgnoreCase(path))
                    paths.append('.').append(name).append('=').append(value(line)).append('\n');
        }
        String layer = paths +
            "[Engine.Engine]\nGameViewportClientClassName=AndroidPort.AndroidPortViewportClient\n" +
            "[Engine.DataStoreClient]\n+GlobalDataStoreClasses=AndroidPort.AndroidPortDataStore\n" +
            "+GlobalDataStoreClasses=AndroidPort.AndroidPortValueStore\n";
        write(engine, overrideRenderScale(combine(originalEngine, layer), userdata));
        File runtimeGame = new File(engine.getParentFile(), "UTGame.ini");
        String current = runtimeGame.isFile() ? withoutPortOptions(read(runtimeGame)) :
            combine(read(game, "Engine/Config/BaseGame.ini"), read(game, "UTGame/Config/DefaultGame.ini"));
        current = retireSignIn(current);
        if (!options.contains("OptionSet=AndroidPort") || !options.contains("<AndroidPort:"))
            throw new IOException("AndroidPort option definitions are missing");
        // Android's FPS setting owns frame pacing on both renderers.
        current = section(current, "SmoothFramerate UTUIDataProvider_MenuOption",
            Collections.singletonMap("OptionSet", "None"));
        current = section(current, "ControllerVibration UTUIDataProvider_MenuOption",
            Collections.singletonMap("bRemoveOnPC", "False"));
        write(runtimeGame, combine(combine(current, FORCE_FEEDBACK), options.replaceAll("(?m)^[\\t ]*\\r?\\n", "")));
    }

    /** Whether the last prepareNativeUi removed saved sign-in data. */
    static boolean signInCleared;

    private static final String SIGN_IN_SERVICE = "ut3.sk", ONLINE_SECTION = "AndroidPort.AndroidPortOnline";

    /*
     * The master server moved from OpenSpy to UT3.sk. Sign-in data saved for the old service must not be
     * offered to the new one, so the original's three fields are removed once; SignInService marks the file.
     * The first player name also selects the local profile SaveData/NAME.ue3profile of an offline start:
     * it moves to a key of the port, or that player would come back to an empty profile.
     */
    static String retireSignIn(String text) {
        signInCleared = false;
        for (String line : ini(text).getOrDefault(ONLINE_SECTION.toLowerCase(Locale.ROOT), Collections.emptyList()))
            if (key(line).equalsIgnoreCase("SignInService") && value(line).equalsIgnoreCase(SIGN_IN_SERVICE)) return text;
        StringBuilder out = new StringBuilder();
        boolean login = false;
        String profile = null;
        for (String line : text.split("\\r?\\n")) {
            String trimmed = line.trim(), name = key(line);
            if (trimmed.startsWith("[") && trimmed.endsWith("]"))
                // The password is saved by native code under the class name alone.
                login = trimmed.equalsIgnoreCase("[UTGame.UTUIFrontEnd_LoginScreen]") ||
                    trimmed.equalsIgnoreCase("[UTUIFrontEnd_LoginScreen]");
            else if (login && name.equalsIgnoreCase("PlayerNames")) {
                if (profile == null) profile = value(line);
                signInCleared = true;
                continue;
            } else if (login && (name.equalsIgnoreCase("bAutoLogin") || name.equalsIgnoreCase("LastPassword"))) {
                signInCleared = true;
                continue;
            }
            out.append(line).append("\r\n");
        }
        String result = section(out.toString(), ONLINE_SECTION,
            Collections.singletonMap("SignInService", SIGN_IN_SERVICE));
        return profile == null || profile.isEmpty() ? result :
            section(result, ONLINE_SECTION, Collections.singletonMap("OfflineProfileName", profile));
    }

    /*
     * The PC configuration leaves PlayerController.ForceFeedbackManagerClassName
     * empty, so the original never rumbles there; the engine's own XInput
     * manager (WinDrv.XnaForceFeedbackManager) produces the game's vibration effects.
     */
    static final String FORCE_FEEDBACK =
        "\n[UTGame.UTPlayerController]\nForceFeedbackManagerClassName=WinDrv.XnaForceFeedbackManager\n" +
        "[UTGame.UTGameUISceneClient]\nbPerformedMinSpecCheck=True\n";

    /*
     * The option definitions each start writes replace the previous build's in
     * full: merging alone would keep the options a newer build no longer has.
     */
    static String withoutPortOptions(String text) {
        StringBuilder out = new StringBuilder();
        boolean port = false;
        for (String line : text.split("\\r?\\n")) {
            String trimmed = line.trim();
            if (trimmed.startsWith("[") && trimmed.endsWith("]")) {
                String name = trimmed.substring(1, trimmed.length() - 1);
                port = name.regionMatches(true, 0, "AndroidPort_", 0, 12) || name.equalsIgnoreCase("AndroidPort.AndroidPortDataStore");
            }
            if (!port) out.append(line).append('\n');
        }
        return out.toString();
    }

    private static Map<String, String> minimumVideo(String compatibility, int width, int height) {
        LinkedHashMap<String, String> video = new LinkedHashMap<>();
        boolean active = false;
        for (String line : compatibility.split("\\r?\\n")) {
            String value = line.trim();
            if (value.startsWith("[") && value.endsWith("]")) active = value.equalsIgnoreCase("[AppCompatBucket1]");
            else if (active && !value.startsWith(";") && !value.startsWith("#")) {
                int equals = value.indexOf('=');
                if (equals > 0) video.put(value.substring(0, equals).trim(), value.substring(equals + 1).trim());
            }
        }
        if (!video.containsKey("DetailMode") || !video.containsKey("ResX"))
            throw new IllegalArgumentException("Original minimum graphics profile is missing");
        video.put("ResX", Integer.toString(width));
        video.put("ResY", Integer.toString(height));
        video.put("UseVsync", "False");
        video.put("ScreenPercentage", "100");
        return video;
    }

    private static Map<String, String> profile(String text, int bucket) {
        LinkedHashMap<String, String> result = new LinkedHashMap<>();
        for (String line : ini(text).getOrDefault("appcompatbucket" + bucket, new ArrayList<>()))
            if (!key(line).isEmpty()) result.put(key(line), value(line));
        return result;
    }

    private static boolean uniformMinimum(String current, String defaults) {
        Map<String, String> minimum = profile(defaults, 1);
        for (int bucket = 1; bucket <= 5; bucket++) {
            Map<String, String> selected = profile(current, bucket);
            for (Map.Entry<String, String> setting : minimum.entrySet()) {
                String name = setting.getKey();
                if (name.equalsIgnoreCase("ResX") || name.equalsIgnoreCase("ResY") ||
                    name.equalsIgnoreCase("UseVsync") || name.equalsIgnoreCase("ScreenPercentage")) continue;
                String actual = selected.entrySet().stream().filter(e -> e.getKey().equalsIgnoreCase(name))
                    .map(Map.Entry::getValue).findFirst().orElse("");
                if (!actual.replaceAll("\\s+", "").equalsIgnoreCase(setting.getValue().replaceAll("\\s+", ""))) return false;
            }
        }
        return !minimum.isEmpty();
    }

    static String section(String current, String name, Map<String, String> values) {
        StringBuilder out = new StringBuilder();
        boolean active = false, written = false;
        for (String line : current.split("\\r?\\n")) {
            String trimmed = line.trim();
            if (trimmed.startsWith("[") && trimmed.endsWith("]")) {
                if (active && !written) { entries(out, values); written = true; }
                active = trimmed.equalsIgnoreCase("[" + name + "]");
            }
            int equals = trimmed.indexOf('=');
            String key = equals > 0 ? trimmed.substring(0, equals).trim() : "";
            if (active && values.keySet().stream().anyMatch(k -> k.equalsIgnoreCase(key))) continue;
            out.append(line).append("\r\n");
        }
        if (!written) {
            if (!active) out.append('[').append(name).append("]\r\n");
            entries(out, values);
        }
        return out.toString();
    }

    private static void entries(StringBuilder out, Map<String, String> values) {
        for (Map.Entry<String, String> item : values.entrySet())
            out.append(item.getKey()).append('=').append(item.getValue()).append("\r\n");
    }

    static String read(File file) throws IOException {
        return decode(Files.readAllBytes(file.toPath()));
    }

    /** A file of the game part, from its folder or the archive it is played from. */
    static String read(File game, String path) throws IOException {
        return decode(GameFiles.read(game, path));
    }

    static String decode(byte[] bytes) throws IOException {
        Charset charset = StandardCharsets.UTF_8;
        int offset = 0;
        if (bytes.length >= 2 && bytes[0] == (byte)0xFF && bytes[1] == (byte)0xFE) { charset = StandardCharsets.UTF_16LE; offset = 2; }
        else if (bytes.length >= 2 && bytes[0] == (byte)0xFE && bytes[1] == (byte)0xFF) { charset = StandardCharsets.UTF_16BE; offset = 2; }
        else if (bytes.length >= 3 && bytes[0] == (byte)0xEF && bytes[1] == (byte)0xBB && bytes[2] == (byte)0xBF) offset = 3;
        return charset.newDecoder().decode(ByteBuffer.wrap(bytes, offset, bytes.length - offset)).toString();
    }

    static void write(File file, String text) throws IOException {
        File parent = file.getParentFile();
        if (!parent.isDirectory() && !parent.mkdirs()) throw new IOException("Cannot create game config directory");
        String stem = file.getName().replaceFirst("(?i)\\.ini$", "");
        // UE3 scans every .ini for per-object providers, including backup names.
        File backup = new File(parent, stem + ".before-widescreen-120.ini.bak");
        if (file.isFile() && !backup.exists()) Files.copy(file.toPath(), backup.toPath());
        byte[] body = text.getBytes(StandardCharsets.UTF_16LE), bytes = new byte[body.length + 2];
        bytes[0] = (byte)0xFF; bytes[1] = (byte)0xFE;
        System.arraycopy(body, 0, bytes, 2, body.length);
        File temporary = new File(parent, file.getName() + ".ut3.tmp");
        Files.write(temporary.toPath(), bytes);
        try {
            Files.move(temporary.toPath(), file.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
        } catch (AtomicMoveNotSupportedException unsupported) {
            Files.move(temporary.toPath(), file.toPath(), StandardCopyOption.REPLACE_EXISTING);
        }
    }
}
