package com.anari.orbit

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.anari.orbit.link.WatchConfig
import kotlin.math.roundToInt

@Composable
internal fun WatchSettings(config: WatchConfig) {
    var brightness by remember(config.brightness) { mutableFloatStateOf(config.brightness.toFloat()) }
    Column(Modifier.padding(horizontal = 16.dp, vertical = 10.dp)) {
        Text("Brightness, ${brightness.roundToInt()}%", style = MaterialTheme.typography.bodyLarge)
        @Suppress("DEPRECATION")
        Slider(
            value = brightness,
            onValueChange = { brightness = it },
            valueRange = 5f..100f,
            onValueChangeFinished = { Hub.service?.configure("brightness", brightness.roundToInt()) },
        )
    }
    SwitchLine("Light theme", "Pure white background on watch (Always-on stays black).", config.themeLight) {
        Hub.service?.configure("light", it)
    }
    SwitchLine("Quiet hours", "Notifications arrive silently.", config.doNotDisturb) { Hub.service?.configure("dnd", it) }
    SwitchLine("24-hour clock", "", config.clock24) { Hub.service?.configure("h24", it) }
    SwitchLine("Raise to wake", "The screen lights when you lift your wrist.", config.raiseToWake) { Hub.service?.configure("raise", it) }
    SwitchLine("Wrist flick", "Flick your wrist to dismiss peeks or skip tracks.", config.wristFlick) { Hub.service?.configure("flick", it) }
    SwitchLine("Nightstand clock", "Show a dim bedside clock while charging.", config.nightstand) { Hub.service?.configure("night", it) }
    SwitchLine("Sounds", "", config.sound) { Hub.service?.configure("sound", it) }
    SwitchLine("Tile grid launcher", "Show apps in a 3-column Metro tile grid instead of the A–Z list.", config.gridLauncher) {
        Hub.service?.configure("grid", it)
    }
    Picker("Always-on display", listOf("Off", "Clock", "Photos"), config.alwaysOn) { Hub.service?.configure("aod", it) }
    val timeouts = listOf(8, 12, 20, 30, 60)
    Picker("Screen rests after", listOf("8 s", "12 s", "20 s", "30 s", "1 min"), timeouts.indexOf(config.timeoutSeconds)) {
        Hub.service?.configure("timeout", timeouts[it])
    }
    val goals = listOf(4000, 6000, 8000, 10000, 12000)
    Picker("Daily step goal", listOf("4,000", "6,000", "8,000", "10,000", "12,000"), goals.indexOf(config.stepGoal)) {
        Hub.service?.configure("goal", goals[it])
    }
}
