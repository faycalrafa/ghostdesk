package com.ghostdesk.android

import com.ghostdesk.android.ui.settings.SettingsPage
import org.junit.Assert.assertEquals
import org.junit.Test

/** The screens as words, which outlive the app, and their order. */
class RouteTest {
    private val devices = AppRoute.Main(MainTab.DEVICES)

    @Test
    fun theHubOfOlderVersionsIsDevices() = assertEquals(devices, routeOf("hub"))

    @Test
    fun everyRouteSurvivesItsWord() {
        val routes = MainTab.entries.map(AppRoute::Main) + AppRoute.Logs + SettingsPage.entries.map(AppRoute::Settings) +
            FeatureRoutes.entries.flatMap { listOf(AppRoute.Feature(it), AppRoute.Feature(it, "0123456789abcdef")) }
        for (route in routes) assertEquals(route, routeOf(route.word()))
    }

    @Test
    fun anUnknownWordIsDevices() {
        for (word in listOf("", "main:", "main:ATTIC", "settings:ATTIC", "ATTIC:1")) assertEquals(word, devices, routeOf(word))
    }

    @Test
    fun aTabTakesThePlaceOfTheLastOne() {
        val stack = mutableListOf<AppRoute>(devices)
        stack.show(MainTab.FOLDERS)
        stack.show(MainTab.CHATS)
        assertEquals(listOf<AppRoute>(AppRoute.Main(MainTab.CHATS)), stack)
    }

    @Test
    fun aChatNotificationPutsItsThreadAboveThePresentTab() {
        val stack = mutableListOf<AppRoute>(AppRoute.Main(MainTab.FOLDERS))
        val thread = AppRoute.Feature(FeatureRoutes.CHAT, "1".repeat(32))
        repeat(2) { stack.showChat("1".repeat(32)) }
        assertEquals(listOf(AppRoute.Main(MainTab.FOLDERS), thread), stack)
        stack.showChat("2".repeat(32))
        assertEquals(3, stack.size)
    }
}
