package io.github.kosava.lanwave.ui

import android.annotation.SuppressLint
import android.Manifest
import android.content.Intent
import android.os.PowerManager
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Badge
import androidx.compose.material3.Button
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.net.toUri
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.kosava.lanwave.Core
import io.github.kosava.lanwave.R
import io.github.kosava.lanwave.cleanNickname
import io.github.kosava.lanwave.data.MAIN_CHANNEL
import io.github.kosava.lanwave.data.Person
import io.github.kosava.lanwave.data.Room
import io.github.kosava.lanwave.data.RoomInfo
import io.github.kosava.lanwave.net.localAddresses
import io.github.kosava.lanwave.net.verificationCode
import io.github.kosava.lanwave.parseAddress
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

@Composable
fun Welcome(onDone: (String) -> Unit) = Surface(Modifier.fillMaxSize()) {
    var name by rememberSaveable { mutableStateOf("") }
    Column(Modifier.safeDrawingPadding().padding(24.dp).verticalScroll(rememberScrollState()), Arrangement.spacedBy(16.dp)) {
        Spacer(Modifier.height(32.dp))
        Text("LanWave", style = MaterialTheme.typography.displaySmall, fontWeight = FontWeight.SemiBold)
        Text("Poruke i pozivi na tvojoj Wi-Fi mreži, bez naloga i bez interneta.", style = MaterialTheme.typography.bodyLarge)
        OutlinedTextField(name, { name = it.take(64) }, Modifier.fillMaxWidth(), label = { Text("Tvoj nadimak") }, singleLine = true,
            keyboardOptions = KeyboardOptions(imeAction = ImeAction.Done), keyboardActions = KeyboardActions { if (cleanNickname(name).isNotEmpty()) onDone(name) })
        Button({ onDone(name) }, enabled = cleanNickname(name).isNotEmpty()) { Text("Počni") }
        Text("Nadimak vide svi na mreži koji imaju LanWave. Da poruke i pozivi stižu i kad je ekran ugašen, program ostaje povezan u pozadini.",
            style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

/** Jedini ekran sa sopstvenom navigacijom: lista, razgovor, osoba ili podešavanja. */
@Composable
fun MainScreen(core: Core, requested: Room?, onOpened: () -> Unit) {
    var path by rememberSaveable { mutableStateOf("") }   // "", "settings", "info:<id>", ključ sobe
    LaunchedEffect(requested) { if (requested != null) { path = requested.key; onOpened() } }
    BackHandler(path.isNotEmpty()) { path = if (path.startsWith("info:")) Room.person(path.substring(5)).key else "" }
    when {
        path.isEmpty() -> Home(core, { path = it.key }, { path = "settings" })
        path == "settings" -> SettingsScreen(core) { path = "" }
        path.startsWith("info:") -> path.substring(5).let { id -> PersonScreen(core, id) { path = Room.person(id).key } }
        else -> ChatScreen(core, Room(path), onBack = { path = "" }, onInfo = { path = "info:$it" })
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun Home(core: Core, open: (Room) -> Unit, settings: () -> Unit) {
    val people by core.people.collectAsStateWithLifecycle()
    val version by core.store.version.collectAsStateWithLifecycle()
    val rooms by produceState(emptyList<RoomInfo>(), version) { value = withContext(Dispatchers.IO) { core.store.rooms() } }
    var adding by rememberSaveable { mutableStateOf(false) }
    val byRoom = rooms.associateBy { it.room }
    val channels = (listOf(Room.main) + rooms.map { it.room }.filter { !it.isPrivate }).distinct()
    val shown = people.values.filter { !it.blocked && (it.online || Room.person(it.id) in byRoom) }
        .sortedWith(compareByDescending<Person> { byRoom[Room.person(it.id)]?.last?.time ?: 0L }.thenByDescending { it.online }.thenBy { it.nickname.lowercase() })
    Scaffold(topBar = {
        TopAppBar({ Text("LanWave") }, actions = {
            SymbolButton(R.drawable.ic_add, "Dodaj adresu") { adding = true }
            SymbolButton(R.drawable.ic_settings, "Podešavanja", onClick = settings)
        })
    }) { inner ->
        LazyColumn(Modifier.fillMaxSize().padding(inner)) {
            items(channels, { it.key }) { room ->
                RoomRow(if (room.target == MAIN_CHANNEL) "Glavni kanal" else room.target, "#", null, byRoom[room], "Svi na mreži") { open(room) }
            }
            item { HorizontalDivider(Modifier.padding(vertical = 4.dp), color = MaterialTheme.colorScheme.outlineVariant) }
            items(shown, { it.id }) { p ->
                val room = Room.person(p.id)
                RoomRow(p.nickname + if (p.verified) "  ✓" else "", p.id, p.online, byRoom[room], if (p.phone) "Telefon" else "Računar") { open(room) }
            }
            if (people.values.none { it.online }) item {
                Text("Još nema nikog na mreži. Pokreni LanWave na drugom uređaju na istoj Wi-Fi mreži. Ako se ne pojavi, dodaj njegovu IP adresu sa +.",
                    Modifier.padding(20.dp), color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
    }
    if (adding) AddAddress(core) { adding = false }
}

@Composable
private fun RoomRow(title: String, id: String, online: Boolean?, info: RoomInfo?, hint: String, onClick: () -> Unit) =
    Row(Modifier.fillMaxWidth().clickable(onClick = onClick).padding(16.dp, 10.dp), Arrangement.spacedBy(14.dp), Alignment.CenterVertically) {
        Avatar(if (id == "#") "#" else title, id, online)
        Column(Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
            val last = info?.last
            val line = when {
                last == null -> hint
                last.deleted -> "Poruka je obrisana"
                last.mine -> "Ti: ${last.summary}"
                last.room.isPrivate || last.system -> last.summary
                else -> "${last.author}: ${last.summary}"
            }
            Text(line.replace('\n', ' '), style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        if (info != null) Column(horizontalAlignment = Alignment.End, verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Text(shortTime(info.last.time), style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            if (info.unread > 0) Badge(containerColor = MaterialTheme.colorScheme.primary, contentColor = MaterialTheme.colorScheme.onPrimary) { Text("${info.unread}") }
        }
    }

@Composable
private fun AddAddress(core: Core, close: () -> Unit) {
    var text by rememberSaveable { mutableStateOf("") }
    AlertDialog(close, title = { Text("Dodaj uređaj") }, text = {
        Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Text("Upiši IP adresu drugog uređaja. Na računaru je u Podešavanja → Mreža.")
            OutlinedTextField(text, { text = it }, singleLine = true, label = { Text("npr. 192.168.0.15") })
        }
    }, confirmButton = {
        TextButton({ core.settings.setAddresses(core.settings.addresses.value + text.trim()); core.network.refresh(); close() },
            enabled = parseAddress(text) != null) { Text("Dodaj") }
    }, dismissButton = { TextButton(close) { Text("Otkaži") } })
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun PersonScreen(core: Core, id: String, back: () -> Unit) {
    val people by core.people.collectAsStateWithLifecycle()
    val p = people[id] ?: Person(id, core.nameOf(id))
    Scaffold(topBar = { TopAppBar({ Text(p.nickname, maxLines = 1, overflow = TextOverflow.Ellipsis) }, navigationIcon = { SymbolButton(R.drawable.ic_back, "Nazad", onClick = back) }) }) { inner ->
        Column(Modifier.padding(inner).verticalScroll(rememberScrollState()).padding(20.dp), Arrangement.spacedBy(16.dp)) {
            Text(if (p.online) "Na mreži, ${p.address}" else "Nije na mreži", color = MaterialTheme.colorScheme.onSurfaceVariant)
            Text("Provera osobe", style = MaterialTheme.typography.titleMedium)
            Text("Uporedi ovaj kod sa kodom na drugom uređaju, uživo ili telefonom. Na računaru: desni klik na korisnika → podaci o korisniku → Provera osobe.")
            SelectionContainer {
                Text(verificationCode(core.me.id, id).split(' ').chunked(4).joinToString("\n") { it.joinToString("  ") },
                    fontFamily = FontFamily.Monospace, fontSize = 20.sp, lineHeight = 30.sp)
            }
            Option("Kod je isti", "Označi osobu kao proverenu", p.verified) { core.setVerified(id, it) }
            HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
            Option("Blokiraj", "Poruke i pozivi od ove osobe se odbacuju", p.blocked) { core.setBlocked(id, it) }
        }
    }
}

@Composable
private fun Option(title: String, text: String, on: Boolean, change: (Boolean) -> Unit) =
    Row(Modifier.fillMaxWidth(), Arrangement.spacedBy(16.dp), Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.titleMedium)
            Text(text, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        Switch(on, change)
    }

@SuppressLint("BatteryLife")   // chat i pozivi moraju da rade i kad telefon miruje; program nije namenjen Play prodavnici
@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun SettingsScreen(core: Core, back: () -> Unit) {
    val context = LocalContext.current
    val nickname by core.settings.nickname.collectAsStateWithLifecycle()
    val receipts by core.settings.receipts.collectAsStateWithLifecycle()
    val addresses by core.settings.addresses.collectAsStateWithLifecycle()
    val people by core.people.collectAsStateWithLifecycle()
    var name by rememberSaveable { mutableStateOf(nickname) }
    val power = remember { context.getSystemService(PowerManager::class.java) }
    var unrestricted by remember { mutableStateOf(power.isIgnoringBatteryOptimizations(context.packageName)) }
    val battery = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) {
        unrestricted = power.isIgnoringBatteryOptimizations(context.packageName)
    }
    Scaffold(topBar = { TopAppBar({ Text("Podešavanja") }, navigationIcon = { SymbolButton(R.drawable.ic_back, "Nazad", onClick = back) }) }) { inner ->
        Column(Modifier.padding(inner).verticalScroll(rememberScrollState()).padding(20.dp), Arrangement.spacedBy(18.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                OutlinedTextField(name, { name = it.take(64) }, Modifier.weight(1f), label = { Text("Nadimak") }, singleLine = true)
                Button({ core.rename(name) }, enabled = cleanNickname(name).isNotEmpty() && cleanNickname(name) != nickname) { Text("Sačuvaj") }
            }
            Option("Potvrde čitanja", "Drugi vide kad pročitaš poruku", receipts, core.settings::setReceipts)
            Option("Rad bez ograničenja baterije", if (unrestricted) "Poruke i pozivi stižu i kad telefon miruje"
                   else "Bez ovoga poziv može da ne stigne kad je ekran dugo ugašen", unrestricted) {
                battery.launch(if (it) Intent(android.provider.Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, "package:${context.packageName}".toUri())
                               else Intent(android.provider.Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS))
            }
            Column {
                Text("Ovaj telefon", style = MaterialTheme.typography.titleMedium)
                SelectionContainer { Text(localAddresses().joinToString { it.first.hostAddress.orEmpty() }.ifEmpty { "Nije povezan na mrežu" }, color = MaterialTheme.colorScheme.onSurfaceVariant) }
            }
            if (addresses.isNotEmpty()) Column {
                Text("Ručno dodate adrese", style = MaterialTheme.typography.titleMedium)
                for (a in addresses) Row(verticalAlignment = Alignment.CenterVertically) {
                    Text(a, Modifier.weight(1f))
                    TextButton({ core.settings.setAddresses(addresses - a) }) { Text("Ukloni") }
                }
            }
            val blocked = people.values.filter { it.blocked }
            if (blocked.isNotEmpty()) Column {
                Text("Blokirani", style = MaterialTheme.typography.titleMedium)
                for (p in blocked) Row(verticalAlignment = Alignment.CenterVertically) {
                    Text(p.nickname, Modifier.weight(1f))
                    TextButton({ core.setBlocked(p.id, false) }) { Text("Odblokiraj") }
                }
            }
            Text("LanWave ${remember { context.packageManager.getPackageInfo(context.packageName, 0).versionName }}",
                style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}

/** Poziv traži mikrofon tek kad je potreban. */
@Composable
fun rememberCaller(core: Core): (String) -> Unit {
    var wanted by rememberSaveable { mutableStateOf("") }
    val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { if (it) core.calls.call(wanted) }
    return { id -> if (core.calls.hasMicrophone()) core.calls.call(id) else { wanted = id; ask.launch(Manifest.permission.RECORD_AUDIO) } }
}
