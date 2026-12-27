package io.github.kosava.lanwave.ui

import android.Manifest
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Bitmap
import android.graphics.ImageDecoder
import android.net.Uri
import android.text.format.Formatter
import android.widget.Toast
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.PickVisualMediaRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.width
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import androidx.lifecycle.compose.LifecycleEventEffect
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.kosava.lanwave.Core
import io.github.kosava.lanwave.MAX_VOICE_SECONDS
import io.github.kosava.lanwave.R
import io.github.kosava.lanwave.VoicePlayer
import io.github.kosava.lanwave.VoiceRecorder
import io.github.kosava.lanwave.data.Kind
import io.github.kosava.lanwave.data.Message
import io.github.kosava.lanwave.data.Room
import io.github.kosava.lanwave.data.Transfer
import io.github.kosava.lanwave.data.SendState
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

private fun Context.say(text: String) = Toast.makeText(this, text, Toast.LENGTH_LONG).show()
fun duration(seconds: Int) = "%d:%02d".format(java.util.Locale.ROOT, seconds / 60, seconds % 60)

/** Umanjuje već pri dekodiranju, pa ni ogromna slika ne zauzima previše memorije. */
private fun decode(path: String, limit: Int): Bitmap? = runCatching {
    ImageDecoder.decodeBitmap(ImageDecoder.createSource(File(path))) { d, info, _ ->
        val largest = maxOf(info.size.width, info.size.height)
        if (largest > limit) d.setTargetSize(maxOf(1, info.size.width * limit / largest), maxOf(1, info.size.height * limit / largest))
    }
}.getOrNull()

@Composable
private fun bitmap(path: String, limit: Int) = produceState<Result<Bitmap>?>(null, path, limit) {
    value = withContext(Dispatchers.IO) { decode(path, limit)?.let { Result.success(it) } ?: Result.failure(IllegalStateException()) }
}

/** Slanje slike ili fajla. */
@Composable
fun AttachButton(core: Core, room: Room, enabled: Boolean) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var menu by remember { mutableStateOf(false) }
    fun send(uris: List<Uri>, image: Boolean) = scope.launch {
        for (uri in uris) withContext(Dispatchers.IO) { core.files.import(room, uri, image) }?.let { context.say(it) }
    }
    val images = rememberLauncherForActivityResult(ActivityResultContracts.PickMultipleVisualMedia(10)) { send(it, true) }
    val files = rememberLauncherForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { send(it, false) }
    Box {
        SymbolButton(R.drawable.ic_attach, "Priloži", enabled) { menu = true }
        DropdownMenu(menu, { menu = false }) {
            DropdownMenuItem({ Text("Slika") }, { menu = false; images.launch(PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageOnly)) })
            DropdownMenuItem({ Text("Fajl") }, { menu = false; files.launch(arrayOf("*/*")) })
        }
    }
}

class Recording(val file: File, val recorder: VoiceRecorder)

/** Vraća funkciju koja traži mikrofon i počinje snimanje. */
@Composable
fun rememberRecorder(core: Core, onStarted: (Recording) -> Unit): () -> Unit {
    val context = LocalContext.current
    fun begin() {
        if (core.calls.state.value.busy) { context.say("Poziv je u toku."); return }
        VoicePlayer.stop()
        val file = core.files.newRecording()
        val recorder = VoiceRecorder(file)
        if (recorder.start()) onStarted(Recording(file, recorder)) else context.say("Mikrofon nije dostupan.")
    }
    val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { if (it) begin() else context.say("Dozvoli mikrofon u podešavanjima telefona.") }
    return {
        if (context.checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED) begin()
        else ask.launch(Manifest.permission.RECORD_AUDIO)
    }
}

/** Traka dok snimanje traje. Izlazak iz razgovora ili programa odbacuje snimak. */
@Composable
fun RecordingBar(core: Core, room: Room, recording: Recording, onDone: () -> Unit) {
    var seconds by remember { mutableIntStateOf(0) }
    var finished by remember { mutableStateOf(false) }
    val context = LocalContext.current
    fun finish(send: Boolean) {
        if (finished) return
        finished = true
        if (send) {
            val ms = recording.recorder.stop()
            if (ms >= 500) core.files.sendVoice(room, recording.file, ms)
            else { recording.file.delete(); context.say("Snimak je prekratak.") }
        } else recording.recorder.cancel()
        onDone()
    }
    LaunchedEffect(recording) { while (true) { seconds = recording.recorder.seconds; delay(200) } }
    LifecycleEventEffect(Lifecycle.Event.ON_STOP) { finish(false) }
    DisposableEffect(recording) { onDispose { if (!finished) recording.recorder.cancel() } }
    Row(Modifier.fillMaxWidth().padding(8.dp), verticalAlignment = Alignment.CenterVertically) {
        SymbolButton(R.drawable.ic_close, "Odbaci snimak") { finish(false) }
        Text("Snimam  ${duration(seconds)} / ${duration(MAX_VOICE_SECONDS)}", Modifier.weight(1f).padding(horizontal = 12.dp), color = MaterialTheme.colorScheme.error)
        SymbolButton(R.drawable.ic_send, "Pošalji snimak") { finish(true) }
    }
}

/** Sadržaj poruke koja nije tekst. */
@Composable
fun MediaContent(core: Core, m: Message, content: Color) {
    val progress by core.files.progress.collectAsStateWithLifecycle()
    when (m.kind) {
        Kind.IMAGE -> {
            val shown by bitmap(m.path, 900)
            val image = shown?.getOrNull()
            if (image != null) Image(image.asImageBitmap(), "Slika ${m.text}", Modifier.heightIn(max = 320.dp).padding(vertical = 4.dp), contentScale = ContentScale.Fit)
            else Text(if (shown == null) "Učitavam sliku…" else "Slika ne može da se prikaže.", color = content)
        }
        Kind.VOICE -> {
            val playing by VoicePlayer.playing.collectAsStateWithLifecycle()
            Row(verticalAlignment = Alignment.CenterVertically) {
                SymbolButton(if (playing == m.id) R.drawable.ic_stop else R.drawable.ic_play, if (playing == m.id) "Zaustavi" else "Pusti") { VoicePlayer.toggle(m.id, m.path) }
                Text("Glasovna poruka  ${duration((m.durationMs + 500) / 1000)}", color = content)
            }
        }
        else -> FileContent(core, m, content)
    }
    if (m.mine && m.kind != Kind.FILE && m.transfer == Transfer.FAILED && m.state < SendState.DELIVERED)
        Text("nije preneto", style = MaterialTheme.typography.bodySmall, color = content)
    progress[m.id]?.let { LinearProgressIndicator({ it }, Modifier.width(220.dp).padding(vertical = 6.dp)) }
}

@Composable
private fun FileContent(core: Core, m: Message, content: Color) {
    val context = LocalContext.current
    Row(verticalAlignment = Alignment.CenterVertically) {
        Icon(painterResource(R.drawable.ic_file), null, tint = content)
        Column(Modifier.padding(start = 8.dp)) {
            Text(m.text, color = content)
            val status = when {
                m.mine && m.state >= SendState.DELIVERED -> null
                m.transfer == Transfer.REFUSED -> if (m.mine) "odbijeno" else "odbio/la si"
                m.transfer == Transfer.FAILED -> "nije preneto"
                m.transfer == Transfer.RUNNING -> "preuzimam…"
                !m.mine && m.transfer == Transfer.DONE -> "u folderu Download/LanWave"
                else -> null
            }
            Text(listOfNotNull(Formatter.formatShortFileSize(context, m.size), status).joinToString("  •  "), style = MaterialTheme.typography.bodySmall, color = content)
        }
    }
    if (!m.mine && m.transfer == Transfer.OFFERED) Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        TextButton({ core.files.decide(m, true) }) { Text("Preuzmi") }
        TextButton({ core.files.decide(m, false) }) { Text("Odbij") }
    }
    if (!m.mine && m.transfer == Transfer.DONE) TextButton({ context.openFile(m.path) }) { Text("Otvori") }
}

private fun Context.openFile(path: String) {
    val uri = Uri.parse(path)
    runCatching {
        startActivity(Intent(Intent.ACTION_VIEW).setDataAndType(uri, contentResolver.getType(uri)).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION))
    }.onFailure { say("Nema programa za ovaj fajl, ili je fajl obrisan.") }
}

/** Slika preko celog ekrana. */
@Composable
fun ImageViewer(core: Core, m: Message, onClose: () -> Unit) = Dialog(onClose, DialogProperties(usePlatformDefaultWidth = false)) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val shown by bitmap(m.path, 2400)
    Column(Modifier.fillMaxSize().background(Color.Black).safeDrawingPadding()) {
        Row(Modifier.fillMaxWidth(), Arrangement.SpaceBetween) {
            TextButton(onClose) { Text("Zatvori", color = Color.White) }
            TextButton({ scope.launch { context.say(if (withContext(Dispatchers.IO) { core.files.saveToGallery(m) }) "Sačuvano u galeriju" else "Slika nije sačuvana.") } }) {
                Text("Sačuvaj u galeriju", color = Color.White)
            }
        }
        Box(Modifier.weight(1f).fillMaxWidth(), Alignment.Center) {
            shown?.getOrNull()?.let { Image(it.asImageBitmap(), "Slika ${m.text}", Modifier.fillMaxSize(), contentScale = ContentScale.Fit) }
        }
    }
}
