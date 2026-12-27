package io.github.kosava.lanwave.ui

import android.os.SystemClock
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.kosava.lanwave.R
import io.github.kosava.lanwave.call.CallState
import io.github.kosava.lanwave.call.Phase
import kotlinx.coroutines.delay

@Composable
fun CallScreen(call: CallState, name: String, onAccept: () -> Unit, onEnd: () -> Unit, onMute: (Boolean) -> Unit, onSpeaker: (Boolean) -> Unit) {
    val seconds by produceState(0L, call.phase, call.since) {
        while (call.phase == Phase.ACTIVE) { value = (SystemClock.elapsedRealtime() - call.since) / 1000; delay(500) }
    }
    val status = when (call.phase) {
        Phase.IDLE -> ""
        Phase.OUTGOING -> if (call.ringing) "Zvoni…" else "Pozivam…"
        Phase.INCOMING -> "Dolazni poziv"
        Phase.CONNECTING -> "Povezujem…"
        Phase.ACTIVE -> if (call.weak) "Veza je slaba…" else "%d:%02d".format(seconds / 60, seconds % 60)
        Phase.ENDED -> call.text
    }
    Column(
        Modifier.fillMaxSize().background(MaterialTheme.colorScheme.background).safeDrawingPadding().padding(24.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Spacer(Modifier.height(56.dp))
        if (call.peer.isNotEmpty()) Avatar(name, call.peer, null, 120.dp)
        Spacer(Modifier.height(24.dp))
        Text(name, style = MaterialTheme.typography.headlineMedium, color = MaterialTheme.colorScheme.onBackground,
            maxLines = 2, overflow = TextOverflow.Ellipsis, textAlign = TextAlign.Center)
        Spacer(Modifier.height(8.dp))
        Text(status, style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Spacer(Modifier.weight(1f))
        Row(Modifier.fillMaxWidth().padding(bottom = 32.dp), Arrangement.SpaceEvenly) {
            if (call.phase == Phase.INCOMING) {
                Round(R.drawable.ic_call_end, "Odbij", CallRed, Color.White, onEnd)
                Round(R.drawable.ic_call, "Prihvati", CallGreen, Color.White, onAccept)
            } else if (call.busy) {
                Toggle(if (call.muted) R.drawable.ic_mic_off else R.drawable.ic_mic, if (call.muted) "Isključen" else "Mikrofon", call.muted) { onMute(!call.muted) }
                Round(R.drawable.ic_call_end, "Prekini", CallRed, Color.White, onEnd)
                Toggle(R.drawable.ic_speaker, "Zvučnik", call.speaker) { onSpeaker(!call.speaker) }
            }
        }
    }
}

@Composable
private fun Toggle(icon: Int, label: String, on: Boolean, onClick: () -> Unit) = MaterialTheme.colorScheme.let {
    Round(icon, label, if (on) it.primary else it.surfaceContainerHighest, if (on) it.onPrimary else it.onSurface, onClick)
}

@Composable
private fun Round(icon: Int, label: String, color: Color, content: Color, onClick: () -> Unit) =
    Column(horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Surface(onClick, Modifier.size(72.dp), shape = CircleShape, color = color, contentColor = content) {
            Box(contentAlignment = Alignment.Center) { Symbol(icon, label, size = 32.dp) }
        }
        Text(label, style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
