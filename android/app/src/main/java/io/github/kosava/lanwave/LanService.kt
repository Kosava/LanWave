package io.github.kosava.lanwave

import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.net.NetworkRequest
import android.net.wifi.WifiManager
import android.os.IBinder
import android.os.PowerManager
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
import io.github.kosava.lanwave.call.Phase
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.launch

/** Drži veze otvorene i kad je program u pozadini. */
class LanService : Service() {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)
    private lateinit var multicast: WifiManager.MulticastLock
    private lateinit var awake: PowerManager.WakeLock
    private val onWifi = object : ConnectivityManager.NetworkCallback() {
        override fun onAvailable(network: Network) { awake.acquire(); core.network.refresh() }
        override fun onLost(network: Network) { awake.release(); core.network.refresh() }
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onCreate() {
        super.onCreate()
        val wifi = applicationContext.getSystemService(WifiManager::class.java)
        multicast = wifi.createMulticastLock("lanwave").apply { setReferenceCounted(false); acquire() }   // bez ovoga telefon ne čuje broadcast
        awake = getSystemService(PowerManager::class.java).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "lanwave:net").apply { setReferenceCounted(false) }
        getSystemService(ConnectivityManager::class.java).registerNetworkCallback(
            NetworkRequest.Builder().addTransportType(NetworkCapabilities.TRANSPORT_WIFI)
                .removeCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET).build(), onWifi)   // mreža bez interneta je u redu
        val inCall = core.calls.state.map { it.phase == Phase.OUTGOING || it.phase == Phase.CONNECTING || it.phase == Phase.ACTIVE }
        val online = core.people.map { all -> all.values.count { it.online } }
        scope.launch { combine(online, inCall, ::Pair).distinctUntilChanged().collect { (n, call) -> show(n, call) } }
        core.network.start()
    }

    private fun show(online: Int, call: Boolean) {
        val basic = ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE
        val type = if (call && android.os.Build.VERSION.SDK_INT >= 30) basic or ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE else basic
        val note = core.notifier.service(online)
        runCatching { ServiceCompat.startForeground(this, Notifier.SERVICE_ID, note, type) }
            .onFailure { runCatching { ServiceCompat.startForeground(this, Notifier.SERVICE_ID, note, basic) } }
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        show(core.people.value.values.count { it.online }, false)
        return START_STICKY
    }

    override fun onDestroy() {
        scope.cancel()
        getSystemService(ConnectivityManager::class.java).unregisterNetworkCallback(onWifi)
        awake.release()
        multicast.release()
        super.onDestroy()
    }

    companion object {
        fun start(context: Context) = ContextCompat.startForegroundService(context, Intent(context, LanService::class.java))
    }
}
