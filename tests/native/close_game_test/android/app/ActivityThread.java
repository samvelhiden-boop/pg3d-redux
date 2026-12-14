package android.app;

/** Made-up stand-in for Android's class. */
public class ActivityThread {
    public static String mode = "";
    public static int tasks, finished, attempts;

    public static Application currentApplication() {
        if (mode.equals("app throws")) throw new IllegalStateException();
        return mode.equals("no app") ? null : new Application();
    }

    static void finish() {
        attempts++;
        if (mode.equals("finish throws")) throw new IllegalArgumentException();
        if (mode.equals("one finish throws") && attempts == 1) throw new IllegalArgumentException();
        if (mode.equals("finish error")) throw new NoSuchMethodError();
        finished++;
    }
}
