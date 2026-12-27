package io.github.kosava.lanwave

import android.Manifest
import android.annotation.SuppressLint
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.media.AudioAttributes
import android.media.RingtoneManager
import android.os.Build
import androidx.core.app.NotificationCompat
import androidx.core.app.NotificationManagerCompat
import androidx.core.app.Person
import io.github.kosava.lanwave.data.Room

@SuppressLint("MissingPermission")   // proverava se u post()
class Notifier(private val context: Context, private val core: Core) {
    private val manager = NotificationManagerCompat.from(context)

    init {
        val system = context.getSystemService(NotificationManager::class.java)
        system.createNotificationChannel(NotificationChannel("service", "Veza u pozadini", NotificationManager.IMPORTANCE_MIN))
        system.createNotificationChannel(NotificationChannel("messages", "Poruke", NotificationManager.IMPORTANCE_HIGH))
        system.createNotificationChannel(NotificationChannel("missed", "Propušteni pozivi", NotificationManager.IMPORTANCE_DEFAULT))
        system.createNotificationChannel(NotificationChannel("calls", "Dolazni pozivi", NotificationManager.IMPORTANCE_HIGH).apply {
            setSound(RingtoneManager.getDefaultUri(RingtoneManager.TYPE_RINGTONE),
                AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_NOTIFICATION_RINGTONE).build())
            enableVibration(true)
            vibrationPattern = longArrayOf(0, 800, 800)
            lockscreenVisibility = Notification.VISIBILITY_PUBLIC
        })
    }

    private fun post(tag: String?, id: Int, n: Notification) {
        if (Build.VERSION.SDK_INT < 33 || context.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) == PackageManager.PERMISSION_GRANTED)
            manager.notify(tag, id, n)
    }
    private fun open(target: Class<*>, code: Int, fill: Intent.() -> Unit = {}): PendingIntent = PendingIntent.getActivity(
        context, code, Intent(context, target).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK).apply(fill),
        PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE)
    private fun builder(channel: String) = NotificationCompat.Builder(context, channel).setSmallIcon(R.drawable.ic_stat).setColor(0xFF2F6FED.toInt())
    private fun roomIntent(room: Room) = open(MainActivity::class.java, room.key.hashCode()) { putExtra(MainActivity.ROOM, room.key) }

    fun service(online: Int): Notification = builder("service").setOngoing(true).setShowWhen(false)
        .setContentTitle("LanWave je povezan na mrežu").setContentText(if (online == 0) "Nema drugih uređaja" else "Dostupno uređaja: $online")
        .setContentIntent(open(MainActivity::class.java, 0)).build()

    fun message(room: Room, sender: String, text: String) {
        val name = core.nameOf(sender)
        post(room.key, MESSAGE_ID, builder("messages").setAutoCancel(true).setCategory(NotificationCompat.CATEGORY_MESSAGE)
            .setContentTitle(if (room.isPrivate) name else "$name · ${room.target}").setContentText(text.take(300))
            .setStyle(NotificationCompat.BigTextStyle().bigText(text.take(1000)))
            .setVisibility(NotificationCompat.VISIBILITY_PRIVATE).setContentIntent(roomIntent(room)).build())
    }
    fun cancelMessages(room: Room) = manager.cancel(room.key, MESSAGE_ID)

    private val lastBuzz = HashMap<String, Long>()
    fun buzz(sender: String) {
        val now = System.currentTimeMillis()
        if (now - (lastBuzz[sender] ?: 0L) < 10_000) return
        lastBuzz[sender] = now
        post(sender, BUZZ_ID, builder("messages").setAutoCancel(true).setContentTitle("Buzz!")
            .setContentText("${core.nameOf(sender)} te doziva.").setContentIntent(roomIntent(Room.person(sender))).build())
    }

    fun incomingCall(peer: String) {
        val screen = open(CallActivity::class.java, 1)
        val answer = open(CallActivity::class.java, 2) { action = CallActivity.ANSWER }
        val decline = open(CallActivity::class.java, 3) { action = CallActivity.DECLINE }
        val n = builder("calls").setOngoing(true).setCategory(NotificationCompat.CATEGORY_CALL).setPriority(NotificationCompat.PRIORITY_MAX)
            .setContentTitle(core.nameOf(peer)).setContentText("Dolazni poziv").setContentIntent(screen).setFullScreenIntent(screen, true)
            .setStyle(NotificationCompat.CallStyle.forIncomingCall(Person.Builder().setName(core.nameOf(peer)).build(), decline, answer)).build()
        n.flags = n.flags or Notification.FLAG_INSISTENT   // zvoni dok se ne javi ili ne odbije
        post(null, CALL_ID, n)
    }
    fun cancelCall() = manager.cancel(CALL_ID)
    fun missedCall(peer: String) = post(peer, MISSED_ID, builder("missed").setAutoCancel(true).setContentTitle("Propušten poziv")
        .setContentText(core.nameOf(peer)).setContentIntent(roomIntent(Room.person(peer))).build())

    companion object {
        const val SERVICE_ID = 1
        private const val MESSAGE_ID = 2
        private const val CALL_ID = 3
        private const val MISSED_ID = 4
        private const val BUZZ_ID = 5
    }
}
