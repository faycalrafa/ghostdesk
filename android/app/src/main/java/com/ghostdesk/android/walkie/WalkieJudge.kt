package com.ghostdesk.android.walkie

import com.ghostdesk.android.chat.ChatTalk
import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyVerdict
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

/** Who is let into the walkie-talkie, asked about, or turned away, as gd_walkie_judge.c. */
abstract class WalkieJudge(
    services: NearbyServices, audio: WalkieAudio, codec: WalkieCodec, settings: () -> AppSettings,
    deviceName: () -> String, devices: () -> List<NearbyDevice>, clock: () -> Long
) : WalkieLine(services, audio, codec, settings, deviceName, devices, clock) {
    /**
     * With the lock held. [talk]: the rule of a contact who calls from a chat. It answers for itself, the switch does
     * not matter. After the owner's yes the service layer asks once more, and lets in unless the answer is to turn away.
     */
    protected fun verdict(ask: NearbyServiceAsk, talk: ChatTalk?, stranger: Boolean): NearbyVerdict {
        val op = ask.args.string("op")
        // Channels are for everyone around; who may reach this device at all, the engine has decided.
        val openToAll = op == "status" || op == "join"
        return when {
            stranger && !openToAll -> NearbyVerdict.TurnAway("unpaired")
            if (talk != null) talk == ChatTalk.OFF else !openToAll && !settings().walkieOn -> NearbyVerdict.TurnAway("off")
            talk != null && role != Role.IDLE -> NearbyVerdict.TurnAway("busy")
            op == "status" -> NearbyVerdict.LetIn(buildJsonObject {
                put("callsign", callsign())
                put("channels", buildJsonArray {
                    if (role == Role.OWNER && direct.isEmpty()) add(buildJsonObject {
                        put("id", id); put("name", channelName); put("owner", callsign()); put("count", room.count)
                        put("locked", locked)
                    })
                })
            })
            op == "join" -> when {
                role != Role.OWNER || direct.isNotEmpty() || ask.args.string("channel") != id -> NearbyVerdict.TurnAway("ended")
                room.count >= WALKIE_MEMBERS_MAX -> NearbyVerdict.TurnAway("full")
                ask.overBluetooth && (!opus || !codec.available || !hasOpus(ask.args["codecs"])) ->
                    NearbyVerdict.TurnAway("slow")
                locked || ask.id in kicked -> NearbyVerdict.AskOwner
                else -> NearbyVerdict.LetIn(answerArgs(ask))
            }
            op == "invite" ->
                if (ask.overBluetooth && (!codec.available || !hasOpus(ask.args["codecs"]))) NearbyVerdict.TurnAway("slow")
                else if (talk == ChatTalk.ON) NearbyVerdict.LetIn(answerArgs(ask))
                else NearbyVerdict.AskOwner
            else -> NearbyVerdict.TurnAway("invalid")
        }
    }

    open fun answerArgs(ask: NearbyServiceAsk): JsonObject = buildJsonObject {
        put("callsign", callsign())
        if (ask.args.string("op") == "join") put("name", channelName)
        put("codecs", codecs())
    }
}
