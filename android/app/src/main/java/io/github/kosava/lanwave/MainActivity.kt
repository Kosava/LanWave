package io.github.kosava.lanwave

import android.Manifest
import android.content.Intent
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import io.github.kosava.lanwave.call.Phase
import io.github.kosava.lanwave.data.Room
import io.github.kosava.lanwave.ui.LanWaveTheme
import io.github.kosava.lanwave.ui.MainScreen
import io.github.kosava.lanwave.ui.Welcome
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.launch

class MainActivity : ComponentActivity() {
    private var requested by mutableStateOf<Room?>(null)
    private val askNotifications = registerForActivityResult(ActivityResultContracts.RequestPermission()) {}

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        if (savedInstanceState == null) readIntent(intent)
        setContent {
            LanWaveTheme {
                val nickname by core.settings.nickname.collectAsStateWithLifecycle()
                if (nickname.isEmpty()) Welcome { core.rename(it); begin() }
                else MainScreen(core, requested) { requested = null }
            }
        }
        if (core.settings.nickname.value.isNotEmpty()) begin()
        lifecycleScope.launch {   // dok je program otvoren, poziv odmah dobija svoj ekran
            repeatOnLifecycle(Lifecycle.State.RESUMED) {
                core.calls.state.map { it.phase }.distinctUntilChanged().collect {
                    if (it == Phase.INCOMING || it == Phase.OUTGOING) startActivity(Intent(this@MainActivity, CallActivity::class.java))
                }
            }
        }
    }

    private fun begin() {
        LanService.start(this)
        if (Build.VERSION.SDK_INT >= 33) askNotifications.launch(Manifest.permission.POST_NOTIFICATIONS)
    }

    override fun onNewIntent(intent: Intent) { super.onNewIntent(intent); readIntent(intent) }
    private fun readIntent(i: Intent) { i.getStringExtra(ROOM)?.let { requested = Room(it) } }
    override fun onStart() { super.onStart(); core.setForeground(true) }
    override fun onStop() { core.setForeground(false); super.onStop() }

    companion object { const val ROOM = "room" }
}
