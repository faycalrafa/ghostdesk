package com.ghostdesk.android.master

import com.ghostdesk.android.nearby.NearbyFriend
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

/** The servers that friends name to each other with their cards (R23), as tr_nearby_friend_servers_hook. */
internal class ServerCards(private val masters: MasterHub) {
    /** At most two of our own that we share with friends, or null. */
    fun mine(): JsonArray? = masters.sharedServers().takeIf { it.isNotEmpty() }?.let { list ->
        buildJsonArray {
            for (s in list) add(buildJsonObject {
                put("id", s.id); put("signal_url", s.signalUrl); put("api_url", s.apiUrl); put("region", s.region)
            })
        }
    }

    /** What a friend named goes with the friendship. */
    fun prune(friends: List<NearbyFriend>) = masters.pruneFriends(friends.map { it.card?.id ?: it.person }.toSet())

    fun named(person: String, list: JsonArray) = masters.setFriendServers(person, list.mapNotNull { v ->
        fun word(key: String) = ((v as? JsonObject)?.get(key) as? JsonPrimitive)?.takeIf { it.isString }?.content.orEmpty()
        val region = word("region")
        val url = word("signal_url")
        if (!isMasterSlug(region)) null else ServerEntry(serverId(url), url, word("api_url"), region)
    })
}
