package android.app;

public class Application extends android.content.Context {
    @Override
    public Object getSystemService(String name) {
        if (ActivityThread.mode.equals("no service")) return null;
        if (ActivityThread.mode.equals("service throws")) throw new IllegalStateException();
        return name.equals("activity") ? new ActivityManager() : null;
    }
}
