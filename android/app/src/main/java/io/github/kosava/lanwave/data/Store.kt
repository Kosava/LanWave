package io.github.kosava.lanwave.data

import android.content.ContentValues
import android.content.Context
import android.database.Cursor
import android.database.sqlite.SQLiteDatabase
import android.database.sqlite.SQLiteOpenHelper
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.update
import org.json.JSONArray
import org.json.JSONObject

const val MAIN_CHANNEL = "Main Channel"
const val MAX_TEXT = 100_000

/** Razgovor: kanal ili jedna osoba. */
data class Room(val key: String) {
    val isPrivate get() = key.startsWith("p:")
    val target get() = key.substring(2)
    companion object {
        fun channel(name: String) = Room("c:$name")
        fun person(id: String) = Room("p:$id")
        val main = channel(MAIN_CHANNEL)
    }
}

object SendState { const val WAITING = 0; const val SENT = 1; const val DELIVERED = 2; const val READ = 3 }

data class Message(
    val room: Room, val id: String, val sender: String, val author: String, val text: String, val time: Long,
    val mine: Boolean, val state: Int, val edited: Boolean, val deleted: Boolean, val system: Boolean,
    val reactions: Map<String, Set<String>>, val kind: Kind = Kind.TEXT, val path: String = "", val size: Long = 0,
    val durationMs: Int = 0, val transfer: Int = Transfer.DONE,
) {
    /** Kratak opis za listu razgovora i obaveštenja. */
    val summary get() = when (kind) {
        Kind.TEXT -> text
        Kind.IMAGE -> "Slika"
        Kind.VOICE -> "Glasovna poruka"
        Kind.FILE -> "Fajl: $text"
    }
}

enum class Kind { TEXT, IMAGE, VOICE, FILE }
object Transfer { const val DONE = 0; const val OFFERED = 1; const val RUNNING = 2; const val FAILED = 3; const val REFUSED = 4 }

data class Person(
    val id: String, val nickname: String, val phone: Boolean = false, val canCall: Boolean = false, val canFiles: Boolean = false,
    val verified: Boolean = false, val blocked: Boolean = false, val online: Boolean = false, val address: String = "",
)

data class RoomInfo(val room: Room, val last: Message, val unread: Int)

class Store(context: Context) : SQLiteOpenHelper(context, "lanwave.db", null, 2) {
    private val _version = MutableStateFlow(0L)
    val version: StateFlow<Long> = _version      // raste pri svakoj izmeni poruka
    private fun changed() = _version.update { it + 1 }

    override fun onCreate(db: SQLiteDatabase) {
        db.execSQL("""CREATE TABLE messages(n INTEGER PRIMARY KEY AUTOINCREMENT, room TEXT NOT NULL, id TEXT NOT NULL,
            sender TEXT NOT NULL, author TEXT NOT NULL, text TEXT NOT NULL, time INTEGER NOT NULL, mine INTEGER NOT NULL,
            state INTEGER NOT NULL, seen INTEGER NOT NULL, edited INTEGER NOT NULL DEFAULT 0,
            deleted INTEGER NOT NULL DEFAULT 0, system INTEGER NOT NULL DEFAULT 0, reactions TEXT NOT NULL DEFAULT '{}',
            $MEDIA,
            UNIQUE(room, id))""")
        db.execSQL("CREATE INDEX unseen ON messages(room, seen)")
        db.execSQL("""CREATE TABLE people(id TEXT PRIMARY KEY, nickname TEXT NOT NULL, phone INTEGER NOT NULL DEFAULT 0,
            verified INTEGER NOT NULL DEFAULT 0, blocked INTEGER NOT NULL DEFAULT 0)""")
    }
    override fun onUpgrade(db: SQLiteDatabase, old: Int, new: Int) {
        if (old < 2) MEDIA.split(", ").forEach { db.execSQL("ALTER TABLE messages ADD COLUMN $it") }
    }

    /** false ako poruka sa tim ID-jem već postoji. */
    fun add(room: Room, id: String, sender: String, author: String, text: String, mine: Boolean, seen: Boolean,
            system: Boolean = false, kind: Kind = Kind.TEXT, path: String = "", size: Long = 0, durationMs: Int = 0,
            transfer: Int = Transfer.DONE): Boolean {
        val v = ContentValues().apply {
            put("room", room.key); put("id", id); put("sender", sender); put("author", author); put("text", text.take(MAX_TEXT))
            put("time", System.currentTimeMillis()); put("mine", mine); put("state", 0); put("seen", seen || mine); put("system", system)
            put("kind", kind.ordinal); put("path", path); put("size", size); put("duration", durationMs); put("transfer", transfer)
        }
        val added = writableDatabase.insertWithOnConflict("messages", null, v, SQLiteDatabase.CONFLICT_IGNORE) != -1L
        if (added) changed()
        return added
    }

    fun find(room: Room, id: String): Message? = query("room=? AND id=?", arrayOf(room.key, id)).firstOrNull()
    fun recent(room: Room, limit: Int): List<Message> = query("room=?", arrayOf(room.key), limit).reversed()
    fun undelivered(person: String): List<Message> =
        query("room=? AND mine=1 AND deleted=0 AND state<${SendState.DELIVERED}", arrayOf(Room.person(person).key), 500).reversed()
    fun unseen(room: Room): List<Message> = query("room=? AND seen=0", arrayOf(room.key), 1000)

    fun raiseState(room: Room, id: String, state: Int) =
        change("UPDATE messages SET state=? WHERE room=? AND id=? AND mine=1 AND state<?", state, room.key, id, state)
    fun edit(room: Room, id: String, sender: String, text: String) =
        change("UPDATE messages SET text=?, edited=1 WHERE room=? AND id=? AND sender=? AND deleted=0", text.take(MAX_TEXT), room.key, id, sender)
    fun delete(room: Room, id: String, sender: String) =
        change("UPDATE messages SET text='', deleted=1, reactions='{}', path='' WHERE room=? AND id=? AND sender=?", room.key, id, sender)
    fun setTransfer(room: Room, id: String, transfer: Int, path: String? = null) {
        if (path == null) change("UPDATE messages SET transfer=? WHERE room=? AND id=?", transfer, room.key, id)
        else change("UPDATE messages SET transfer=?, path=? WHERE room=? AND id=?", transfer, path, room.key, id)
    }
    /** Prenosi ne preživljavaju gašenje programa. */
    fun abandonTransfers() = change("UPDATE messages SET transfer=${Transfer.FAILED} WHERE mine=0 AND transfer IN (${Transfer.OFFERED},${Transfer.RUNNING})")
    fun paths(room: Room): List<String> = query("room=? AND path<>''", arrayOf(room.key), 100_000).map { it.path }
    fun markSeen(room: Room) = change("UPDATE messages SET seen=1 WHERE room=? AND seen=0", room.key)
    fun clear(room: Room) = change("DELETE FROM messages WHERE room=?", room.key)

    fun react(room: Room, id: String, who: String, emoji: String) {
        val m = find(room, id)?.takeIf { !it.deleted } ?: return
        val now = m.reactions[emoji].orEmpty()
        if (emoji !in m.reactions && m.reactions.size >= 20) return
        val next = m.reactions + (emoji to if (who in now) now - who else now + who)
        val json = JSONObject()
        next.filterValues { it.isNotEmpty() }.forEach { (e, ids) -> json.put(e, JSONArray(ids.toList())) }
        change("UPDATE messages SET reactions=? WHERE room=? AND id=?", json.toString(), room.key, id)
    }

    fun rooms(): List<RoomInfo> {
        val unread = readableDatabase.rawQuery("SELECT room, COUNT(*) FROM messages WHERE seen=0 GROUP BY room", null).use { c ->
            buildMap { while (c.moveToNext()) put(c.getString(0), c.getInt(1)) }
        }
        return query("n IN (SELECT MAX(n) FROM messages GROUP BY room)", emptyArray()).map { RoomInfo(it.room, it, unread[it.room.key] ?: 0) }
    }

    fun people(): List<Person> = readableDatabase.rawQuery("SELECT id,nickname,phone,verified,blocked FROM people", null).use { c ->
        buildList {
            while (c.moveToNext()) add(Person(c.getString(0), c.getString(1), c.getInt(2) != 0, verified = c.getInt(3) != 0, blocked = c.getInt(4) != 0))
        }
    }
    fun save(p: Person) {
        writableDatabase.execSQL("INSERT OR REPLACE INTO people(id,nickname,phone,verified,blocked) VALUES(?,?,?,?,?)",
            arrayOf<Any>(p.id, p.nickname, if (p.phone) 1 else 0, if (p.verified) 1 else 0, if (p.blocked) 1 else 0))
    }

    private fun change(sql: String, vararg args: Any) {
        writableDatabase.compileStatement(sql).use { s ->
            args.forEachIndexed { i, a -> if (a is Int) s.bindLong(i + 1, a.toLong()) else s.bindString(i + 1, a.toString()) }
            if (s.executeUpdateDelete() > 0) changed()
        }
    }

    private fun query(where: String, args: Array<String>, limit: Int = 1000): List<Message> = readableDatabase.rawQuery(
        "SELECT room,id,sender,author,text,time,mine,state,edited,deleted,system,reactions,kind,path,size,duration,transfer FROM messages WHERE $where ORDER BY n DESC LIMIT $limit",
        args).use { c -> buildList { while (c.moveToNext()) add(read(c)) } }

    private fun read(c: Cursor): Message {
        val json = runCatching { JSONObject(c.getString(11)) }.getOrDefault(JSONObject())
        val reactions = json.keys().asSequence().associateWith { e ->
            json.getJSONArray(e).let { a -> (0 until a.length()).map(a::getString).toSet() }
        }
        return Message(Room(c.getString(0)), c.getString(1), c.getString(2), c.getString(3), c.getString(4), c.getLong(5),
            c.getInt(6) != 0, c.getInt(7), c.getInt(8) != 0, c.getInt(9) != 0, c.getInt(10) != 0, reactions,
            Kind.entries.getOrElse(c.getInt(12)) { Kind.TEXT }, c.getString(13), c.getLong(14), c.getInt(15), c.getInt(16))
    }

    private companion object {
        const val MEDIA = "kind INTEGER NOT NULL DEFAULT 0, path TEXT NOT NULL DEFAULT '', size INTEGER NOT NULL DEFAULT 0, " +
            "duration INTEGER NOT NULL DEFAULT 0, transfer INTEGER NOT NULL DEFAULT 0"
    }
}
