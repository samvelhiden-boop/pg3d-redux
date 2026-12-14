package org.redux.installer;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.PendingIntent;
import android.content.ActivityNotFoundException;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageInfo;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.DocumentsContract;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;

/** Adds the mod to the player's own copy of the game and opens Android's installer. */
public final class MainActivity extends Activity {
    private static final String GAME = "com.pixel.gun3d";
    private static final String SITE = "https://samvelhiden-boop.github.io/pg3d-redux/";
    private static final String ORIGINAL = "https://www.apkmirror.com/apk/pixel-gun-3d/pixel-gun-3d-pocket-edition/"
            + "pixel-gun-3d-pocket-edition-23-1-3-release/";
    /** SHA-256 of the certificate that signs Redux: nothing else is ever installed. */
    private static final String REDUX_CERT = "7ce607397f79b02c51ff2be2ec6227a33bb2dae839d6065d638b0aa97a8498d4";
    private static final String ACTION_RESULT = "org.redux.installer.RESULT";
    /** Before Android 13 only this app, the owner of the pending intent, may send the result. */
    private static final String RESULT_PERMISSION = "org.redux.installer.permission.RESULT";
    private static final int MAX_PATCH = 64 << 20;
    private static final int PICK = 1;

    private enum Game { NONE, OTHER, OLD_REDUX, CURRENT }

    private TextView title, text;
    private ProgressBar bar;
    private Button main, second;
    private Patch patch;
    private BroadcastReceiver results;
    private boolean busy;
    private boolean installing; // Android has the file; its answer comes to handleResult
    private int shownPercent;

    /** A message for the player. */
    private static final class Problem extends IOException {
        Problem(String message) { super(message); }
    }

    private interface Job { void run() throws IOException; }

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().setStatusBarColor(0xff141414);
        getWindow().setNavigationBarColor(0xff141414);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setGravity(Gravity.CENTER_VERTICAL);
        box.setPadding(dp(24), dp(24), dp(24), dp(24));
        title = label(26, Color.WHITE);
        text = label(17, 0xffdddddd);
        text.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        main = button(0xffd9480f);
        second = button(0xff3a3a3a);
        for (View v : new View[] {title, text, bar, main, second}) {
            LinearLayout.LayoutParams at = new LinearLayout.LayoutParams(-1, -2);
            at.topMargin = dp(16);
            box.addView(v, at);
        }
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setBackgroundColor(0xff141414);
        scroll.addView(box);
        setContentView(scroll);
        results = new BroadcastReceiver() {
            @Override public void onReceive(Context context, Intent intent) { handleResult(intent); }
        };
        IntentFilter filter = new IntentFilter(ACTION_RESULT);
        if (Build.VERSION.SDK_INT >= 33) registerReceiver(results, filter, Context.RECEIVER_NOT_EXPORTED);
        else registerReceiver(results, filter, RESULT_PERMISSION, null);
        refresh();
    }

    @Override protected void onDestroy() {
        unregisterReceiver(results);
        super.onDestroy();
    }

    @Override protected void onResume() {
        super.onResume();
        if (patch != null && !busy && !installing) refresh(); // back from removing or installing the game
    }

    // ------------------------------------------------------------- the steps

    private void refresh() {
        installing = false;
        work("Проверяю…", () -> {
            if (patch == null) patch = new Patch(download(SITE + "redux.patch"));
            Game game = installed();
            boolean have = original().length() == patch.sourceSize;
            runOnUiThread(() -> offer(game, have));
        });
    }

    private void offer(Game game, boolean haveOriginal) {
        String name = "Redux " + patch.version;
        if (game == Game.CURRENT) {
            show(name, "Установлена последняя версия. Можно играть.", "Играть", this::play, null, null);
        } else if (game == Game.OTHER) {
            show(name, "На телефоне стоит обычная Pixel Gun 3D. Вместе с Redux она не работает, её нужно удалить."
                    + "\n\nПрогресс, который хранится на телефоне, удалится вместе с ней.",
                    "Удалить обычную игру", this::confirmRemoval, null, null);
        } else if (haveOriginal) {
            show(name, game == Game.OLD_REDUX ? "Есть новая версия. Прогресс сохранится."
                            : "Всё готово к установке. В первый раз запускай игру через Wi-Fi: она докачает свои файлы.",
                    game == Game.OLD_REDUX ? "Обновить" : "Установить", this::build, null, null);
        } else {
            show(name, "Тестовая версия: возможны вылеты и потеря прогресса.\n\n"
                            + "1. Скачай оригинальную игру 23.1.3 с APKMirror: вариант arm64-v8a, номер 268411. "
                            + "Устанавливать её не нужно.\n\n2. Вернись сюда и выбери скачанный файл. "
                            + "Он нужен один раз, дальше обновления ставятся без него.",
                    "Выбрать скачанный APK", this::pick, "Открыть APKMirror", () -> open(ORIGINAL));
        }
    }

    private void confirmRemoval() {
        new AlertDialog.Builder(this).setTitle("Удалить обычную Pixel Gun 3D?")
                .setMessage("Её прогресс на этом телефоне удалится, вернуть его будет нельзя.")
                .setNegativeButton("Отмена", null)
                .setPositiveButton("Дальше", (d, w) -> startActivity(
                        new Intent(Intent.ACTION_DELETE, Uri.parse("package:" + GAME))))
                .show();
    }

    private void pick() {
        try {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT)
                    .addCategory(Intent.CATEGORY_OPENABLE).setType("*/*")
                    .putExtra(Intent.EXTRA_MIME_TYPES, new String[] {
                            "application/vnd.android.package-archive", "application/octet-stream", "application/zip"});
            if (Build.VERSION.SDK_INT >= 26) intent.putExtra(DocumentsContract.EXTRA_INITIAL_URI,
                    DocumentsContract.buildDocumentUri("com.android.externalstorage.documents", "primary:Download"));
            startActivityForResult(intent, PICK);
        } catch (ActivityNotFoundException e) {
            fail("На телефоне нет приложения для выбора файлов.");
        }
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        if (request != PICK || result != RESULT_OK || data == null || data.getData() == null || patch == null) return;
        Uri uri = data.getData();
        work("Проверяю файл…", () -> {
            File copy = new File(getCacheDir(), "picked.apk");
            try {
                needSpace(patch.sourceSize + patch.targetSize);
                long size = 0;
                try (InputStream in = getContentResolver().openInputStream(uri);
                     OutputStream out = new FileOutputStream(copy)) {
                    if (in == null) throw new Problem("Не получилось открыть файл.");
                    byte[] buffer = new byte[1 << 16];
                    for (int n; (n = in.read(buffer)) > 0; ) {
                        size += n;
                        if (size > patch.sourceSize) break;
                        out.write(buffer, 0, n);
                        progress(size, patch.sourceSize);
                    }
                } catch (SecurityException e) {
                    throw new Problem("Нет доступа к этому файлу.");
                }
                if (size != patch.sourceSize || !patch.isSource(copy))
                    throw new Problem("Это другой файл. Нужен вариант 23.1.3 (268411) arm64-v8a с APKMirror, его размер "
                            + patch.sourceSize + " байт.");
                if (!copy.renameTo(original())) throw new Problem("Не получилось сохранить файл.");
            } finally {
                copy.delete();
            }
            runOnUiThread(() -> { done(); build(); });
        });
    }

    private void build() {
        work("Собираю Redux…", () -> {
            File apk = new File(getCacheDir(), "redux.apk");
            try {
                if (!patch.isSource(original())) {
                    original().delete();
                    throw new Problem("Сохранённый файл игры повреждён. Выбери его ещё раз.");
                }
                needSpace(2 * patch.targetSize);
                patch.apply(original(), apk, this::progress);
                if (!REDUX_CERT.equals(signer(getPackageManager().getPackageArchiveInfo(
                        apk.getPath(), PackageManager.GET_SIGNATURES))))
                    throw new Problem("У собранного файла неверная подпись. Установка остановлена.");
                install(apk);
            } finally {
                apk.delete();
            }
        });
    }

    private void install(File apk) throws IOException {
        PackageInstaller installer = getPackageManager().getPackageInstaller();
        for (PackageInstaller.SessionInfo old : installer.getMySessions()) {
            try {
                installer.abandonSession(old.getSessionId());
            } catch (SecurityException ignored) { /* already finished */ }
        }
        PackageInstaller.SessionParams params =
                new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
        params.setAppPackageName(GAME);
        params.setSize(apk.length());
        int id = installer.createSession(params);
        try (PackageInstaller.Session session = installer.openSession(id)) {
            try (InputStream in = new FileInputStream(apk);
                 OutputStream out = session.openWrite("redux.apk", 0, apk.length())) {
                byte[] buffer = new byte[1 << 16];
                for (int n; (n = in.read(buffer)) > 0; ) out.write(buffer, 0, n);
                session.fsync(out);
            }
            int flags = PendingIntent.FLAG_UPDATE_CURRENT
                    | (Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0);
            runOnUiThread(() -> {
                installing = true;
                show(title.getText().toString(), "Подтверди установку в окне Android. Если телефон спросит, разреши "
                        + "установку из Redux Installer.", "Проверить ещё раз", this::refresh, null, null);
            });
            session.commit(PendingIntent.getBroadcast(this, id,
                    new Intent(ACTION_RESULT).setPackage(getPackageName()), flags).getIntentSender());
        }
    }

    /** What Android says about the installation. */
    private void handleResult(Intent intent) {
        int status = intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
        if (status == PackageInstaller.STATUS_PENDING_USER_ACTION) {
            @SuppressWarnings("deprecation") Intent confirm = intent.getParcelableExtra(Intent.EXTRA_INTENT);
            if (confirm != null) startActivity(confirm);
            return;
        }
        installing = false;
        if (status == PackageInstaller.STATUS_SUCCESS) {
            refresh();
        } else if (status == PackageInstaller.STATUS_FAILURE_ABORTED) {
            fail("Установка отменена.");
        } else if (status == PackageInstaller.STATUS_FAILURE_CONFLICT) {
            fail("Мешает другая Pixel Gun 3D. Удали её и попробуй ещё раз.");
        } else if (status == PackageInstaller.STATUS_FAILURE_STORAGE) {
            fail("Не хватает места на телефоне.");
        } else if (status == PackageInstaller.STATUS_FAILURE_INCOMPATIBLE) {
            fail("Этот телефон не подходит: нужен 64-битный процессор (arm64).");
        } else {
            fail("Android не установил Redux: " + intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE));
        }
    }

    // ------------------------------------------------------------- helpers

    private File original() { return new File(getFilesDir(), "original-23.1.3.apk"); }

    private Game installed() throws IOException {
        PackageInfo info;
        try {
            info = getPackageManager().getPackageInfo(GAME, PackageManager.GET_SIGNATURES);
        } catch (PackageManager.NameNotFoundException e) {
            return Game.NONE;
        }
        if (!REDUX_CERT.equals(signer(info))) return Game.OTHER;
        return patch.isTarget(new File(info.applicationInfo.sourceDir)) ? Game.CURRENT : Game.OLD_REDUX;
    }

    @SuppressWarnings("deprecation")
    private static String signer(PackageInfo info) {
        Signature[] all = info == null ? null : info.signatures;
        return all == null || all.length != 1 ? "" : Patch.hex(Patch.digest().digest(all[0].toByteArray()));
    }

    private void needSpace(long bytes) throws Problem {
        if (getCacheDir().getUsableSpace() < bytes + (100L << 20))
            throw new Problem("Не хватает места. Освободи " + ((bytes >> 20) + 100) + " МБ и попробуй ещё раз.");
    }

    private static byte[] download(String address) throws IOException {
        HttpURLConnection c = (HttpURLConnection) new URL(address).openConnection();
        c.setConnectTimeout(15000);
        c.setReadTimeout(30000);
        c.setUseCaches(false);
        try {
            if (c.getResponseCode() != 200) throw new IOException("HTTP " + c.getResponseCode());
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            try (InputStream in = c.getInputStream()) {
                byte[] buffer = new byte[1 << 16];
                for (int n; (n = in.read(buffer)) > 0; ) {
                    out.write(buffer, 0, n);
                    if (out.size() > MAX_PATCH) throw new IOException("too big");
                }
            }
            return out.toByteArray();
        } catch (IOException e) {
            throw new Problem("Не получилось скачать мод. Проверь интернет.");
        } finally {
            c.disconnect();
        }
    }

    private void work(String what, Job job) {
        if (busy) return;
        busy = true;
        shownPercent = -1;
        say(what);
        bar.setIndeterminate(true);
        bar.setVisibility(View.VISIBLE);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        new Thread(() -> {
            String problem = null;
            try {
                job.run();
            } catch (Problem e) {
                problem = e.getMessage();
            } catch (Exception e) {
                problem = "Не получилось: " + e.getMessage();
            }
            String message = problem;
            runOnUiThread(() -> { if (message != null) fail(message); });
        }).start();
    }

    private void done() {
        busy = false;
        bar.setVisibility(View.GONE);
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    private void progress(long at, long total) {
        int percent = (int) (100 * at / total);
        if (percent == shownPercent) return;
        shownPercent = percent;
        runOnUiThread(() -> { bar.setIndeterminate(false); bar.setProgress(percent); });
    }

    private void say(String what) {
        text.setText(what);
        if (title.length() == 0) title.setText("Redux");
        main.setVisibility(View.GONE);
        second.setVisibility(View.GONE);
    }

    private void fail(String message) {
        show(title.getText().toString(), message, "Продолжить", this::refresh, null, null);
    }

    private void show(String head, String body, String action, Runnable run, String other, Runnable runOther) {
        done();
        title.setText(head);
        text.setText(body);
        set(main, action, run);
        set(second, other, runOther);
    }

    private void set(Button b, String name, Runnable run) {
        b.setVisibility(name == null ? View.GONE : View.VISIBLE);
        b.setText(name);
        b.setOnClickListener(v -> run.run());
    }

    private void play() {
        Intent game = getPackageManager().getLaunchIntentForPackage(GAME);
        if (game != null) startActivity(game);
    }

    private void open(String address) {
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(address)));
        } catch (ActivityNotFoundException e) {
            fail("На телефоне нет браузера. Адрес: " + address);
        }
    }

    private TextView label(int size, int color) {
        TextView v = new TextView(this);
        v.setTextSize(size);
        v.setTextColor(color);
        return v;
    }

    private Button button(int color) {
        Button b = new Button(this);
        GradientDrawable shape = new GradientDrawable();
        shape.setColor(color);
        shape.setCornerRadius(dp(10));
        b.setBackground(shape);
        b.setTextColor(Color.WHITE);
        b.setTextSize(17);
        b.setAllCaps(false);
        b.setMinHeight(dp(56));
        b.setVisibility(View.GONE);
        return b;
    }

    private int dp(int n) { return Math.round(n * getResources().getDisplayMetrics().density); }
}
