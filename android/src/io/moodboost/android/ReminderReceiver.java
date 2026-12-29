// SPDX-License-Identifier: GPL-3.0-or-later
package io.moodboost.android;

import android.Manifest;
import android.app.AlarmManager;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.os.Build;

import java.util.Calendar;

/**
 * Daily check-in reminder: background notification + self-rescheduling
 * inexact alarm. Plain framework APIs only (no androidx in this app).
 *
 * Privacy: the notification carries only the generic reminder message
 * handed over by native code (title/body/channel name + time-of-day).
 * No journal content ever reaches this class, and nothing is logged.
 *
 * Scheduling design (battery-friendly, no exact-alarm permission):
 * one-shot AlarmManager.setAndAllowWhileIdle(RTC_WAKEUP, ...) armed
 * from native code whenever settings are known (vault unlock, toggle,
 * time change, permission grant). On fire, this receiver posts the
 * notification and re-arms the next day from the hour/minute extras,
 * so the chain survives the app being backgrounded or killed.
 *
 * Why setAndAllowWhileIdle over the alternatives:
 *  - It is inexact (the system may batch/delay it slightly), so it
 *    needs no SCHEDULE_EXACT_ALARM / USE_EXACT_ALARM permission and
 *    stays within Android 12+ exact-alarm rules.
 *  - Unlike setWindow()/setInexactRepeating(), it is allowed to fire
 *    during Doze; a 20:00 reminder on an idle phone is not deferred
 *    to the next maintenance window (potentially hours late). The
 *    Doze quota for allow-while-idle alarms is irrelevant at 1/day.
 *  - One-shot + receiver re-arm recomputes the next local time each
 *    day, so DST/timezone changes self-correct; a fixed 24 h
 *    repeating interval would drift off the chosen wall-clock time.
 *
 * Tradeoff (deliberate): reminder settings live in the encrypted
 * vault, and this receiver must not read the vault. The schedule is
 * carried only in the alarm intent extras, with no plaintext
 * SharedPreferences mirror. Alarms do not survive reboot, force-stop,
 * or app update, so after those the reminder stays silent until the
 * next vault unlock / settings change re-arms it. That gap is the
 * price of not persisting schedule metadata outside the vault.
 */
public final class ReminderReceiver extends BroadcastReceiver {
    public static final String ACTION_FIRE =
            "io.moodboost.android.action.REMINDER_FIRE";

    private static final String CHANNEL_ID = "daily_reminder";
    // One fixed id: the in-app fire path and the alarm path post with
    // the same id, so the shade can never hold two reminder entries
    // for the same day (the later post replaces the earlier one).
    private static final int NOTIFICATION_ID = 1001;
    private static final int ALARM_REQUEST_CODE = 1001;
    private static final int OPEN_APP_REQUEST_CODE = 1002;

    private static final String EXTRA_HOUR = "hour";
    private static final String EXTRA_MINUTE = "minute";
    private static final String EXTRA_TITLE = "title";
    private static final String EXTRA_BODY = "body";
    private static final String EXTRA_CHANNEL_NAME = "channelName";

    @Override
    public void onReceive(Context context, Intent intent) {
        if (intent == null || !ACTION_FIRE.equals(intent.getAction())) {
            return;
        }
        int hour = intent.getIntExtra(EXTRA_HOUR, -1);
        int minute = intent.getIntExtra(EXTRA_MINUTE, -1);
        if (hour < 0 || hour > 23 || minute < 0 || minute > 59) {
            // Not an alarm we armed (or extras stripped): never post
            // or re-arm on guessed settings.
            return;
        }
        String title = intent.getStringExtra(EXTRA_TITLE);
        String body = intent.getStringExtra(EXTRA_BODY);
        String channelName = intent.getStringExtra(EXTRA_CHANNEL_NAME);
        showNotification(context, title, body, channelName);
        // Re-arm for the next occurrence. schedule() computes the
        // next future local time, so a late delivery still lands on
        // the correct next day instead of skipping one. Re-arm even
        // if the notification could not post (e.g. permission was
        // revoked): if the user re-grants in system settings, the
        // chain is still alive; native code cancels the alarm when
        // the in-app toggles are turned off.
        schedule(context, hour, minute, title, body, channelName);
    }

    /** Arm (or replace) the next daily reminder alarm. */
    public static void schedule(Context context, int hour, int minute,
                                String title, String body, String channelName) {
        AlarmManager alarms =
                (AlarmManager) context.getSystemService(Context.ALARM_SERVICE);
        if (alarms == null) {
            return;
        }
        ensureChannel(context, channelName);
        long triggerAtMillis = nextTriggerMillis(hour, minute);
        alarms.setAndAllowWhileIdle(AlarmManager.RTC_WAKEUP, triggerAtMillis,
                alarmPendingIntent(context, hour, minute, title, body, channelName));
    }

    /** Cancel the alarm and remove any posted reminder notification. */
    public static void cancel(Context context) {
        AlarmManager alarms =
                (AlarmManager) context.getSystemService(Context.ALARM_SERVICE);
        if (alarms != null) {
            // Extras are not part of PendingIntent identity; matching
            // component/action/request code cancels the armed alarm.
            PendingIntent pending = alarmPendingIntent(context, 0, 0, null, null, null);
            alarms.cancel(pending);
            pending.cancel();
        }
        cancelNotification(context);
    }

    public static void cancelNotification(Context context) {
        NotificationManager notifications = notificationManager(context);
        if (notifications != null) {
            notifications.cancel(NOTIFICATION_ID);
        }
    }

    /**
     * Post the reminder notification (also used by the native in-app
     * fire path). No-op without notification permission / with app
     * notifications disabled in system settings.
     */
    public static void showNotification(Context context, String title,
                                        String body, String channelName) {
        NotificationManager notifications = notificationManager(context);
        if (notifications == null || !notifications.areNotificationsEnabled()) {
            return;
        }
        if (Build.VERSION.SDK_INT >= 33
                && context.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)
                        != PackageManager.PERMISSION_GRANTED) {
            return;
        }
        ensureChannel(context, channelName);

        Intent openApp = context.getPackageManager()
                .getLaunchIntentForPackage(context.getPackageName());
        PendingIntent contentIntent = null;
        if (openApp != null) {
            openApp.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK
                    | Intent.FLAG_ACTIVITY_CLEAR_TOP);
            contentIntent = PendingIntent.getActivity(context, OPEN_APP_REQUEST_CODE,
                    openApp, PendingIntent.FLAG_UPDATE_CURRENT
                            | PendingIntent.FLAG_IMMUTABLE);
        }

        int icon = context.getApplicationInfo().icon;
        if (icon == 0) {
            icon = android.R.drawable.ic_dialog_info;
        }
        Notification.Builder builder = new Notification.Builder(context, CHANNEL_ID)
                .setSmallIcon(icon)
                .setContentTitle(title != null ? title : "Moodboost")
                .setContentText(body != null ? body : "")
                .setCategory(Notification.CATEGORY_REMINDER)
                .setAutoCancel(true);
        // Default visibility (VISIBILITY_PRIVATE) is kept on purpose:
        // on a secure lock screen only the app name shows, not even
        // the generic reminder text.
        if (contentIntent != null) {
            builder.setContentIntent(contentIntent);
        }
        notifications.notify(NOTIFICATION_ID, builder.build());
    }

    private static PendingIntent alarmPendingIntent(Context context, int hour,
                                                    int minute, String title,
                                                    String body, String channelName) {
        Intent intent = new Intent(context, ReminderReceiver.class);
        intent.setAction(ACTION_FIRE);
        intent.putExtra(EXTRA_HOUR, hour);
        intent.putExtra(EXTRA_MINUTE, minute);
        intent.putExtra(EXTRA_TITLE, title);
        intent.putExtra(EXTRA_BODY, body);
        intent.putExtra(EXTRA_CHANNEL_NAME, channelName);
        return PendingIntent.getBroadcast(context, ALARM_REQUEST_CODE, intent,
                PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
    }

    private static long nextTriggerMillis(int hour, int minute) {
        Calendar trigger = Calendar.getInstance();
        trigger.set(Calendar.HOUR_OF_DAY, hour);
        trigger.set(Calendar.MINUTE, minute);
        trigger.set(Calendar.SECOND, 0);
        trigger.set(Calendar.MILLISECOND, 0);
        if (trigger.getTimeInMillis() <= System.currentTimeMillis()) {
            trigger.add(Calendar.DAY_OF_YEAR, 1);
        }
        return trigger.getTimeInMillis();
    }

    private static void ensureChannel(Context context, String channelName) {
        NotificationManager notifications = notificationManager(context);
        if (notifications == null) {
            return;
        }
        // Lazily created; re-creating with the same id is a no-op for
        // user-modified channel settings (importance is not reset).
        NotificationChannel channel = new NotificationChannel(CHANNEL_ID,
                channelName != null ? channelName : "Daily reminder",
                NotificationManager.IMPORTANCE_DEFAULT);
        notifications.createNotificationChannel(channel);
    }

    private static NotificationManager notificationManager(Context context) {
        return (NotificationManager)
                context.getSystemService(Context.NOTIFICATION_SERVICE);
    }
}
