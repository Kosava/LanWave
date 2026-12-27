package io.github.kosava.lanwave.ui

import android.content.ClipData
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.ClipEntry
import androidx.compose.ui.platform.LocalClipboard
import androidx.compose.ui.text.font.FontStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.kosava.lanwave.Core
import io.github.kosava.lanwave.R
import io.github.kosava.lanwave.VoicePlayer
import io.github.kosava.lanwave.data.Kind
import io.github.kosava.lanwave.data.MAIN_CHANNEL
import io.github.kosava.lanwave.data.Message
import io.github.kosava.lanwave.data.Room
import io.github.kosava.lanwave.data.SendState
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.time.Instant
import java.time.LocalDate
import java.time.ZoneId
import java.time.format.DateTimeFormatter

private val clock = DateTimeFormatter.ofPattern("HH:mm")
private val day = DateTimeFormatter.ofPattern("d.M.yyyy.")
private fun at(ms: Long) = Instant.ofEpochMilli(ms).atZone(ZoneId.systemDefault())
fun shortTime(ms: Long): String = at(ms).let { if (it.toLocalDate() == LocalDate.now()) clock.format(it) else day.format(it) }

private const val PAGE = 200
private val quickReactions = listOf("👍", "❤️", "😂", "😮", "😢", "🙏")

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun ChatScreen(core: Core, room: Room, onBack: () -> Unit, onInfo: (String) -> Unit) {
    val people by core.people.collectAsStateWithLifecycle()
    val typing by core.typing.collectAsStateWithLifecycle()
    val version by core.store.version.collectAsStateWithLifecycle()
    var limit by remember(room) { mutableStateOf(PAGE) }
    val messages by produceState(emptyList<Message>(), room, version, limit) { value = withContext(Dispatchers.IO) { core.store.recent(room, limit) } }
    var draft by rememberSaveable(room) { mutableStateOf("") }
    var editing by remember(room) { mutableStateOf<Message?>(null) }
    var recording by remember(room) { mutableStateOf<Recording?>(null) }
    var viewing by remember(room) { mutableStateOf<Message?>(null) }
    val record = rememberRecorder(core) { recording = it }
    val list = rememberLazyListState()
    val call = rememberCaller(core)
    val person = if (room.isPrivate) people[room.target] else null

    DisposableEffect(room) { core.setVisibleRoom(room); onDispose { core.setVisibleRoom(null); VoicePlayer.stop() } }
    viewing?.let { ImageViewer(core, it) { viewing = null } }
    val newest = messages.lastOrNull()?.id
    LaunchedEffect(newest) { if (list.firstVisibleItemIndex <= 2 || messages.lastOrNull()?.mine == true) list.animateScrollToItem(0) }

    val writing = typing.keys.filter { it.startsWith(room.key + "|") }.map { core.nameOf(it.substringAfterLast('|')) }
    val subtitle = when {
        writing.isNotEmpty() -> writing.joinToString() + " piše…"
        room.isPrivate -> if (person?.online == true) "Na mreži" else "Nije na mreži"
        else -> people.values.count { it.online && !it.blocked }.let { if (it == 0) "Nema nikog na mreži" else "Na mreži: $it" }
    }
    Scaffold(
        topBar = {
            TopAppBar({
                Column(if (room.isPrivate) Modifier.fillMaxWidth().clickable { onInfo(room.target) } else Modifier) {
                    Text(if (room.isPrivate) core.nameOf(room.target) + (if (person?.verified == true) "  ✓" else "")
                         else if (room.target == MAIN_CHANNEL) "Glavni kanal" else room.target, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    Text(subtitle, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
            }, navigationIcon = { SymbolButton(R.drawable.ic_back, "Nazad", onClick = onBack) }, actions = {
                if (person != null) SymbolButton(R.drawable.ic_call, "Pozovi", person.online && person.canCall && !person.blocked) { call(person.id) }
            })
        },
    ) { inner ->
        Column(Modifier.fillMaxSize().padding(inner).consumeWindowInsets(inner).imePadding()) {
            LazyColumn(Modifier.weight(1f).fillMaxWidth(), list, reverseLayout = true, verticalArrangement = Arrangement.spacedBy(3.dp, Alignment.Bottom),
                contentPadding = androidx.compose.foundation.layout.PaddingValues(12.dp, 8.dp)) {
                items(messages.asReversed(), { it.id }) { m ->
                    val previous = messages.getOrNull(messages.indexOf(m) - 1)
                    Column(Modifier.fillMaxWidth()) {
                        if (previous == null || at(previous.time).toLocalDate() != at(m.time).toLocalDate()) Notice(day.format(at(m.time)))
                        if (m.system) Notice(m.text)
                        else Bubble(core, m, showAuthor = !room.isPrivate && !m.mine && previous?.sender != m.sender,
                            onReact = { core.react(m, it) }, onEdit = { editing = m; draft = m.text }, onDelete = { core.deleteText(m) }, onView = { viewing = m })
                    }
                }
                if (messages.size >= limit) item { Box(Modifier.fillMaxWidth(), Alignment.Center) { TextButton({ limit += PAGE }) { Text("Prikaži starije") } } }
            }
            editing?.let {
                Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp), Arrangement.SpaceBetween, Alignment.CenterVertically) {
                    Text("Menjaš poruku", color = MaterialTheme.colorScheme.primary)
                    TextButton({ editing = null; draft = "" }) { Text("Otkaži") }
                }
            }
            var lastTyping by remember { mutableLongStateOf(0L) }
            val active = recording
            if (active != null) RecordingBar(core, room, active) { recording = null }
            else Row(Modifier.fillMaxWidth().padding(8.dp), verticalAlignment = Alignment.Bottom) {
                val media = editing == null && (person == null || (!person.blocked && (person.canFiles || !person.online)))
                AttachButton(core, room, media)
                OutlinedTextField(draft, {
                    draft = it
                    val now = System.currentTimeMillis()
                    if (it.isNotBlank() && now - lastTyping > 2500) { lastTyping = now; core.typing(room) }
                }, Modifier.weight(1f), placeholder = { Text("Poruka") }, maxLines = 5, shape = RoundedCornerShape(24.dp))
                if (draft.isBlank() && editing == null) SymbolButton(R.drawable.ic_mic, "Snimi glasovnu poruku", media, record)
                else SymbolButton(R.drawable.ic_send, "Pošalji", draft.isNotBlank()) {
                    editing?.let { core.editText(it, draft) } ?: core.sendText(room, draft)
                    editing = null
                    draft = ""
                }
            }
        }
    }
}

@Composable
private fun Notice(text: String) = Text(text, Modifier.fillMaxWidth().padding(24.dp, 8.dp), textAlign = TextAlign.Center,
    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun Bubble(core: Core, m: Message, showAuthor: Boolean, onReact: (String) -> Unit, onEdit: () -> Unit, onDelete: () -> Unit, onView: () -> Unit) {
    val me = core.me.id
    var menu by remember { mutableStateOf(false) }
    val clipboard = LocalClipboard.current
    val scope = rememberCoroutineScope()
    val colors = MaterialTheme.colorScheme
    Box(Modifier.fillMaxWidth(), if (m.mine) Alignment.CenterEnd else Alignment.CenterStart) {
        Column(horizontalAlignment = if (m.mine) Alignment.End else Alignment.Start) {
            if (showAuthor) Text(m.author, Modifier.padding(start = 12.dp, top = 6.dp), style = MaterialTheme.typography.labelMedium,
                color = colors.primary, fontWeight = FontWeight.SemiBold)
            Column(
                Modifier.widthIn(max = 300.dp).clip(RoundedCornerShape(16.dp)).background(if (m.mine) colors.primaryContainer else colors.surfaceContainerHigh)
                    .combinedClickable(enabled = !m.deleted, onLongClick = { menu = true }, onClickLabel = null) { if (m.kind == Kind.IMAGE) onView() }.padding(12.dp, 7.dp),
            ) {
                val content = if (m.mine) colors.onPrimaryContainer else colors.onSurface
                if (m.kind != Kind.TEXT && !m.deleted) MediaContent(core, m, content)
                else Text(if (m.deleted) "Poruka je obrisana" else m.text, color = content, fontStyle = if (m.deleted) FontStyle.Italic else null)
                Text(listOfNotNull(if (m.edited) "izmenjeno" else null, clock.format(at(m.time)), if (m.mine && !m.deleted) mark(m) else null).joinToString("  "),
                    Modifier.align(Alignment.End), style = MaterialTheme.typography.labelSmall, color = content.copy(alpha = 0.75f))
            }
            if (m.reactions.isNotEmpty()) Row(horizontalArrangement = Arrangement.spacedBy(4.dp), modifier = Modifier.padding(top = 2.dp)) {
                for ((emoji, who) in m.reactions) Surface({ onReact(emoji) }, shape = RoundedCornerShape(12.dp),
                    color = if (me in who) colors.primaryContainer else colors.surfaceContainer) { Text("$emoji ${who.size}", Modifier.padding(8.dp, 3.dp)) }
            }
            DropdownMenu(menu, { menu = false }) {
                Row { for (e in quickReactions) TextButton({ onReact(e); menu = false }, contentPadding = androidx.compose.foundation.layout.PaddingValues(4.dp)) { Text(e, style = MaterialTheme.typography.titleLarge) } }
                if (m.kind == Kind.TEXT) DropdownMenuItem({ Text("Kopiraj") }, { scope.launch { clipboard.setClipEntry(ClipEntry(ClipData.newPlainText("poruka", m.text))) }; menu = false })
                if (m.mine) {
                    if (m.kind == Kind.TEXT) DropdownMenuItem({ Text("Izmeni") }, { onEdit(); menu = false })
                    DropdownMenuItem({ Text("Obriši za sve") }, { onDelete(); menu = false })
                }
            }
        }
    }
}

private fun mark(m: Message) = when (m.state) {
    SendState.WAITING -> "čeka"
    SendState.SENT -> "poslato"
    SendState.DELIVERED -> "✓"
    else -> "✓✓"
}
