package org.ut3.port;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.res.AssetManager;
import android.os.BatteryManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.provider.Settings;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.TextView;
import android.widget.Toast;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.ByteArrayOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import org.ut3.port.launcher.FpsOverlay;
import org.ut3.port.launcher.Launch;

public final class GameActivity extends Activity implements SurfaceHolder.Callback {
    private boolean nativeLoaded;
    private static boolean crashHandlerInstalled;
    static native void nativeSurface(Surface surface);
    static native int nativeStart(String userdata, String renderer, boolean fixedSeed, int renderWidth,
                                  int renderHeight, int executionMode, AssetManager assets);
    static native int nativePostfx(boolean fsr1, boolean sgsr1, boolean antialias);
    static native int nativeStatus();
    static native void nativePause(boolean paused);
    static native void nativeKey(int vk, boolean down);
    static native boolean nativePointer(float x, float y, boolean relative);
    static native void nativeMouse(int dx, int dy, int wheel, int changed, int held);
    static native boolean nativeUiBegin(long context);
    static native int nativeUiControl(long context);
    static native boolean nativeUiScroll(int steps, long context);
    static native void nativeButton(boolean down);
    static native void nativePower(int plugged, int present, int level, int scale, int status);
    static native boolean nativeTouch(float moveX, float moveY, float lookX, float lookY, int heldMask, long context);
    /** A finger or a pad button went down: skips the movie the engine shows, if it may be skipped. */
    static native void nativeSkipMovie();
    /** Whether the engine shows a full-screen movie (startup, loading, campaign). */
    static native boolean nativeMoviePlaying();
    /** Shaders being compiled in a load: 0, or shaders << 42 | materials done << 26 | materials to compile << 10 | position 0..1000. */
    static native long nativeShaderProgress();
    /** Bit 32 mutes the gamepad. Bits 16-31 and 0-15 are the original left and right motor speeds. */
    static native long nativeRumble();
    static native boolean nativeTouchStick(float x, float y, long context);
    /** The physical gamepad's XINPUT_GAMEPAD (sticks up positive, triggers 0-255): the game's
     *  controller 0 during play. True while play shows it. */
    static native boolean nativeGamepad(boolean present, int buttons, int leftTrigger, int rightTrigger,
                                        int leftX, int leftY, int rightX, int rightY);
    /** Weapon bar swipe: 1 preview a slot, 2 switch to it, 3 cancel. */
    static native boolean nativeTouchWeapon(int phase, int slot, long context);
    /** Weapon bar slots (low word) and vehicle flags (high word) published by the game script. */
    static native long nativeTouchDetails();
    static native void nativeTouchReset();
    static native long nativeTouchContext();
    static native int nativeTouchVehicle();
    static native void nativeSettings();
    static native void nativeControlsVisible(boolean visible);
    static native boolean nativeTextDialogRequest(int command, String value, long context, long target);
    static native String[] nativeTextDialogState(long context);
    static native boolean nativeText(String text, long context);
    static native int nativeConfigure(int fps, int queryWaitUs, int precacheWaitUs, boolean benchmark);
    /** The newest intervals between presented frames in microseconds, oldest first; returns how many
     *  intervals were recorded so far (frames presented minus one). */
    static native long nativeFrameTimes(int[] intervalsUs);
    /** "GL_RENDERER\nGL_VERSION" of the OpenGL ES renderer once its context exists, else "\n". */
    static native String nativeGpuStrings();
    /** "driver\nreason" when the selected Vulkan mode could not start and OpenGL ES runs instead, else "". */
    /** True once after the game asked for hardware OpenAL (EAX) on an Android version below 10. */
    static native boolean nativeOpenAlRefused();
    private AlertDialog openAlDialog;
    /** The game's language code (INT, RUS, ...) of this start. */
    private String gameLanguage = "INT";

    private final Handler handler = new Handler();
    private TextView status;
    private GameControls controls;
    private PortPreferences portPreferences;
    private File preferencesRoot;
    private final ExecutorService settingsIO = Executors.newSingleThreadExecutor();
    private boolean settingsRefreshPending;
    private boolean surfaceReady, started;
    private String renderer;
    private int powerTicks;
    private int displayWidth, displayHeight;
    /* The launcher's record of this start (first frame, exit) and its update notice; null when the
       APK carries no launcher. */
    private Launch launch;
    private FrameLayout root;
    private android.widget.LinearLayout shaderPanel;
    private TextView shaderText;
    private android.widget.ProgressBar shaderBar;
    /** The game's thread stands still while it compiles a map's shaders: say so, and how far it is. */
    private final Runnable shaderPoll = new Runnable() {
        @Override public void run() {
            long state = nativeShaderProgress();
            if (state == 0) shaderPanel.setVisibility(View.GONE);
            else {
                int shaders = (int)(state >>> 42), done = (int)(state >>> 26) & 0xFFFF, total = (int)(state >>> 10) & 0xFFFF;
                String text = say("Compiling shaders", "Компиляция шейдеров", "Shader werden kompiliert", "Kompilowanie shaderów") + ": " + shaders;
                if (total > 0) text += "\n" + say("Materials", "Материалы", "Materialien", "Materiały") + ": " + done + " / " + total;
                text += "\n" + say("Needed once for each new map", "Нужно один раз для каждой новой карты",
                    "Nur einmal je neuer Karte nötig", "Potrzebne raz dla każdej nowej mapy");
                shaderText.setText(text);
                shaderBar.setIndeterminate(total == 0);
                if (total > 0) { shaderBar.setMax(1000); shaderBar.setProgress((int)state & 1023); }
                shaderPanel.setVisibility(View.VISIBLE);
            }
            handler.postDelayed(this, 250);
        }
    };
    private void addShaderPanel() {
        float density = getResources().getDisplayMetrics().density;
        int pad = Math.round(12 * density);
        shaderPanel = new android.widget.LinearLayout(this);
        shaderPanel.setOrientation(android.widget.LinearLayout.VERTICAL);
        shaderPanel.setPadding(2 * pad, pad, 2 * pad, pad);
        shaderPanel.setBackgroundColor(0xC0000000);
        shaderText = new TextView(this);
        shaderText.setTextColor(0xFFFFFFFF);
        shaderText.setTextSize(16);
        shaderText.setGravity(Gravity.CENTER);
        shaderPanel.addView(shaderText, new android.widget.LinearLayout.LayoutParams(-1, -2));
        shaderBar = new android.widget.ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        shaderPanel.addView(shaderBar, new android.widget.LinearLayout.LayoutParams(-1, -2));
        shaderPanel.setVisibility(View.GONE);
        FrameLayout.LayoutParams place = new FrameLayout.LayoutParams(Math.round(340 * density), -2, Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
        place.bottomMargin = Math.round(24 * density);
        root.addView(shaderPanel, place);
        handler.postDelayed(shaderPoll, 1000);
    }
    private FpsOverlay fpsOverlay;
    /** The activity the native renderer failure reaches (onRendererFailed has no instance). */
    private static java.lang.ref.WeakReference<GameActivity> current = new java.lang.ref.WeakReference<>(null);
    private TouchLayoutEditor layoutEditor;
    private boolean inputPrompted;
    private boolean externalInput;

    void showLayoutEditor(GameControls view) {
        closeLayoutEditor();
        layoutEditor=new TouchLayoutEditor(this,view,"RUS".equals(portPreferences.getString("language","INT")));
        if (Build.VERSION.SDK_INT >= 26) layoutEditor.setDefaultFocusHighlightEnabled(false);
        int width=Math.min(root.getWidth(),Math.round(330*getResources().getDisplayMetrics().density));
        FrameLayout.LayoutParams params=new FrameLayout.LayoutParams(width,-2,Gravity.TOP|Gravity.CENTER_HORIZONTAL);
        root.addView(layoutEditor,params);
    }
    void refreshLayoutEditor() { if(layoutEditor!=null)layoutEditor.refresh(); }
    void closeLayoutEditor() { if(layoutEditor!=null){root.removeView(layoutEditor);layoutEditor=null;} }

    private void refreshExternalInput() {
        boolean attached=GameControls.externalInputAttached();
        if(attached!=externalInput) {
            externalInput=attached;
            inputPrompted=false;
        }
    }

    private void offerTouchVisibility() {
        if(inputPrompted||!hasWindowFocus())return;
        inputPrompted=true;
        if(portPreferences.getBoolean("touchInputPromptDisabled",false))return;
        boolean external=externalInput,shown=portPreferences.getBoolean("touchVisible",true);
        if(external!=shown)return;
        controls.release();
        AlertDialog.Builder prompt=new AlertDialog.Builder(this,android.R.style.Theme_Material_Light_Dialog_Alert);
        android.widget.CheckBox remember=new android.widget.CheckBox(prompt.getContext());
        remember.setText(say("Don't ask again","Больше не предлагать","Nicht mehr fragen","Nie pytaj ponownie"));
        remember.setTextColor(0xFF202020);
        remember.setButtonTintList(android.content.res.ColorStateList.valueOf(0xFF344355));
        prompt.setTitle(say("Touch controls","Экранное управление","Touch-Steuerung","Sterowanie dotykowe"))
            .setMessage(external?say("A controller or keyboard and mouse are connected. Hide the on-screen controls?",
                "Подключён геймпад или клавиатура с мышью. Скрыть экранное управление?",
                "Controller oder Tastatur und Maus verbunden. Bildschirmtasten ausblenden?","Podłączono kontroler lub klawiaturę i mysz. Ukryć przyciski?"):
                say("No controller or keyboard and mouse detected. Show the on-screen controls?",
                "Геймпад или клавиатура с мышью не обнаружены. Показать экранное управление?",
                "Kein Controller oder Tastatur mit Maus gefunden. Bildschirmtasten anzeigen?","Nie wykryto kontrolera ani klawiatury i myszy. Pokazać przyciski?"))
            .setView(remember).setNegativeButton(android.R.string.cancel,null)
            .setPositiveButton(external?say("Hide controls","Скрыть кнопки","Tasten ausblenden","Ukryj przyciski"):
                say("Show controls","Показать кнопки","Tasten anzeigen","Pokaż przyciski"),(dialog,which)->{
                // UnrealScript owns the shared settings file while the game runs.
                if(external==externalInput)nativeControlsVisible(!external);
            })
            .setOnDismissListener(dialog->{portPreferences.put("touchInputPromptDisabled",remember.isChecked());savePortSettings(null);}).show();
    }
    /* Wi-Fi chips drop broadcast frames to save power unless an app holds this: the LAN game finds
       and answers its matches by UDP broadcast (the original LAN beacon, port 14001). */
    private android.net.wifi.WifiManager.MulticastLock lanLock;

    PortPreferences portSettings() { return portPreferences; }

    /** The activity's own messages in the launcher's language (English without the launcher). */
    private String say(String english, String russian, String german, String polish) {
        String language = launch != null ? launch.language() : java.util.Locale.getDefault().getLanguage();
        switch (language) {
        case "ru": case "uk": case "be": return russian;
        case "de": return german;
        case "pl": return polish;
        default: return english;
        }
    }

    /** The game data folder: the launcher's part, else the port's fixed folder. The native loader
     *  makes the PE images from its Binaries. */
    private File gameFolder() {
        File folder = launch != null ? launch.folder("game") : null;
        return folder != null ? folder : new File("/sdcard/UT3/game");
    }

    private android.os.ParcelFileDescriptor archive;

    /** The game part played straight from a stored ZIP (PORT_MOUNT_GAME): Java's reads of it go through
     *  the archive, like the native file layer's. */
    private void attachArchive() {
        String index = android.system.Os.getenv("PORT_MOUNT_GAME"), descriptor = android.system.Os.getenv("PORT_MOUNT_FD_GAME");
        if (index == null || index.isEmpty() || descriptor == null || descriptor.isEmpty()) return;
        try {
            archive = android.os.ParcelFileDescriptor.fromFd(Integer.parseInt(descriptor));
            GameFiles.mount(new File(index), new java.io.FileInputStream(archive.getFileDescriptor()).getChannel());
        } catch (IOException | RuntimeException e) {
            android.util.Log.w("UT3", "game archive: " + e);
        }
    }

    /** A start the game refuses before native code: shown here and on the launcher's card. */
    private void refuse(String message) {
        status.setText(message);
        status.setVisibility(View.VISIBLE);
        if (launch != null) launch.failed(message);
    }

    private byte[] asset(String name) throws IOException {
        try (InputStream in = getAssets().open(name); ByteArrayOutputStream out = new ByteArrayOutputStream()) {
            byte[] buffer = new byte[8192];
            for (int count; (count = in.read(buffer)) != -1;) out.write(buffer, 0, count);
            return out.toByteArray();
        }
    }

    void savePortSettings(Runnable complete) {
        settingsIO.execute(() -> {
            try {
                portPreferences.save();
                handler.post(() -> { if (complete != null && !isFinishing()) complete.run(); });
            } catch (IOException error) {
                handler.post(() -> Toast.makeText(this, say("Could not save the settings: ", "Не удалось сохранить настройки: ",
                    "Die Einstellungen konnten nicht gespeichert werden: ", "Nie udało się zapisać ustawień: ") + error.getMessage(),
                    Toast.LENGTH_LONG).show());
            }
        });
    }

    void openPortSettings() {
        controls.release();
        if ((nativeTouchContext() & 3) == 2) {
            nativeKey(27, true);
            nativeKey(27, false);
        }
        nativeSettings();
    }

    private void refreshPortSettings() {
        if (settingsRefreshPending) return;
        settingsRefreshPending = true;
        settingsIO.execute(() -> {
            try {
                boolean changed = portPreferences.reloadIfChanged();
                handler.post(() -> {
                    settingsRefreshPending = false;
                    if (!isFinishing() && controls != null && changed) {
                        controls.requestSettingsReload();
                        if(portPreferences.getBoolean("touchEditLayout",false)) {
                            portPreferences.put("touchEditLayout",false);
                            savePortSettings(controls::requestLayoutEditor);
                        }
                    }
                });
            } catch (IOException error) {
                handler.post(() -> { settingsRefreshPending = false; status.setText(say("Could not read the control settings: ",
                    "Не удалось прочитать настройки управления: ", "Die Steuerungseinstellungen konnten nicht gelesen werden: ",
                    "Nie udało się odczytać ustawień sterowania: ") + error.getMessage()); });
            }
        });
    }

    /** A phone starts with the largest interface size: the original menus and HUD are drawn for a
     *  monitor. Phone means a screen under 7 inches across, by the display's physical dpi (or, where
     *  a device reports no usable dpi, its smallest width under 600 dp). Only before the player chose. */
    private void phoneInterface() {
        /* Once: the game saved its 100% default before this build, which the player did not choose. */
        if (portPreferences.getBoolean("touchInterfaceDefault", false)) return;
        portPreferences.put("touchInterfaceDefault", "1");
        String current = portPreferences.getString("uiScale", null);
        if (current != null && Math.abs(portPreferences.getFloat("uiScale", 1) - 1) > .001f) { save(); return; }
        android.util.DisplayMetrics metrics = new android.util.DisplayMetrics();
        getWindowManager().getDefaultDisplay().getRealMetrics(metrics);
        boolean known = metrics.xdpi > 50 && metrics.ydpi > 50;
        double inches = known ? Math.hypot(metrics.widthPixels / metrics.xdpi, metrics.heightPixels / metrics.ydpi) : 0;
        boolean phone = known ? inches < 7.0 : getResources().getConfiguration().smallestScreenWidthDp < 600;
        android.util.Log.i("UT3", String.format(java.util.Locale.ROOT, "screen %.1f in (%dx%d, dpi %.0fx%.0f): %s",
            inches, metrics.widthPixels, metrics.heightPixels, metrics.xdpi, metrics.ydpi, phone ? "phone, interface 150%" : "tablet"));
        if (phone) portPreferences.put("uiScale", "1.5");
        save();
    }

    private void save() {
        try {
            portPreferences.save();
        } catch (IOException error) {
            android.util.Log.w("UT3", "settings: " + error);
        }
    }

    private int fpsLimit() {
        return GameSettings.nearestRate(portPreferences.getInt("fpsLimit", 60), displayRates());
    }
    private int[] displayRates() {
        android.view.Display display = getWindowManager().getDefaultDisplay();
        android.view.Display.Mode current = display.getMode();
        java.util.ArrayList<Float> modes = new java.util.ArrayList<>();
        for (android.view.Display.Mode mode : display.getSupportedModes())
            if (mode.getPhysicalWidth() == current.getPhysicalWidth() && mode.getPhysicalHeight() == current.getPhysicalHeight())
                modes.add(mode.getRefreshRate());
        if (modes.isEmpty()) modes.add(display.getRefreshRate());
        float[] rates = new float[modes.size()];
        for (int i = 0; i < rates.length; i++) rates[i] = modes.get(i);
        return GameSettings.displayRates(rates);
    }
    private final Runnable progress = new Runnable() {
        @Override public void run() {
            if (!started) return;
            refreshPortSettings();
            if (nativeOpenAlRefused()) announceOpenAlUnsupported();
            if (powerTicks++ % 60 == 0) updatePowerSnapshot();
            int result = nativeStatus();
            if (result == Integer.MAX_VALUE) {
                status.setVisibility(View.GONE);
                if (launch != null) launch.firstFrame(root);
                if((nativeTouchContext()&3)==3)offerTouchVisibility();
            } else if (result != Integer.MIN_VALUE) {
                if (result != 0 && getIntent().getBooleanExtra("crash.watched", false)) {
                    /* The crash monitor (GameWatchActivity) shows the report; without it the message below stays. */
                    setResult(RESULT_FIRST_USER, new Intent().putExtra("crash.exitCode", result));
                    finish();
                    android.os.Process.killProcess(android.os.Process.myPid());
                    return;
                }
                /* A clean exit returns to the launcher; another code stays on screen. */
                if (launch != null) launch.exited(result);
                status.setText(String.format(java.util.Locale.ROOT, say("The game stopped: code %d. Log: userdata/ut3.log",
                    "Игра остановилась: код %d. Журнал: userdata/ut3.log", "Das Spiel wurde beendet: Code %d. Protokoll: userdata/ut3.log",
                    "Gra zatrzymała się: kod %d. Dziennik: userdata/ut3.log"), result));
                status.setVisibility(View.VISIBLE);
                return;
            }
            handler.postDelayed(this, 500);
        }
    };

    /** The selected renderer could not start or lost its GPU device (host/rhi_vulkan.c ut3_renderer_failed through
     *  host/android_main.c, on the render thread). No other renderer takes over (owner's decision, 24 November 2026;
     *  the former Vulkan -> OpenGL ES fallback with a toast is gone): the launcher opens and offers its next renderer,
     *  and this process ends. The native record (`recorded`) carries the time since the first frame the renderer
     *  presented, which the status poll learns later: it is kept, and Launch.rendererFailed, which writes the record
     *  from this side's first frame, runs only when the native one is missing. Under the crash monitor
     *  (GameWatchActivity) the start ends with RESULT_OK and code 0: a renderer failure is no crash report. */
    private static void onRendererFailed(String reason, boolean deviceLost, boolean recorded) {
        GameActivity activity = current.get();
        android.util.Log.e("UT3", "renderer failure (" + (deviceLost ? "GPU device lost" : "did not start") + "): " + reason);
        if (activity == null) return;
        if (!recorded && activity.launch != null) activity.launch.rendererFailed(reason, deviceLost);
        if (activity.getIntent().getBooleanExtra("crash.watched", false))
            activity.setResult(RESULT_OK, new Intent().putExtra("crash.exitCode", 0));
        if (activity.launch != null) Launch.openLauncher(activity, activity.launch.distribution());
        activity.finish();
        android.os.Process.killProcess(android.os.Process.myPid());
    }

    /** OpenAL (AAudio / EAX) needs Android 10: the game's settings refused to switch it on, or a saved
     *  choice of it was opened as Generic Software. In the game's language, one dialog at a time. */
    private void announceOpenAlUnsupported() {
        if (isFinishing() || (openAlDialog != null && openAlDialog.isShowing())) return;
        String message = GameSettings.openAlUnsupported(gameLanguage, Build.VERSION.RELEASE);
        android.util.Log.w("UT3", "OpenAL (EAX): " + message);
        openAlDialog = new AlertDialog.Builder(this).setTitle("OpenAL (AAudio / EAX)").setMessage(message)
            .setPositiveButton("RUS".equals(gameLanguage) ? "ОК" : "OK", null).show();
    }

    private void updatePowerSnapshot() {
        Intent battery = registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        if (battery == null) { nativePower(-1, -1, -1, -1, 1); return; }
        nativePower(battery.getIntExtra(BatteryManager.EXTRA_PLUGGED, -1),
            battery.hasExtra(BatteryManager.EXTRA_PRESENT) ?
                (battery.getBooleanExtra(BatteryManager.EXTRA_PRESENT, false) ? 1 : 0) : -1,
            battery.getIntExtra(BatteryManager.EXTRA_LEVEL, -1),
            battery.getIntExtra(BatteryManager.EXTRA_SCALE, -1),
            battery.getIntExtra(BatteryManager.EXTRA_STATUS, BatteryManager.BATTERY_STATUS_UNKNOWN));
    }

    private void immersive() {
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN |
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY |
            View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN |
            View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused) immersive();
        else if (controls != null) { controls.windowFocusLost(); controls.releaseGamepad(true); }
    }

    /* A gamepad that goes away mid-press sends no further edges. */
    private final android.hardware.input.InputManager.InputDeviceListener gamepads =
        new android.hardware.input.InputManager.InputDeviceListener() {
            @Override public void onInputDeviceAdded(int id) { refreshExternalInput(); }
            @Override public void onInputDeviceChanged(int id) { refreshExternalInput(); }
            @Override public void onInputDeviceRemoved(int id) {
                refreshExternalInput();
                if (controls != null) controls.releaseGamepad(GameControls.gamepadAttached());
            }
        };

    /** The launcher's "crash_monitor" option (port.json) as the player set it. Read from the launcher's
     *  choices file: the launcher runs in its own process, and Launch.attach() exports options to this
     *  process's environment only later in onCreate. */
    private boolean crashMonitorWanted() {
        java.util.Properties choices = new java.util.Properties();
        try (java.io.FileInputStream in = new java.io.FileInputStream(new File(getFilesDir(), "launcher/choices.properties"))) {
            choices.load(in);
        } catch (IOException | IllegalArgumentException unreadable) {
            return false;
        }
        String monitor = choices.getProperty("option.crash_monitor", "0");
        return "1".equals(monitor) || "true".equals(monitor);
    }

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        setVolumeControlStream(android.media.AudioManager.STREAM_MUSIC);
        /* The launcher's crash monitor option: GameWatchActivity, in a second process that stays for the
           whole game, starts the game and shows the reason after a crash. Off, the game starts here. */
        if (!getIntent().getBooleanExtra("crash.watched", false) && crashMonitorWanted()) {
            Intent watch = new Intent(this, GameWatchActivity.class);
            if (getIntent().getExtras() != null) watch.putExtras(getIntent().getExtras());
            startActivity(watch);
            finish();
            return;
        }
        setResult(RESULT_OK);
        current = new java.lang.ref.WeakReference<>(this);
        if (!crashHandlerInstalled) {
            Thread.UncaughtExceptionHandler previous = Thread.getDefaultUncaughtExceptionHandler();
            Thread.setDefaultUncaughtExceptionHandler((thread, error) -> {
                try {
                    java.io.StringWriter text = new java.io.StringWriter();
                    error.printStackTrace(new java.io.PrintWriter(text));
                    CrashReport.write(new File(UserData.directory(this), "ut3-crash.txt"),
                        "Java crash on " + thread.getName() + ":\n" + text);
                } catch (Throwable storageError) { android.util.Log.e("UT3", "Java crash journal", storageError); }
                if (previous != null) previous.uncaughtException(thread, error);
            });
            crashHandlerInstalled = true;
        }
        /* Before the engine library: a start that dies while loading it is then already tied to this
           distribution, renderer and process in the launcher's crash record. */
        try {
            launch = Launch.attach(this);
        } catch (RuntimeException noLauncher) {
            android.util.Log.w("UT3", "launcher: " + noLauncher);
        }
        try {
            System.loadLibrary("ut3");
        } catch (UnsatisfiedLinkError error) {
            String message = say("The game library could not be loaded: ", "Не удалось загрузить библиотеку игры: ",
                "Die Spielbibliothek konnte nicht geladen werden: ", "Nie udało się wczytać biblioteki gry: ") + error.getMessage();
            android.util.Log.e("UT3", message);
            if (launch != null) launch.failed(message);
            new AlertDialog.Builder(this).setTitle("Unreal Tournament 3").setMessage(message)
                .setPositiveButton(say("Close", "Закрыть", "Schließen", "Zamknij"), (dialog, which) -> {
                    if (launch != null) Launch.openLauncher(this, launch.distribution());
                    finish();
                }).setCancelable(false).show();
            return;
        }
        nativeLoaded = true;
        attachArchive();
        try {
            PortCrypto.init(getExternalFilesDir(null));
            preferencesRoot = UserData.prepare(this);
            portPreferences = new PortPreferences(preferencesRoot);
        }
        catch (IOException error) {
            if (launch != null) launch.failed(error.getMessage());
            new AlertDialog.Builder(this).setTitle(say("UT3 storage", "Хранилище UT3", "UT3-Speicher", "Pamięć UT3")).setMessage(error.getMessage())
                .setPositiveButton(say("Close", "Закрыть", "Schließen", "Zamknij"), (dialog, which) -> {
                    if (launch != null) Launch.openLauncher(this, launch.distribution());
                    finish();
                }).setCancelable(false).show();
            return;
        }
        phoneInterface();
        try {
            android.net.wifi.WifiManager wifi = (android.net.wifi.WifiManager) getApplicationContext()
                .getSystemService(WIFI_SERVICE);
            if (wifi != null) {
                lanLock = wifi.createMulticastLock("UT3:lan");
                lanLock.setReferenceCounted(false);
            }
        } catch (RuntimeException e) {
            android.util.Log.w("UT3", "no Wi-Fi multicast lock: " + e);
        }
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        WindowManager.LayoutParams windowOptions = getWindow().getAttributes();
        windowOptions.preferredRefreshRate = fpsLimit();
        if (Build.VERSION.SDK_INT >= 28)
            windowOptions.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        getWindow().setAttributes(windowOptions);
        immersive();
        /* Target SDK 36+: the system's back is no longer a key or onBackPressed() on Android 16+. */
        if (Build.VERSION.SDK_INT >= 33)
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(android.window.OnBackInvokedDispatcher.PRIORITY_DEFAULT, this::back);
        root = new FrameLayout(this);
        if (Build.VERSION.SDK_INT >= 26) root.setDefaultFocusHighlightEnabled(false);
        SurfaceView surface = new SurfaceView(this);
        if (Build.VERSION.SDK_INT >= 26) surface.setDefaultFocusHighlightEnabled(false);
        surface.getHolder().addCallback(this);
        root.addView(surface);
        controls = new GameControls(this);
        if (Build.VERSION.SDK_INT >= 26) controls.setDefaultFocusHighlightEnabled(false);
        controls.setSettingsAction(this::openPortSettings);
        root.addView(controls);
        status = new TextView(this);
        if (Build.VERSION.SDK_INT >= 26) status.setDefaultFocusHighlightEnabled(false);
        status.setTextColor(0xFFFFFFFF);
        status.setBackgroundColor(0xC0000000);
        status.setTextSize(18);
        status.setPadding(24, 16, 24, 16);
        status.setGravity(Gravity.CENTER);
        FrameLayout.LayoutParams label = new FrameLayout.LayoutParams(-1, -2, Gravity.BOTTOM);
        root.addView(status, label);
        addShaderPanel();
        status.setOnClickListener(v -> {
            if (Build.VERSION.SDK_INT >= 30 && !Environment.isExternalStorageManager()) {
                Intent intent = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                                           Uri.parse("package:" + getPackageName()));
                startActivity(intent);
            }
        });
        setContentView(root);
        String requested = currentRenderer(getIntent().getStringExtra("renderer"));
        if (!supportedRenderer(requested)) requested = currentRenderer(portPreferences.getString("renderer", "gles"));
        renderer = supportedRenderer(requested) ? requested : "gles";
        startIfReady();
    }

    /** The DXVK modes left the port (24 November 2026): a setting that still names one selects the native
     *  Vulkan renderer on the same driver, as the launcher's "aliases" do. */
    private static String currentRenderer(String renderer) {
        return "dxvk".equals(renderer) ? "vulkan" : "dxvk-turnip".equals(renderer) ? "vulkan-turnip" : renderer;
    }

    private static boolean supportedRenderer(String renderer) {
        return "gles".equals(renderer) || "vulkan".equals(renderer) || "vulkan-turnip".equals(renderer) ||
            "vulkan-panvk".equals(renderer);
    }

    private void startIfReady() {
        if (started || !surfaceReady || renderer == null || displayWidth <= 0 || displayHeight <= 0 || displayWidth < displayHeight) return;
        File game = gameFolder();
        if (Build.VERSION.SDK_INT >= 30 && !Environment.isExternalStorageManager()) {
            refuse(String.format(say("UT3 needs access to its files. Tap to allow access to %s.",
                "Нужен доступ к файлам UT3. Нажмите, чтобы разрешить доступ к %s.",
                "UT3 braucht Zugriff auf seine Dateien. Tippen Sie, um den Zugriff auf %s zu erlauben.",
                "UT3 potrzebuje dostępu do swoich plików. Dotknij, aby zezwolić na dostęp do %s."), game.getParent()));
            return;
        }
        if (Build.VERSION.SDK_INT == 29 && checkSelfPermission("android.permission.READ_EXTERNAL_STORAGE") != 0) {
            requestPermissions(new String[]{"android.permission.READ_EXTERNAL_STORAGE", "android.permission.WRITE_EXTERNAL_STORAGE"}, 1);
            return;
        }
        if (!GameFiles.isDirectory(game, "UTGame")) {
            refuse(String.format(say("Game data not found: %s.", "Не найдены данные игры: %s.",
                "Spieldaten nicht gefunden: %s.", "Nie znaleziono danych gry: %s."), game));
            return;
        }
        File userdata;
        try {
            File root = UserData.prepare(this);
            if (!root.equals(preferencesRoot)) {
                portPreferences = new PortPreferences(root);
                preferencesRoot = root;
                controls.requestSettingsReload();
            }
            userdata = new File(root, "userdata");
        }
        catch (IOException error) {
            refuse(say("UT3 storage is unavailable: ", "Хранилище UT3 недоступно: ",
                "UT3-Speicher nicht verfügbar: ", "Pamięć UT3 jest niedostępna: ") + error.getMessage());
            return;
        }
        if (!userdata.isDirectory() && !userdata.mkdirs()) {
            refuse(say("Could not create the userdata folder.", "Не удалось создать папку userdata.",
                "Der Ordner userdata konnte nicht angelegt werden.", "Nie udało się utworzyć folderu userdata."));
            return;
        }
        int renderWidth, renderHeight;
        try {
            String preferred = portPreferences.getString("language", null);
            String language = GameSettings.languageForLaunch(game, preferred, java.util.Locale.getDefault());
            if ("dxvk-turnip".equals(renderer)) {
                File debug = new File(userdata, "tu-debug.txt");
                if (!debug.exists() && !debug.createNewFile()) throw new IOException("Cannot create driver diagnostics file");
            }
            File engine = new File(userdata, "Documents/My Games/Unreal Tournament 3/UTGame/Config/UTEngine.ini");
            int[] resolution = GameSettings.renderSize(engine, displayWidth, displayHeight);
            renderWidth = resolution[0];
            renderHeight = resolution[1];
            GameSettings.prepare(engine, game, renderWidth, renderHeight, fpsLimit(), language, renderer);
            String options = "INT".equals(language) ? "AndroidPortOptions.ini" : "AndroidPortOptions-" + language + ".ini";
            gameLanguage = language;
            GameSettings.prepareNativeUi(engine, game, userdata, asset("AndroidPort.u"),
                GameSettings.displayOptions(new String(asset(options), StandardCharsets.UTF_8), displayRates(),
                    GameSettings.openAlSupported(userdata, Build.VERSION.SDK_INT)));
            if (GameSettings.signInCleared)
                try { android.system.Os.setenv("UT3_SIGN_IN_CLEARED", "1", true); }
                catch (android.system.ErrnoException ignored) { /* only a log line */ }
            if (!language.equals(preferred)) {
                portPreferences.put("language", language);
                portPreferences.save();
                controls.requestSettingsReload();
            }
        } catch (IOException | IllegalArgumentException error) {
            refuse(say("Could not prepare the game's settings: ", "Не удалось подготовить настройки игры: ",
                "Die Spieleinstellungen konnten nicht vorbereitet werden: ", "Nie udało się przygotować ustawień gry: ") + error.getMessage());
            return;
        }
        int fps = fpsLimit();
        int error = nativePostfx(portPreferences.getBoolean("fsr1",false),portPreferences.getBoolean("sgsr1",false),portPreferences.getBoolean("antialias",false));
        if (error == 0) error = nativeConfigure(fps, getIntent().getIntExtra("queryWaitUs", 0),
            getIntent().getIntExtra("precacheWaitUs", 50), getIntent().getBooleanExtra("benchmark", false));
        // Many small files: the app's own storage opens them far faster than shared storage.
        try { android.system.Os.setenv("UT3_CACHE_DIR", getNoBackupFilesDir().getPath(), true); }
        catch (android.system.ErrnoException ignored) { /* the cache stays in userdata */ }
        if (error == 0) error = nativeStart(userdata.getAbsolutePath(), renderer, getIntent().getBooleanExtra("fixedSeed", false), renderWidth, renderHeight,
            portPreferences.getInt("executionMode", 0) == 1 ? 1 : 0, getAssets());
        if (error != 0) {
            refuse(say("Could not start the game thread: ", "Не удалось запустить игровой поток: ",
                "Der Spiel-Thread konnte nicht gestartet werden: ", "Nie udało się uruchomić wątku gry: ") + error);
            return;
        }
        started = true;
        // DXVK's own HUD is also available through userdata/dxvk.conf.
        fpsOverlay = FpsOverlay.create(this, android.system.Os.getenv("PORT_OPTION_FPS_COUNTER"),
            GameActivity::nativeFrameTimes, () -> renderer, () -> fps, GameActivity::nativeGpuStrings);
        if (fpsOverlay != null) {
            if (Build.VERSION.SDK_INT >= 26) fpsOverlay.setDefaultFocusHighlightEnabled(false);
            root.addView(fpsOverlay, 1, new FrameLayout.LayoutParams(-1, -1));
            fpsOverlay.start();
        }
        if (launch != null) launch.starting();
        status.setClickable(false);
        String backend = "vulkan-turnip".equals(renderer) ? "Vulkan (Turnip)" : "vulkan-panvk".equals(renderer) ? "Vulkan (PanVK)" :
            "vulkan".equals(renderer) ? "Vulkan" : renderer.startsWith("dxvk") ? "DXVK (Vulkan)" : "OpenGL ES";
        status.setText(say("Loading Unreal Tournament 3 — ", "Загрузка Unreal Tournament 3 — ", "Unreal Tournament 3 wird geladen — ",
            "Wczytywanie Unreal Tournament 3 — ") + backend + "…");
        handler.post(progress);
    }

    @Override public void surfaceCreated(SurfaceHolder holder) {
        nativeSurface(holder.getSurface());
        surfaceReady = true;
        startIfReady();
    }
    @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        displayWidth = width;
        displayHeight = height;
        nativeSurface(holder.getSurface());
        startIfReady();
    }
    @Override public void surfaceDestroyed(SurfaceHolder holder) {
        surfaceReady = false;
        controls.release();
        controls.releaseGamepad(true);
        nativeSurface(null);
    }
    @Override protected void onResume() {
        super.onResume();
        if (portPreferences != null) {
            ((android.hardware.input.InputManager) getSystemService(INPUT_SERVICE)).registerInputDeviceListener(gamepads, handler);
            refreshExternalInput();
            if (lanLock != null && !lanLock.isHeld()) lanLock.acquire();
            updatePowerSnapshot(); nativePause(false); startIfReady();
        }
        if (fpsOverlay != null) fpsOverlay.start();
    }
    @Override protected void onPause() {
        if (portPreferences != null)
            ((android.hardware.input.InputManager) getSystemService(INPUT_SERVICE)).unregisterInputDeviceListener(gamepads);
        if (lanLock != null && lanLock.isHeld()) lanLock.release();
        if (controls != null) { controls.release(); controls.releaseGamepad(true); }
        if (fpsOverlay != null) fpsOverlay.stop();
        if (nativeLoaded) nativePause(true);
        super.onPause();
    }
    @Override protected void onDestroy() {
        handler.removeCallbacks(progress);
        handler.removeCallbacks(shaderPoll);
        if (fpsOverlay != null) fpsOverlay.stop();
        settingsIO.shutdown();
        super.onDestroy();
    }
    @Override public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(request, permissions, results);
        if (request == 1 && results.length > 0 && results[0] == 0) startIfReady();
    }
    @Override public void onBackPressed() { back(); }

    /** Back before the game started (files or access missing) leads to the launcher; in the game it
     *  closes the touch layer's panel or is the game's Escape. */
    private void back() {
        if (!started) {
            if (launch != null) {
                Launch.openLauncher(this, launch.distribution());
                finish();
            } else {
                super.onBackPressed();
            }
            return;
        }
        if (controls != null && controls.handleBack()) return;
        nativeKey(27, true);
        nativeKey(27, false);
    }
    private long backDownTime = -1;
    private boolean backConsumed;
    @Override public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (started && controls != null && (controls.gamepadMotion(event) || controls.mouseMotion(event))) return true;
        return super.dispatchGenericMotionEvent(event);
    }
    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        int key = event.getKeyCode(), vk = 0;
        if (started && controls != null && controls.mouseKey(event)) return true;
        if (started && controls != null && key != KeyEvent.KEYCODE_BACK && controls.gamepadKey(event)) return true;
        if (key == KeyEvent.KEYCODE_BACK) {
            if (!started) {
                if (event.getAction() == KeyEvent.ACTION_UP) back();
                return true;
            }
            if (event.getAction() == KeyEvent.ACTION_DOWN) {
                if (backDownTime != event.getDownTime()) {
                    backDownTime = event.getDownTime();
                    backConsumed = controls != null && controls.handleBack();
                }
                if (!backConsumed) nativeKey(27, true);
                return true;
            }
            if (event.getAction() == KeyEvent.ACTION_UP) {
                if (backDownTime == event.getDownTime()) {
                    if (!backConsumed) nativeKey(27, false);
                    backDownTime = -1;
                    backConsumed = false;
                }
                return true;
            }
        }
        if (key >= KeyEvent.KEYCODE_A && key <= KeyEvent.KEYCODE_Z) vk = 'A' + key - KeyEvent.KEYCODE_A;
        else if (key >= KeyEvent.KEYCODE_0 && key <= KeyEvent.KEYCODE_9) vk = '0' + key - KeyEvent.KEYCODE_0;
        else if (key >= KeyEvent.KEYCODE_F1 && key <= KeyEvent.KEYCODE_F12) vk = 0x70 + key - KeyEvent.KEYCODE_F1;
        else if (key == KeyEvent.KEYCODE_SPACE) vk = 32;
        else if (key == KeyEvent.KEYCODE_ENTER) vk = 13;
        else if (key == KeyEvent.KEYCODE_GRAVE) vk = 0xC0;
        else if (key == KeyEvent.KEYCODE_MINUS) vk = 0xBD;
        else if (key == KeyEvent.KEYCODE_PERIOD) vk = 0xBE;
        else if (key == KeyEvent.KEYCODE_DEL) vk = 8;
        else if (key == KeyEvent.KEYCODE_ESCAPE) vk = 27;
        else if (key == KeyEvent.KEYCODE_DPAD_UP) vk = 0x26;
        else if (key == KeyEvent.KEYCODE_DPAD_DOWN) vk = 0x28;
        else if (key == KeyEvent.KEYCODE_DPAD_LEFT) vk = 0x25;
        else if (key == KeyEvent.KEYCODE_DPAD_RIGHT) vk = 0x27;
        else if (key == KeyEvent.KEYCODE_TAB) vk = 9;
        if (vk != 0 && (event.getAction() == KeyEvent.ACTION_DOWN || event.getAction() == KeyEvent.ACTION_UP)) {
            nativeKey(vk, event.getAction() == KeyEvent.ACTION_DOWN);
            return true;
        }
        return super.dispatchKeyEvent(event);
    }
}
