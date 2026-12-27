package io.github.kosava.lanwave

import android.content.Context
import android.content.SharedPreferences
import androidx.core.content.edit
import io.github.kosava.lanwave.call.Calls
import io.github.kosava.lanwave.data.Kind
import io.github.kosava.lanwave.data.MAIN_CHANNEL
import io.github.kosava.lanwave.data.Message
import io.github.kosava.lanwave.data.Person
import io.github.kosava.lanwave.data.Room
import io.github.kosava.lanwave.data.SendState
import io.github.kosava.lanwave.data.Store
import io.github.kosava.lanwave.net.Identity
import io.github.kosava.lanwave.net.LanNetwork
import io.github.kosava.lanwave.net.Secure
import io.github.kosava.lanwave.net.strings
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.update
import org.json.JSONObject
import java.util.UUID
import java.util.concurrent.Executors
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.TimeUnit

/** Podešavanja koja korisnik vidi. */
class Settings(context: Context) {
    private val prefs: SharedPreferences = context.getSharedPreferences("settings", Context.MODE_PRIVATE)
    private val _nickname = MutableStateFlow(prefs.getString("nickname", "").orEmpty())
    val nickname: StateFlow<String> = _nickname
    private val _addresses = MutableStateFlow(prefs.getString("addresses", "").orEmpty().lines().filter { it.isNotBlank() })
    val addresses: StateFlow<List<String>> = _addresses
    private val _receipts = MutableStateFlow(prefs.getBoolean("receipts", true))
    val receipts: StateFlow<Boolean> = _receipts

    fun setNickname(n: String) { _nickname.value = cleanNickname(n); prefs.edit { putString("nickname", _nickname.value) } }
    fun setAddresses(a: List<String>) { _addresses.value = a.distinct(); prefs.edit { putString("addresses", _addresses.value.joinToString("\n")) } }
    fun setReceipts(on: Boolean) { _receipts.value = on; prefs.edit { putBoolean("receipts", on) } }
}

fun cleanNickname(n: String) = n.replace(Regex("\\s+"), " ").trim().take(64)

/** "192.168.0.15" ili "192.168.0.15:53001"; null ako nije ispravno. */
fun parseAddress(text: String): Pair<String, Int>? {
    val t = text.trim()
    val host = t.substringBefore(':')
    val port = if (':' in t) t.substringAfter(':').toIntOrNull() ?: return null else io.github.kosava.lanwave.net.PORT
    if (port !in 1..65535 || !Regex("[A-Za-z0-9.-]{1,253}").matches(host)) return null
    return host to port
}

/** Srce programa: povezuje mrežu, bazu, pozive i obaveštenja. Živi koliko i proces. */
class Core(private val context: Context) : LanNetwork.Events {
    val loop: ScheduledExecutorService = Executors.newSingleThreadScheduledExecutor { Thread(it, "lanwave").apply { isDaemon = true } }
    val settings = Settings(context)
    val store = Store(context)
    val me = Identity.load()
    val network = LanNetwork(me, loop, this)
    val notifier = Notifier(context, this)
    val calls = Calls(context, this)
    val files = Files(context, this)

    private val _people = MutableStateFlow(store.people().associateBy { it.id })
    val people: StateFlow<Map<String, Person>> = _people
    private val _typing = MutableStateFlow<Map<String, Long>>(emptyMap())   // "soba|osoba" -> do kada važi
    val typing: StateFlow<Map<String, Long>> = _typing

    @Volatile private var visibleRoom: Room? = null
    @Volatile private var foreground = false

    private class Flight(val room: Room, val to: String, val json: JSONObject, var at: Long, var attempts: Int = 1)
    private val flights = LinkedHashMap<Pair<String, String>, Flight>()   // (poruka, primalac) bez potvrde prijema

    init {
        loop.scheduleWithFixedDelay({ runCatching { retry() } }, 5, 5, TimeUnit.SECONDS)
    }

    fun nameOf(id: String) = _people.value[id]?.nickname ?: id.take(8)
    private fun message(type: String, room: Room? = null) = JSONObject().put("type", type).apply {
        if (room != null && !room.isPrivate) put("channel", room.target)
    }

    // ---------------------------------------------------------------- iz interfejsa
    fun setForeground(on: Boolean) {
        if (foreground == on) return
        foreground = on
        loop.execute { runCatching { network.announce(); if (on) { network.refresh(); visibleRoom?.let(::seen) } } }
    }
    fun setVisibleRoom(room: Room?) {
        visibleRoom = room
        if (room != null) { notifier.cancelMessages(room); loop.execute { runCatching { seen(room) } } }
    }
    fun rename(nickname: String) { settings.setNickname(nickname); loop.execute { runCatching { network.announce() } } }

    fun sendText(room: Room, text: String) = loop.execute {
        val clean = text.trim()
        if (clean.isEmpty() || clean.length > io.github.kosava.lanwave.data.MAX_TEXT) return@execute
        val id = UUID.randomUUID().toString().replace("-", "")
        store.add(room, id, me.id, settings.nickname.value, clean, mine = true, seen = true)
        store.find(room, id)?.let(::dispatch)
    }

    /** Fajl je već u folderu programa; vidi Files.import. */
    fun sendMedia(room: Room, kind: Kind, path: String, name: String, size: Long, durationMs: Int = 0) = loop.execute {
        val id = UUID.randomUUID().toString().replace("-", "")
        store.add(room, id, me.id, settings.nickname.value, name, mine = true, seen = true, kind = kind, path = path, size = size, durationMs = durationMs)
        store.find(room, id)?.let(::dispatch)
    }

    private fun dispatch(m: Message) {
        if (m.kind != Kind.TEXT) { files.offer(m); return }
        val (room, id, text) = Triple(m.room, m.id, m.text)
        val json = message(if (room.isPrivate) "private" else "chat", room).put("text", text).put("message_id", id)
        val to = if (room.isPrivate) listOf(room.target) else network.online().filter { _people.value[it]?.blocked != true }
        var sent = false
        for (peer in to) {
            if (!network.send(peer, json)) continue
            sent = true
            flights[id to peer] = Flight(room, peer, json, System.nanoTime())
        }
        if (sent) store.raiseState(room, id, SendState.SENT)
    }

    private fun retry() {
        val now = System.nanoTime()
        val each = flights.entries.iterator()
        while (each.hasNext()) {
            val f = each.next().value
            if (now - f.at < 10_000_000_000L) continue
            if (f.attempts >= 5 || !network.isOnline(f.to)) { each.remove(); continue }   // privatne se nastavljaju pri povezivanju
            f.attempts++
            f.at = now
            network.send(f.to, f.json)
        }
        val time = System.currentTimeMillis()
        if (_typing.value.any { it.value < time }) _typing.update { t -> t.filterValues { it >= time } }
    }

    fun editText(m: Message, text: String) = loop.execute {
        val clean = text.trim()
        if (clean.isEmpty() || !m.mine) return@execute
        store.edit(m.room, m.id, me.id, clean)
        flights.values.filter { it.json.optString("message_id") == m.id }.forEach { it.json.put("text", clean) }
        toRoom(m.room, message("edit", m.room).put("message_id", m.id).put("text", clean))
    }
    fun deleteText(m: Message) = loop.execute {
        if (!m.mine) return@execute
        store.delete(m.room, m.id, me.id)
        files.forget(listOf(m.path))
        flights.keys.removeAll { it.first == m.id }
        toRoom(m.room, message("delete", m.room).put("message_id", m.id))
    }
    fun react(m: Message, emoji: String) = loop.execute {
        store.react(m.room, m.id, me.id, emoji)
        toRoom(m.room, message("reaction", m.room).put("message_id", m.id).put("emoji", emoji))
    }
    fun typing(room: Room) = loop.execute { toRoom(room, message("typing", room)) }
    fun clear(room: Room) = loop.execute { files.forget(store.paths(room)); store.clear(room) }
    fun setVerified(id: String, on: Boolean) = loop.execute { update(id) { it.copy(verified = on) } }
    fun setBlocked(id: String, on: Boolean) = loop.execute { update(id) { it.copy(blocked = on) } }

    private fun toRoom(room: Room, json: JSONObject) {
        if (room.isPrivate) network.send(room.target, json) else network.sendAll(json)
    }

    fun sendCall(to: String, json: JSONObject) = loop.execute { network.send(to, json) }

    // ---------------------------------------------------------------- iz mreže (nit loop)
    override fun hello(): JSONObject = JSONObject().put("nickname", settings.nickname.value).put("status", "online")
        .put("focus_active", foreground).put("device", "phone").put("caps", org.json.JSONArray(listOf("voice", "files", "calls")))

    override fun manualAddresses() = settings.addresses.value.mapNotNull(::parseAddress)

    private fun update(id: String, change: (Person) -> Person) {
        val old = _people.value[id] ?: return
        val new = change(old)
        if (new == old) return
        _people.update { it + (id to new) }
        store.save(new)
    }

    override fun peerUp(id: String, hello: JSONObject) {
        val nickname = cleanNickname(hello.optString("nickname")).ifEmpty { id.take(8) }
        val old = _people.value[id]
        val twin = _people.value.values.any { it.id != id && it.nickname.equals(nickname, ignoreCase = true) }
        if (twin && old?.nickname != nickname) systemNote(Room.main,
            "Nadimak „$nickname” već koristi drugi uređaj. Pre poverljivog razgovora uporedi kod u podacima o osobi.")
        val person = (old ?: Person(id, nickname)).copy(nickname = nickname, phone = hello.optString("device") == "phone",
            canCall = "calls" in hello.strings("caps"), canFiles = "files" in hello.strings("caps"), online = true, address = network.addressOf(id))
        _people.update { it + (id to person) }
        store.save(person)
        if (old?.online != true) store.undelivered(id).forEach(::dispatch)
    }

    override fun peerDown(id: String) {
        _people.update { all -> all[id]?.let { all + (id to it.copy(online = false)) } ?: all }
        flights.keys.removeAll { it.second == id }
        files.peerGone(id)
    }

    override fun peerMessage(id: String, message: JSONObject) {
        if (_people.value[id]?.blocked == true) return
        val type = message.optString("type")
        if (type.startsWith("call_")) { calls.onMessage(id, message); return }
        val channel = message.optString("channel")
        val room = if (type == "chat") Room.channel(channel.ifEmpty { MAIN_CHANNEL }.take(128))
                   else if (channel.isNotEmpty()) Room.channel(channel.take(128)) else Room.person(id)
        val mid = message.optString("message_id").take(128)
        when (type) {
            "chat", "private" -> received(room, id, mid, message.optString("text"))
            "receipt" -> if (mid.isNotEmpty()) {
                flights.remove(mid to id)
                store.raiseState(room, mid, if (message.optBoolean("read")) SendState.READ else SendState.DELIVERED)
            }
            "edit" -> message.optString("text").takeIf { it.isNotBlank() }?.let { store.edit(room, mid, id, it) }
            "delete" -> { store.find(room, mid)?.takeIf { it.sender == id }?.let { files.forget(listOf(it.path)) }; store.delete(room, mid, id) }
            "reaction" -> message.optString("emoji").takeIf { it.isNotEmpty() && it.length <= 16 }?.let { store.react(room, mid, id, it) }
            "typing" -> _typing.update { it + ("${room.key}|$id" to System.currentTimeMillis() + 4000) }
            "buzz" -> notifier.buzz(id)
            "file_offer" -> message.optJSONObject("file_info")?.let { files.offered(id, it) }
            "file_accept", "file_reject" -> files.answered(id, message.optString("transfer_id"), type == "file_accept")
        }
    }

    override fun fileStream(secure: Secure) = files.receive(secure)

    /** Slika, glas ili ponuda fajla je stigla: isto što i tekst, samo sa sadržajem. */
    fun mediaArrived(m: Message, receipt: Boolean) {
        if (receipt) receipt(m.room, m.sender, m.id, read = false)
        if (foreground && visibleRoom == m.room) seen(m.room) else notifier.message(m.room, m.sender, m.summary)
    }

    private fun received(room: Room, sender: String, mid: String, text: String) {
        if (text.isBlank()) return
        val id = mid.ifEmpty { UUID.randomUUID().toString() }
        val visible = foreground && visibleRoom == room
        val added = store.add(room, id, sender, nameOf(sender), text, mine = false, seen = false)
        if (!added && store.find(room, id)?.sender != sender) return     // tuđ ID poruke
        _typing.update { it - "${room.key}|$sender" }
        if (mid.isNotEmpty()) receipt(room, sender, mid, read = false)
        if (visible) seen(room) else if (added) notifier.message(room, sender, text)
    }

    private fun receipt(room: Room, to: String, mid: String, read: Boolean) =
        network.send(to, message("receipt", room).put("message_id", mid).put("read", read))

    private fun seen(room: Room) {
        if (!foreground) return
        val unseen = store.unseen(room)
        if (unseen.isEmpty()) return
        if (settings.receipts.value) unseen.filter { !it.system && it.kind != Kind.FILE }.forEach { receipt(room, it.sender, it.id, read = true) }
        store.markSeen(room)
    }

    fun systemNote(room: Room, text: String) = loop.execute {
        val visible = foreground && visibleRoom == room
        store.add(room, UUID.randomUUID().toString(), "", "Sistem", text, mine = false, seen = visible, system = true)
    }
}
