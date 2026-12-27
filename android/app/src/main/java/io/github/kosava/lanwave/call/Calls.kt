package io.github.kosava.lanwave.call

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import io.github.kosava.lanwave.Core
import io.github.kosava.lanwave.data.Room
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import org.json.JSONObject
import org.webrtc.AudioTrack
import org.webrtc.DataChannel
import org.webrtc.IceCandidate
import org.webrtc.MediaConstraints
import org.webrtc.MediaStream
import org.webrtc.PeerConnection
import org.webrtc.PeerConnectionFactory
import org.webrtc.SdpObserver
import org.webrtc.SessionDescription
import org.webrtc.audio.JavaAudioDeviceModule
import java.util.UUID

enum class Phase { IDLE, OUTGOING, INCOMING, CONNECTING, ACTIVE, ENDED }

data class CallState(
    val phase: Phase = Phase.IDLE, val peer: String = "", val ringing: Boolean = false, val muted: Boolean = false,
    val speaker: Boolean = false, val weak: Boolean = false, val since: Long = 0, val text: String = "",
) {
    val busy get() = phase != Phase.IDLE && phase != Phase.ENDED
}

/** Tok poziva, isti kao na računaru (CallManager.cpp). Sve radi u glavnoj niti. */
class Calls(private val context: Context, private val core: Core) {
    private val main = Handler(Looper.getMainLooper())
    private val _state = MutableStateFlow(CallState())
    val state: StateFlow<CallState> = _state

    private var callId = ""
    private var offer = ""
    private var session: Session? = null
    private val audio = CallAudio(context)
    private val giveUp = Runnable {
        when (_state.value.phase) {
            Phase.CONNECTING -> finish("Veza za zvuk nije uspostavljena.", "failed")
            Phase.INCOMING -> finish("Propušten poziv.", "timeout")
            else -> finish("Nema odgovora.", "timeout")
        }
    }
    private val forget = Runnable { if (!_state.value.busy) _state.value = CallState() }

    private fun deadline(ms: Long) { main.removeCallbacks(giveUp); main.postDelayed(giveUp, ms) }
    private fun send(to: String, type: String, id: String, fill: JSONObject.() -> Unit = {}) =
        core.sendCall(to, JSONObject().put("type", type).put("call_id", id).apply(fill))

    fun hasMicrophone() = context.checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED

    fun call(peer: String) {
        if (_state.value.busy || !hasMicrophone()) return
        main.removeCallbacks(forget)
        callId = UUID.randomUUID().toString().replace("-", "")
        val id = callId
        _state.value = CallState(Phase.OUTGOING, peer)
        deadline(RING_MS)
        audio.start()
        session = Session { sdp -> if (callId == id) send(peer, "call_offer", id) { put("sdp", sdp); put("media", "audio") } }.apply { createOffer() }
    }

    fun accept() {
        val s = _state.value
        if (s.phase != Phase.INCOMING || !hasMicrophone()) return
        val id = callId
        _state.value = s.copy(phase = Phase.CONNECTING)
        deadline(CONNECT_MS)
        audio.start()
        session = Session { sdp -> if (callId == id) send(s.peer, "call_answer", id) { put("sdp", sdp) } }.apply { createAnswer(offer) }
    }

    fun hangUp() {
        val incoming = _state.value.phase == Phase.INCOMING
        finish(if (incoming) "Poziv je odbijen." else "Poziv je završen.", if (incoming) "declined" else "hangup")
    }

    fun setMuted(on: Boolean) { session?.track?.setEnabled(!on); _state.value = _state.value.copy(muted = on) }
    fun setSpeaker(on: Boolean) { audio.setSpeaker(on); _state.value = _state.value.copy(speaker = on) }

    fun onMessage(sender: String, message: JSONObject) { main.post { handle(sender, message) } }

    private fun handle(sender: String, m: JSONObject) {
        val s = _state.value
        val id = m.optString("call_id")
        if (id.isEmpty() || id.length > 64) return
        if (m.optString("type") == "call_offer") {
            // Oboje zovu u isto vreme: važi poziv uređaja sa manjim ID-jem.
            val crossed = s.phase == Phase.OUTGOING && sender == s.peer
            if (crossed && core.me.id < sender) return
            if (s.busy && !crossed) { send(sender, "call_end", id) { put("reason", "busy") }; return }
            if (crossed) closeSession()
            main.removeCallbacks(forget)
            callId = id
            offer = m.optString("sdp")
            deadline(RING_MS)
            _state.value = CallState(Phase.INCOMING, sender)
            if (crossed) accept() else { send(sender, "call_ringing", id); core.notifier.incomingCall(sender) }
            return
        }
        if (!s.busy || sender != s.peer || id != callId) return   // samo učesnik može da menja poziv
        when (m.optString("type")) {
            "call_ringing" -> if (s.phase == Phase.OUTGOING) _state.value = s.copy(ringing = true)
            "call_answer" -> if (s.phase == Phase.OUTGOING) {
                _state.value = s.copy(phase = Phase.CONNECTING)
                deadline(CONNECT_MS)
                session?.setAnswer(m.optString("sdp"))
            }
            "call_end" -> finish(when (m.optString("reason")) {
                "declined" -> "Poziv je odbijen."
                "busy" -> "Korisnik je zauzet."
                "timeout" -> "Nema odgovora."
                "unsupported" -> "Drugi uređaj ne podržava pozive."
                "failed" -> "Veza nije uspostavljena."
                else -> if (s.phase == Phase.INCOMING) "Propušten poziv." else "Poziv je završen."
            })
        }
    }

    private fun closeSession() { session?.close(); session = null }

    private fun finish(text: String, reason: String? = null) {
        val s = _state.value
        if (!s.busy) return
        main.removeCallbacks(giveUp)
        if (reason != null) send(s.peer, "call_end", callId) { put("reason", reason) }
        callId = ""
        offer = ""
        closeSession()
        audio.stop()
        core.notifier.cancelCall()
        if (s.phase == Phase.INCOMING && reason != "declined") {
            core.systemNote(Room.person(s.peer), "Propušten poziv.")
            core.notifier.missedCall(s.peer)
        }
        _state.value = CallState(Phase.ENDED, s.peer, text = text)
        main.postDelayed(forget, 2500)
    }

    private val factory: PeerConnectionFactory by lazy {
        PeerConnectionFactory.initialize(PeerConnectionFactory.InitializationOptions.builder(context).createInitializationOptions())
        PeerConnectionFactory.builder()
            .setAudioDeviceModule(JavaAudioDeviceModule.builder(context).createAudioDeviceModule())   // eho i šum uklanja sam telefon
            .createPeerConnectionFactory()
    }

    /** WebRTC veza jednog poziva. Bez STUN/TURN servera: samo lokalna mreža. */
    private inner class Session(private val onDescription: (String) -> Unit) : PeerConnection.Observer {
        private var described = false
        private var closed = false
        private val source = factory.createAudioSource(MediaConstraints())
        val track: AudioTrack = factory.createAudioTrack("audio", source)
        private val pc: PeerConnection = factory.createPeerConnection(PeerConnection.RTCConfiguration(emptyList()).apply {
            sdpSemantics = PeerConnection.SdpSemantics.UNIFIED_PLAN
            continualGatheringPolicy = PeerConnection.ContinualGatheringPolicy.GATHER_ONCE
        }, this)!!

        fun createOffer() { pc.addTrack(track, listOf("lanwave")); pc.createOffer(local, MediaConstraints()) }

        fun createAnswer(sdp: String) = pc.setRemoteDescription(object : Sdp() {
            override fun onSetSuccess() = ui { pc.addTrack(track, listOf("lanwave")); pc.createAnswer(local, MediaConstraints()) }
        }, SessionDescription(SessionDescription.Type.OFFER, sdp))

        fun setAnswer(sdp: String) = pc.setRemoteDescription(Sdp(), SessionDescription(SessionDescription.Type.ANSWER, sdp))

        private val local = object : Sdp() {
            override fun onCreateSuccess(d: SessionDescription) = ui { pc.setLocalDescription(this, d) }
        }

        private open inner class Sdp : SdpObserver {
            override fun onCreateSuccess(d: SessionDescription) = Unit
            override fun onSetSuccess() = Unit
            override fun onCreateFailure(e: String?) = ui { finish("Poziv nije ispravan.", "failed") }
            override fun onSetFailure(e: String?) = ui { finish("Poziv nije ispravan.", "failed") }
        }

        private fun ui(block: () -> Unit) { main.post { if (!closed) block() } }

        override fun onIceGatheringChange(s: PeerConnection.IceGatheringState) = ui {
            if (s == PeerConnection.IceGatheringState.COMPLETE && !described) {
                described = true
                pc.localDescription?.let { onDescription(it.description) }
            }
        }
        override fun onConnectionChange(s: PeerConnection.PeerConnectionState) = ui {
            val now = _state.value
            when (s) {
                PeerConnection.PeerConnectionState.CONNECTED -> {
                    main.removeCallbacks(giveUp)
                    _state.value = if (now.phase == Phase.ACTIVE) now.copy(weak = false)
                                   else now.copy(phase = Phase.ACTIVE, since = SystemClock.elapsedRealtime())
                }
                PeerConnection.PeerConnectionState.DISCONNECTED -> _state.value = now.copy(weak = true)
                PeerConnection.PeerConnectionState.FAILED -> finish("Veza je prekinuta.", "failed")
                else -> Unit
            }
        }

        fun close() {
            closed = true
            pc.dispose()
            track.dispose()
            source.dispose()
        }

        override fun onSignalingChange(s: PeerConnection.SignalingState?) = Unit
        override fun onIceConnectionChange(s: PeerConnection.IceConnectionState?) = Unit
        override fun onIceConnectionReceivingChange(b: Boolean) = Unit
        override fun onIceCandidate(c: IceCandidate?) = Unit
        override fun onIceCandidatesRemoved(c: Array<out IceCandidate>?) = Unit
        override fun onAddStream(s: MediaStream?) = Unit
        override fun onRemoveStream(s: MediaStream?) = Unit
        override fun onDataChannel(c: DataChannel?) = Unit
        override fun onRenegotiationNeeded() = Unit
    }

    private companion object {
        const val RING_MS = 45_000L
        const val CONNECT_MS = 20_000L
    }
}
