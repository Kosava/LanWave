package io.github.kosava.lanwave

import android.app.Application
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent

class App : Application() {
    val core: Core by lazy { Core(this) }
}

val Context.core: Core get() = (applicationContext as App).core

/** Posle ponovnog pokretanja telefona nastavlja da prima poruke. */
class BootReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        if (intent.action == Intent.ACTION_BOOT_COMPLETED && context.core.settings.nickname.value.isNotEmpty()) LanService.start(context)
    }
}
