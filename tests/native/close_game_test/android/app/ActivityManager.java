package android.app;

import java.util.ArrayList;
import java.util.List;

public class ActivityManager {
    public static class AppTask {
        public void finishAndRemoveTask() {
            ActivityThread.finish();
        }
    }

    public List<AppTask> getAppTasks() {
        if (ActivityThread.mode.equals("tasks throw")) throw new SecurityException();
        if (ActivityThread.mode.equals("no list")) return null;
        List<AppTask> all = new ArrayList<>();
        for (int i = 0; i < ActivityThread.tasks; i++) {
            all.add(ActivityThread.mode.equals("null task") && i == 0 ? null : new AppTask());
        }
        return all;
    }
}
