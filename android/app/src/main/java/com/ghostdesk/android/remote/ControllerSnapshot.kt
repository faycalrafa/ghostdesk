package com.ghostdesk.android.remote

/** What a controller holds. Sticks are -1..1 with positive y down, triggers 0..1. */
data class ControllerSnapshot(
    val buttons: Int = 0,
    val lx: Float = 0f,
    val ly: Float = 0f,
    val rx: Float = 0f,
    val ry: Float = 0f,
    val lt: Float = 0f,
    val rt: Float = 0f
) {
    fun toJson(): String =
        """{"connected":true,"buttons":$buttons,"lx":$lx,"ly":$ly,"rx":$rx,"ry":$ry,"lt":$lt,"rt":$rt}"""
}
