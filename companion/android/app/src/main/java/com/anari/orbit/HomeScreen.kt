package com.anari.orbit

import android.Manifest
import android.content.ActivityNotFoundException
import android.content.ComponentName
import android.content.Intent
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.IntentSenderRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.RectangleShape
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlinx.coroutines.flow.update
import java.time.format.TextStyle
import java.util.Locale

internal const val OLD_SOFTWARE = "This needs newer software on the watch. It will switch on by itself once the watch has it."

fun statusLine(watch: WatchState): String = when {
    watch.address == null -> "No watch paired yet"
    !watch.connected -> "Looking for your watch"
    else -> listOfNotNull(
        "Connected",
        watch.battery.takeIf { it >= 0 }?.let { if (watch.charging) "$it%, charging" else "$it%" },
        watch.firmware.takeIf { it.isNotEmpty() },
    ).joinToString(" · ")
}

@Composable
fun HomeTab(watch: WatchState, access: Access, settings: Settings, request: (Array<String>) -> Unit, say: (String) -> Unit) {
    val context = LocalContext.current
    var problem by remember { mutableStateOf("") }
    val chooser = rememberLauncherForActivityResult(ActivityResultContracts.StartIntentSenderForResult()) { }

    // Hero watch status band with flat Metro Orbit mark
    Row(
        Modifier.fillMaxWidth().padding(horizontal = 24.dp, vertical = 14.dp),
        horizontalArrangement = Arrangement.spacedBy(20.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        OrbitMark(searching = watch.address != null && !watch.connected, Modifier.size(92.dp))
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Text(
                when {
                    watch.address == null -> "pair your orbit"
                    watch.connected -> "connected"
                    else -> "looking for watch"
                },
                style = MaterialTheme.typography.headlineMedium,
            )
            Text(
                when {
                    watch.address == null -> "Keep your watch awake and nearby."
                    watch.connected -> watch.firmware.ifEmpty { "Orbit OS" }
                    else -> "Connects automatically in range."
                },
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            Spacer(Modifier.height(6.dp))
            if (watch.address == null) {
                MetroButton(
                    text = "Pair watch",
                    primary = true,
                    enabled = access.bluetooth,
                    onClick = {
                        problem = ""
                        pair(
                            context,
                            show = { chooser.launch(IntentSenderRequest.Builder(it).build()) },
                            paired = { address ->
                                settings.watchAddress = address
                                Hub.state.update { it.copy(address = address) }
                                LinkService.start(context, quick = true)
                            },
                            failed = { problem = it },
                        )
                    },
                )
            } else {
                MetroButton(
                    text = "Find my watch",
                    primary = false,
                    enabled = watch.connected,
                    onClick = {
                        Hub.service?.findWatch()
                        say("Asked your watch to ring.")
                    },
                )
            }
        }
    }

    if (problem.isNotEmpty()) {
        Text(
            problem,
            Modifier.padding(horizontal = 24.dp, vertical = 6.dp),
            color = MaterialTheme.colorScheme.error,
            style = MaterialTheme.typography.bodyMedium,
        )
    }

    // WP8 / W10M Live Tile Mosaic (tight 6 dp gutters, 24 dp outer screen margins)
    Column(
        Modifier.fillMaxWidth().padding(horizontal = 24.dp, vertical = 8.dp),
        verticalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        // Row 1: Battery (accent tile) + Today's Steps (surface tile)
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            val lowBatt = watch.connected && watch.battery in 0..14 && !watch.charging
            val battBg = if (lowBatt) Brand.Bad else MaterialTheme.colorScheme.primary
            val battFg = if (lowBatt) Color.White else MaterialTheme.colorScheme.onPrimary
            Column(
                Modifier
                    .weight(1f)
                    .height(126.dp)
                    .background(battBg, RectangleShape)
                    .padding(14.dp),
                verticalArrangement = Arrangement.SpaceBetween,
            ) {
                Text(
                    if (watch.connected && watch.battery >= 0) "${watch.battery}%" else "--%",
                    fontFamily = Selawik,
                    fontWeight = FontWeight.Light,
                    fontSize = 40.sp,
                    lineHeight = 42.sp,
                    color = battFg,
                )
                Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    if (watch.connected && watch.battery >= 0) {
                        LinearProgressIndicator(
                            progress = { watch.battery / 100f },
                            modifier = Modifier.fillMaxWidth().height(4.dp),
                            color = battFg,
                            trackColor = battFg.copy(alpha = 0.28f),
                            strokeCap = StrokeCap.Butt,
                            drawStopIndicator = {},
                        )
                    }
                    Text(
                        when {
                            !watch.connected -> "BATTERY"
                            watch.charging -> "CHARGING"
                            else -> "BATTERY"
                        },
                        style = MaterialTheme.typography.labelSmall,
                        color = battFg.copy(alpha = 0.85f),
                    )
                }
            }

            val todaySteps = watch.steps.lastOrNull()?.second ?: 0
            val goal = watch.config?.stepGoal ?: 8000
            Column(
                Modifier
                    .weight(1f)
                    .height(126.dp)
                    .background(MaterialTheme.colorScheme.surfaceContainer, RectangleShape)
                    .padding(14.dp),
                verticalArrangement = Arrangement.SpaceBetween,
            ) {
                Column {
                    Text(
                        "%,d".format(todaySteps),
                        fontFamily = Selawik,
                        fontWeight = FontWeight.Light,
                        fontSize = 36.sp,
                        lineHeight = 38.sp,
                        color = MaterialTheme.colorScheme.onSurface,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    Text(
                        "of %,d".format(goal),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
                Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    LinearProgressIndicator(
                        progress = { (todaySteps.toFloat() / goal.coerceAtLeast(1)).coerceIn(0f, 1f) },
                        modifier = Modifier.fillMaxWidth().height(4.dp),
                        color = MaterialTheme.colorScheme.primary,
                        trackColor = MaterialTheme.colorScheme.outlineVariant,
                        strokeCap = StrokeCap.Butt,
                        drawStopIndicator = {},
                    )
                    Text(
                        "STEPS",
                        style = MaterialTheme.typography.labelSmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
            }
        }

        // Wide Now Playing Live Tile (when media is active)
        if (watch.track.isNotEmpty()) {
            val artBitmap = remember(watch.art) { watch.art?.asImageBitmap() }
            Row(
                Modifier
                    .fillMaxWidth()
                    .background(MaterialTheme.colorScheme.surfaceContainer, RectangleShape),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Box(Modifier.width(4.dp).height(84.dp).background(MaterialTheme.colorScheme.primary))
                Row(
                    Modifier.weight(1f).padding(horizontal = 14.dp, vertical = 12.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(14.dp),
                ) {
                    artBitmap?.let {
                        Image(it, contentDescription = null, Modifier.size(56.dp))
                    }
                    Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                        Text(
                            "NOW PLAYING",
                            style = MaterialTheme.typography.labelSmall,
                            color = MaterialTheme.colorScheme.primary,
                        )
                        Text(
                            watch.track,
                            style = MaterialTheme.typography.titleLarge,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                        Text(
                            watch.artist,
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
            }
        }

        // Row 2: Weather + Next Event Live Tiles
        if (watch.weather.isNotEmpty() || watch.nextEvent.isNotEmpty()) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                if (watch.weather.isNotEmpty()) {
                    InfoTile("WEATHER", watch.weather, Modifier.weight(1f))
                }
                if (watch.nextEvent.isNotEmpty()) {
                    InfoTile("UP NEXT", watch.nextEvent, Modifier.weight(1f))
                }
            }
        }
    }

    if (watch.connected && !watch.orbitLink) {
        Section("Basic mode")
        Group {
            Note(
                "The watch unlocks album art, the assistant and more once it is paired with this phone. " +
                    "If a pairing request was missed or declined, ask again. Older watch software stays in basic mode.",
            )
            TextButton(modifier = Modifier.padding(horizontal = 4.dp), onClick = { Hub.service?.helloAgain() }) {
                Text("Ask to pair again")
            }
        }
    }

    Section("Activity")
    Group {
        StepChart(watch)
        if (watch.steps.all { it.second == 0 }) Note("Your step history builds up here as the watch reports it.")
    }

    if (!access.bluetooth || !access.notifications || !access.statusNotification) {
        Section("Finish setting up")
        Group { RequiredSteps(access, request) }
    }
}

@Composable
private fun InfoTile(kicker: String, value: String, modifier: Modifier = Modifier) {
    Column(
        modifier
            .height(92.dp)
            .background(MaterialTheme.colorScheme.surfaceContainer, RectangleShape)
            .padding(14.dp),
        verticalArrangement = Arrangement.SpaceBetween,
    ) {
        Text(
            value,
            style = MaterialTheme.typography.bodyLarge,
            color = MaterialTheme.colorScheme.onSurface,
            maxLines = 2,
            overflow = TextOverflow.Ellipsis,
        )
        Text(
            kicker,
            style = MaterialTheme.typography.labelSmall,
            color = MaterialTheme.colorScheme.primary,
        )
    }
}

/** Seven razor-sharp 0 dp Metro bars, today on the right. */
@Composable
private fun StepChart(watch: WatchState) {
    val locales = LocalConfiguration.current.locales
    val locale = if (!locales.isEmpty) locales[0] else Locale.getDefault()
    val top = maxOf(watch.steps.maxOfOrNull { it.second.toLong() } ?: 0L, (watch.config?.stepGoal ?: 0).toLong(), 1L)
    Row(
        Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 14.dp),
        horizontalArrangement = Arrangement.spacedBy(8.dp),
        verticalAlignment = Alignment.Bottom,
    ) {
        for ((day, steps) in watch.steps) {
            val safeSteps = steps.coerceAtLeast(0).toLong()
            val barDp = (4L + (68L * safeSteps / top).coerceIn(0L, 68L)).toInt().dp
            val dayFull = day.dayOfWeek.getDisplayName(TextStyle.FULL, locale)
            Column(
                Modifier
                    .weight(1f)
                    .semantics(mergeDescendants = true) {
                        contentDescription = "$dayFull: %,d steps".format(locale, safeSteps)
                    },
                horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                Box(
                    Modifier
                        .fillMaxWidth()
                        .height(barDp)
                        .background(
                            if (safeSteps > 0L) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outlineVariant,
                            RectangleShape,
                        ),
                )
                Text(
                    day.dayOfWeek.getDisplayName(TextStyle.NARROW, locale),
                    style = MaterialTheme.typography.labelSmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
    }
}

@Composable
internal fun RequiredSteps(access: Access, request: (Array<String>) -> Unit) {
    val context = LocalContext.current
    Step("Bluetooth", "Lets the app talk to the watch.", access.bluetooth, "Allow") {
        request(arrayOf(Manifest.permission.BLUETOOTH_CONNECT))
    }
    Step("Notification access", "Sends notifications, calls and what is playing to the watch.", access.notifications, "Open") {
        try {
            context.startActivity(
                Intent(android.provider.Settings.ACTION_NOTIFICATION_LISTENER_DETAIL_SETTINGS).putExtra(
                    android.provider.Settings.EXTRA_NOTIFICATION_LISTENER_COMPONENT_NAME,
                    ComponentName(context, NotificationRelay::class.java).flattenToString(),
                ),
            )
        } catch (_: ActivityNotFoundException) {
            context.startActivity(Intent(android.provider.Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS))
        }
    }
    Step("Connection status", "Shows a quiet notification while the watch is linked.", access.statusNotification, "Allow") {
        request(arrayOf(Manifest.permission.POST_NOTIFICATIONS))
    }
}
