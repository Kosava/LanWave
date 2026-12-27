package io.github.kosava.lanwave

import android.Manifest
import android.content.Intent
import android.os.Bundle
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.lifecycleScope
import io.github.kosava.lanwave.call.Phase
import io.github.kosava.lanwave.ui.CallScreen
import io.github.kosava.lanwave.ui.LanWaveTheme
import androidx.compose.runtime.getValue
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch

/** Ekran poziva; dolazni poziv se vidi i preko zaključanog ekrana. */
class CallActivity : ComponentActivity() {
    private val askMicrophone = registerForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
        if (granted) core.calls.accept()
        else Toast.makeText(this, "Za poziv je potreban mikrofon.", Toast.LENGTH_LONG).show()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        setContent {
            LanWaveTheme {
                val call by core.calls.state.collectAsStateWithLifecycle()
                CallScreen(call, core.nameOf(call.peer), onAccept = ::accept, onEnd = { core.calls.hangUp() },
                    onMute = core.calls::setMuted, onSpeaker = core.calls::setSpeaker)
            }
        }
        lifecycleScope.launch { core.calls.state.first { it.phase == Phase.IDLE }; finish() }
        if (savedInstanceState == null) act(intent)
    }

    override fun onNewIntent(intent: Intent) { super.onNewIntent(intent); act(intent) }

    private fun act(i: Intent) = when (i.action) {
        ANSWER -> accept()
        DECLINE -> core.calls.hangUp()
        else -> Unit
    }

    private fun accept() {
        if (core.calls.hasMicrophone()) core.calls.accept() else askMicrophone.launch(Manifest.permission.RECORD_AUDIO)
    }

    companion object { const val ANSWER = "answer"; const val DECLINE = "decline" }
}
