package io.github.kosava.lanwave

import android.content.ContentValues
import android.content.Context
import android.graphics.Bitmap
import android.graphics.ImageDecoder
import android.net.Uri
import android.os.Environment
import android.provider.MediaStore
import android.provider.OpenableColumns
import android.webkit.MimeTypeMap
import io.github.kosava.lanwave.data.Kind
import io.github.kosava.lanwave.data.Message
import io.github.kosava.lanwave.data.Room
import io.github.kosava.lanwave.data.SendState
import io.github.kosava.lanwave.data.Transfer
import io.github.kosava.lanwave.net.HANDSHAKE_MS
import io.github.kosava.lanwave.net.LineReader
import io.github.kosava.lanwave.net.PROTO_FILE
import io.github.kosava.lanwave.net.Secure
import io.github.kosava.lanwave.net.secure
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.update
import org.json.JSONObject
import java.io.DataInputStream
import java.io.DataOutputStream
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.net.InetSocketAddress
import java.net.Socket
import java.util.UUID
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger

private const val MB = 1024L * 1024
const val MAX_IMAGE = 20 * MB        // iste granice za automatski prijem kao na računaru
const val MAX_VOICE = 10 * MB
private const val MAX_HEADER = 64 * 1024
private const val MAX_WAITING = 20
private const val CONNECT_SECONDS = 30L

/** Ime od nepoverljivog pošiljaoca: bez putanje i bez znakova koji smetaju drugim sistemima. */
fun safeFileName(raw: String): String = raw.replace('\\', '/').substringAfterLast('/')
    .map { if (it.code < 32 || it in "<>:\"|?*") '_' else it }.joinToString("").trim().trimEnd('.', ' ').trimStart('.').take(150).ifEmpty { "fajl" }

/** Prava vrsta slike prema sadržaju, ne prema imenu; null ako nije podržana. */
fun imageType(head: ByteArray): String? {
    fun at(i: Int, s: String) = head.size >= i + s.length && s.indices.all { head[i + it] == s[it].code.toByte() }
    return when {
        at(1, "PNG\r\n") && head[0] == 0x89.toByte() -> "png"
        head.size > 2 && head[0] == 0xFF.toByte() && head[1] == 0xD8.toByte() && head[2] == 0xFF.toByte() -> "jpg"
        at(0, "GIF8") -> "gif"
        at(0, "RIFF") && at(8, "WEBP") -> "webp"
        at(0, "BM") -> "bmp"
        else -> null
    }
}
fun isWave(head: ByteArray) = head.size >= 12 && String(head, 0, 4, Charsets.ISO_8859_1) == "RIFF" && String(head, 8, 4, Charsets.ISO_8859_1) == "WAVE"

/** Slanje i prijem fajlova. Stanje se menja samo u niti core.loop, a bajtovi idu kroz posebne niti. */
class Files(private val context: Context, private val core: Core) {
    private class Incoming(val sender: String, val room: Room, val messageId: String, val kind: Kind, val size: Long, val name: String, val durationMs: Int)
    private class Outgoing(val to: String, val message: Message, val attempt: Int)

    private val expected = java.util.concurrent.ConcurrentHashMap<String, Incoming>()   // prihvaćeno, čeka vezu
    private val offers = HashMap<String, Pair<String, Incoming>>()                       // poruka -> (prenos, ponuda) koja čeka korisnika
    private val outgoing = HashMap<String, Outgoing>()
    private val sender = Executors.newFixedThreadPool(3) { Thread(it, "file-out").apply { isDaemon = true } }
    private val receiving = AtomicInteger()
    private val media = File(context.filesDir, "media").apply { mkdirs(); listFiles { f -> f.name.endsWith(".part") }?.forEach { it.delete() } }

    private val _progress = MutableStateFlow<Map<String, Float>>(emptyMap())   // ID poruke -> 0..1
    val progress: StateFlow<Map<String, Float>> = _progress

    init { core.loop.execute { core.store.abandonTransfers() } }

    private fun newFile(ext: String) = File(media, UUID.randomUUID().toString() + if (ext.isEmpty()) "" else ".$ext")

    /** Briše samo kopije u folderu programa, nikad fajlove korisnika. */
    fun forget(paths: List<String>) = paths.filter { it.startsWith(media.path + "/") }.forEach { File(it).delete() }

    // ---------------------------------------------------------------- slanje
    /** Kopira izabrani fajl u program i šalje ga. Zove se van glavne niti; vraća poruku o grešci ili null. */
    fun import(room: Room, uri: Uri, asImage: Boolean): String? = try {
        var name = "fajl"
        context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c -> if (c.moveToFirst()) name = c.getString(0) ?: name }
        name = safeFileName(name)
        var file = newFile("")
        (context.contentResolver.openInputStream(uri) ?: throw IOException()).use { i -> file.outputStream().use { o -> i.copyTo(o) } }
        var kind = Kind.FILE
        if (asImage) {
            val type = imageType(head(file))
            if (type == null || file.length() > MAX_IMAGE) {     // npr. HEIC sa novijih telefona ili prevelika slika
                val jpeg = newFile("jpg")
                val bitmap = ImageDecoder.decodeBitmap(ImageDecoder.createSource(file)) { d, info, _ ->
                    d.allocator = ImageDecoder.ALLOCATOR_SOFTWARE
                    val largest = maxOf(info.size.width, info.size.height)
                    if (largest > 4096) d.setTargetSize(maxOf(1, info.size.width * 4096 / largest), maxOf(1, info.size.height * 4096 / largest))
                }
                jpeg.outputStream().use { bitmap.compress(Bitmap.CompressFormat.JPEG, 90, it) }
                file.delete()
                file = jpeg
                name = name.substringBeforeLast('.') + ".jpg"
            } else file = newFile(type).also { file.renameTo(it) }
            kind = Kind.IMAGE
        }
        core.sendMedia(room, kind, file.path, name, file.length())
        null
    } catch (_: Exception) {
        "Fajl ne može da se pročita."
    }

    fun newRecording(): File = newFile("wav")
    fun sendVoice(room: Room, file: File, durationMs: Int) = core.sendMedia(room, Kind.VOICE, file.path, file.name, file.length(), durationMs)

    /** Nudi poruku svim dostupnim primaocima. Nit loop. */
    fun offer(m: Message) {
        if (m.transfer == Transfer.REFUSED || !File(m.path).isFile) return
        val to = if (m.room.isPrivate) listOf(m.room.target) else core.network.online()
        for (id in to) offerTo(id, m, 1)
    }

    private fun offerTo(id: String, m: Message, attempt: Int) {
        val p = core.people.value[id] ?: return
        if (!p.online || p.blocked || !p.canFiles || outgoing.values.any { it.to == id && it.message.id == m.id }) return
        val tid = UUID.randomUUID().toString()
        val info = JSONObject().put("transfer_id", tid).put("filename", m.text).put("size", m.size).put("message_id", m.id)
            .put("channel", if (m.room.isPrivate) JSONObject.NULL else m.room.target)
        if (m.kind == Kind.IMAGE) info.put("is_image", true)
        if (m.kind == Kind.VOICE) info.put("is_voice", true).put("duration_ms", m.durationMs)
        if (!core.network.send(id, JSONObject().put("type", "file_offer").put("file_info", info))) return
        outgoing[tid] = Outgoing(id, m, attempt)
        core.store.raiseState(m.room, m.id, SendState.SENT)
    }

    fun answered(from: String, tid: String, accepted: Boolean) {
        val o = outgoing[tid]?.takeIf { it.to == from } ?: return
        val target = core.network.endpoint(from)
        if (!accepted || target == null) {
            outgoing.remove(tid)
            if (!accepted && o.message.room.isPrivate) core.store.setTransfer(o.message.room, o.message.id, Transfer.REFUSED)
            return
        }
        sender.execute {
            val ok = runCatching { push(target, from, tid, o.message) }.isSuccess
            _progress.update { it - o.message.id }
            core.loop.execute {
                outgoing.remove(tid)
                if (ok) { core.store.raiseState(o.message.room, o.message.id, SendState.DELIVERED); core.store.setTransfer(o.message.room, o.message.id, Transfer.DONE) }
                else if (o.message.kind != Kind.FILE && o.attempt < 3) core.loop.schedule({   // primalac za sliku i glas ne mora ponovo da potvrdi
                    if (core.store.find(o.message.room, o.message.id)?.deleted == false) offerTo(from, o.message, o.attempt + 1)
                }, 3L * o.attempt, TimeUnit.SECONDS)
                else if (o.message.room.isPrivate) core.store.setTransfer(o.message.room, o.message.id, Transfer.FAILED)
            }
        }
    }

    /** Osoba je otišla: ponude bez odgovora se zaboravljaju, a privatne se nude ponovo kad se vrati. */
    fun peerGone(id: String) {
        outgoing.values.removeAll { it.to == id }
        for ((tid, o) in expected) if (o.sender == id && expected.remove(tid, o) && o.kind == Kind.FILE) core.store.setTransfer(o.room, o.messageId, Transfer.FAILED)
        val gone = offers.filterValues { it.second.sender == id }
        gone.forEach { (mid, o) -> offers.remove(mid); core.store.setTransfer(o.second.room, mid, Transfer.FAILED) }
    }

    private fun push(target: Pair<String, Int>, to: String, tid: String, m: Message) = Socket().use { raw ->
        raw.connect(InetSocketAddress(target.first, target.second), HANDSHAKE_MS)
        val tls = core.me.secure(raw, true, to, PROTO_FILE).socket
        tls.soTimeout = 60_000
        val out = DataOutputStream(tls.outputStream.buffered(64 * 1024))
        val header = JSONObject().put("transfer_id", tid).put("filename", m.text).put("size", m.size).toString().toByteArray()
        out.writeInt(header.size)
        out.write(header)
        File(m.path).inputStream().use { copy(it, out, m.size, m.id) }
        out.flush()
        val reply = LineReader(tls.inputStream, 256).next() ?: throw IOException()
        if (!JSONObject(reply).optBoolean("ok")) throw IOException()   // gotovo je tek kad primalac potvrdi
    }

    private fun copy(from: InputStream, to: OutputStream, size: Long, progressId: String) {
        val buffer = ByteArray(64 * 1024)
        var done = 0L
        var shown = 0L
        while (done < size) {
            val n = from.read(buffer, 0, minOf(buffer.size.toLong(), size - done).toInt())
            if (n < 0) throw IOException("Prekinuto")
            to.write(buffer, 0, n)
            done += n
            if (done - shown > size / 50) { shown = done; _progress.update { it + (progressId to done.toFloat() / size) } }
        }
    }

    // ---------------------------------------------------------------- prijem
    private fun answer(to: String, tid: String, accept: Boolean) =
        core.network.send(to, JSONObject().put("type", if (accept) "file_accept" else "file_reject").put("transfer_id", tid))

    /** Ponuda od [from]. Slike i glas u dozvoljenoj veličini se primaju sami, a za ostalo se pita. */
    fun offered(from: String, info: JSONObject) {
        val tid = info.optString("transfer_id").takeIf { it.isNotEmpty() && it.length <= 64 } ?: return
        val size = info.optLong("size", -1)
        val kind = if (info.optBoolean("is_image")) Kind.IMAGE else if (info.optBoolean("is_voice")) Kind.VOICE else Kind.FILE
        val limit = when (kind) { Kind.IMAGE -> MAX_IMAGE; Kind.VOICE -> MAX_VOICE; else -> Long.MAX_VALUE }
        val channel = if (info.isNull("channel")) "" else info.optString("channel").take(128)
        val room = if (channel.isEmpty() || kind == Kind.FILE) Room.person(from) else Room.channel(channel)
        val mid = info.optString("message_id").take(128).ifEmpty { tid }
        if (size < 0 || size > limit || expected.containsKey(tid) || expected.size >= 200 || size > media.usableSpace - 50 * MB) { answer(from, tid, false); return }
        val o = Incoming(from, room, mid, kind, size, safeFileName(info.optString("filename")), info.optInt("duration_ms").coerceIn(0, 3_600_000))
        if (kind != Kind.FILE) {
            val known = core.store.find(room, mid)
            if (known != null) {       // već imamo: samo ponovi potvrdu
                answer(from, tid, false)
                if (known.sender == from) core.network.send(from, JSONObject().put("type", "receipt").put("message_id", mid).put("read", false)
                    .apply { if (!room.isPrivate) put("channel", room.target) })
                return
            }
            expect(tid, o)
            answer(from, tid, true)
            return
        }
        if (offers.values.count { it.second.sender == from } >= MAX_WAITING ||
            !(reoffered(o) || core.store.add(room, mid, from, core.nameOf(from), o.name, mine = false, seen = false, kind = Kind.FILE, size = size, transfer = Transfer.OFFERED))) {
            answer(from, tid, false)
            return
        }
        offers[mid] = tid to o
        core.store.find(room, mid)?.let { core.mediaArrived(it, receipt = false) }
    }

    /** Ista ponuda posle prekida veze: oživi postojeću poruku umesto da se odbije. */
    private fun reoffered(o: Incoming): Boolean {
        val old = core.store.find(o.room, o.messageId) ?: return false
        if (old.sender != o.sender || old.kind != Kind.FILE || old.deleted || old.transfer != Transfer.FAILED || old.size != o.size) return false
        core.store.setTransfer(o.room, o.messageId, Transfer.OFFERED)
        return true
    }

    /** Čeka vezu sa fajlom najviše [CONNECT_SECONDS]. */
    private fun expect(tid: String, o: Incoming) {
        expected[tid] = o
        core.loop.schedule({
            if (expected.remove(tid, o) && o.kind == Kind.FILE) core.store.setTransfer(o.room, o.messageId, Transfer.FAILED)
        }, CONNECT_SECONDS, TimeUnit.SECONDS)
    }

    /** Korisnik je odgovorio na ponudu fajla. */
    fun decide(m: Message, accept: Boolean) = core.loop.execute {
        val (tid, o) = offers.remove(m.id) ?: return@execute
        if (accept) expect(tid, o)
        val sent = answer(o.sender, tid, accept)
        core.store.setTransfer(o.room, m.id, if (!accept) Transfer.REFUSED else if (sent) Transfer.RUNNING else Transfer.FAILED)
    }

    /** Veza za jedan fajl; pošiljalac je već proveren. Radi u niti te veze. */
    fun receive(secure: Secure) {
        var accepted: Incoming? = null
        var part: File? = null
        try {
            if (receiving.incrementAndGet() > 8) throw IOException("Previše prenosa")
            val tls = secure.socket
            tls.soTimeout = HANDSHAKE_MS
            val input = DataInputStream(tls.inputStream.buffered(64 * 1024))
            val length = input.readInt()
            if (length !in 2..MAX_HEADER) throw IOException("Neispravno zaglavlje")
            val header = JSONObject(String(ByteArray(length).also(input::readFully), Charsets.UTF_8))
            val tid = header.optString("transfer_id")
            val o = expected[tid]?.takeIf { it.sender == secure.peerId } ?: throw IOException("Nije prihvaćeno")
            if (!expected.remove(tid, o)) throw IOException("Već se prenosi")
            accepted = o
            if (header.optLong("size", -1) != o.size) throw IOException("Pogrešna veličina")
            tls.soTimeout = 60_000
            val temp = File(media, UUID.randomUUID().toString() + ".part").also { part = it }
            temp.outputStream().use { copy(input, it, o.size, o.messageId) }
            val path = keep(o, temp)
            tls.outputStream.run { write("{\"ok\":true}\n".toByteArray()); flush() }
            core.loop.execute { arrived(o, path) }
        } catch (_: Exception) {   // prekid ili neispravan sadržaj: ništa se ne čuva
            accepted?.takeIf { it.kind == Kind.FILE }?.let { o -> core.loop.execute { core.store.setTransfer(o.room, o.messageId, Transfer.FAILED) } }
        } finally {
            receiving.decrementAndGet()
            accepted?.let { o -> _progress.update { it - o.messageId } }
            part?.delete()
            runCatching { secure.socket.close() }
        }
    }

    private fun head(f: File) = f.inputStream().use { i -> ByteArray(12).let { b -> b.copyOf(maxOf(0, i.read(b))) } }

    private fun keep(o: Incoming, temp: File): String {
        if (o.kind == Kind.FILE) return publish(temp, o.name, MediaStore.Downloads.EXTERNAL_CONTENT_URI, Environment.DIRECTORY_DOWNLOADS).toString()
        val ext = if (o.kind == Kind.VOICE) "wav".takeIf { isWave(head(temp)) } else imageType(head(temp))
        val file = newFile(ext ?: throw IOException("Sadržaj nije ono što je najavljeno"))
        if (!temp.renameTo(file)) throw IOException("Čuvanje nije uspelo")
        return file.path
    }

    private fun arrived(o: Incoming, path: String) {
        if (core.people.value[o.sender]?.blocked == true) { forget(listOf(path)); return }
        if (o.kind == Kind.FILE) { core.store.setTransfer(o.room, o.messageId, Transfer.DONE, path); return }
        if (core.store.add(o.room, o.messageId, o.sender, core.nameOf(o.sender), o.name, mine = false, seen = false, kind = o.kind,
                path = path, size = o.size, durationMs = o.durationMs)) core.store.find(o.room, o.messageId)?.let { core.mediaArrived(it, receipt = true) }
        else forget(listOf(path))
    }

    private fun publish(source: File, name: String, collection: Uri, folder: String): Uri {
        val resolver = context.contentResolver
        val mime = MimeTypeMap.getSingleton().getMimeTypeFromExtension(name.substringAfterLast('.', "").lowercase()) ?: "application/octet-stream"
        val uri = resolver.insert(collection, ContentValues().apply {
            put(MediaStore.MediaColumns.DISPLAY_NAME, name)
            put(MediaStore.MediaColumns.MIME_TYPE, mime)
            put(MediaStore.MediaColumns.RELATIVE_PATH, "$folder/LanWave")
            put(MediaStore.MediaColumns.IS_PENDING, 1)
        }) ?: throw IOException("Nema mesta")
        try {
            (resolver.openOutputStream(uri) ?: throw IOException()).use { out -> source.inputStream().use { it.copyTo(out) } }
            resolver.update(uri, ContentValues().apply { put(MediaStore.MediaColumns.IS_PENDING, 0) }, null, null)
            return uri
        } catch (e: Exception) {
            resolver.delete(uri, null, null)
            throw e
        }
    }

    /** Čuva primljenu sliku u galeriju telefona. Zove se van glavne niti. */
    fun saveToGallery(m: Message): Boolean = runCatching {
        val file = File(m.path)
        val name = safeFileName(m.text).substringBeforeLast('.') + "." + file.extension
        publish(file, name, MediaStore.Images.Media.EXTERNAL_CONTENT_URI, Environment.DIRECTORY_PICTURES)
    }.isSuccess
}
