package com.anari.orbit

import android.util.JsonReader
import android.util.JsonToken
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.RectangleShape
import androidx.compose.ui.text.style.TextDecoration
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.anari.orbit.link.CustomFaceItem
import com.anari.orbit.link.Link
import com.anari.orbit.link.NoteItem
import com.anari.orbit.link.RadioStation
import com.anari.orbit.link.WatchConfig
import com.anari.orbit.link.WeatherCity
import com.anari.orbit.link.WebhookItem
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder
import androidx.compose.runtime.rememberCoroutineScope

@Composable
internal fun ChecklistSection(watch: WatchState, settings: Settings) {
    var draft by remember { mutableStateOf("") }
    val items = watch.notes

    fun commit(next: List<NoteItem>) {
        if (Hub.service != null) {
            Hub.service?.saveNotes(next)
        } else {
            settings.saveNotes(next)
            Hub.state.update { it.copy(notes = next) }
        }
    }

    Column(Modifier.padding(horizontal = 16.dp, vertical = 10.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        Text(
            "Add up to 16 items and check them off on your wrist (Checklist app).",
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
            OutlinedTextField(
                value = draft,
                onValueChange = { draft = it.take(38) },
                modifier = Modifier.weight(1f),
                shape = RectangleShape,
                singleLine = true,
                label = { Text("New item") },
            )
            MetroButton(
                text = "Add",
                primary = true,
                enabled = draft.isNotBlank() && items.size < 16,
                onClick = {
                    val t = draft.trim()
                    if (t.isNotEmpty()) {
                        commit(items + NoteItem(t, false))
                        draft = ""
                    }
                },
            )
        }
        items.forEachIndexed { idx, item ->
            Row(
                Modifier
                    .fillMaxWidth()
                    .clickable {
                        val next = items.toMutableList()
                        next[idx] = item.copy(done = !item.done)
                        commit(next)
                    }
                    .padding(vertical = 6.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                Box(
                    Modifier
                        .size(22.dp)
                        .border(2.dp, if (item.done) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outline, RectangleShape)
                        .background(if (item.done) MaterialTheme.colorScheme.primary else Color.Transparent, RectangleShape),
                )
                Text(
                    item.text,
                    Modifier.weight(1f),
                    style = MaterialTheme.typography.bodyLarge,
                    color = if (item.done) MaterialTheme.colorScheme.onSurfaceVariant else MaterialTheme.colorScheme.onSurface,
                    textDecoration = if (item.done) TextDecoration.LineThrough else TextDecoration.None,
                )
                TextButton(onClick = { commit(items.filterIndexed { i, _ -> i != idx }) }) {
                    Text("Remove")
                }
            }
        }
        if (items.any { it.done }) {
            TextButton(onClick = { commit(items.filterNot { it.done }) }) {
                Text("Clear completed")
            }
        }
    }
}

@Composable
internal fun WebhooksSection(watch: WatchState, settings: Settings) {
    var label by remember { mutableStateOf("") }
    var url by remember { mutableStateOf("") }
    var method by remember { mutableIntStateOf(0) } // 0 = POST, 1 = GET
    val hooks = watch.webhooks

    fun commit(next: List<WebhookItem>) {
        if (Hub.service != null) {
            Hub.service?.saveHooks(next)
        } else {
            settings.saveHooks(next)
            Hub.state.update { it.copy(webhooks = next) }
        }
    }

    Column(Modifier.padding(horizontal = 16.dp, vertical = 10.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        Text(
            "Pin up to 6 LAN or Home Assistant webhooks to trigger from the watch's Home app.",
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        hooks.forEachIndexed { idx, hook ->
            Row(Modifier.fillMaxWidth().padding(vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text(
                        "${hook.label} (${if (hook.method == 0) "POST" else "GET"})",
                        style = MaterialTheme.typography.bodyLarge,
                    )
                    Text(
                        hook.url,
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
                TextButton(onClick = { commit(hooks.filterIndexed { i, _ -> i != idx }) }) {
                    Text("Remove", color = MaterialTheme.colorScheme.error)
                }
            }
        }
        if (hooks.size < 6) {
            OutlinedTextField(
                value = label,
                onValueChange = { label = it.take(15) },
                modifier = Modifier.fillMaxWidth(),
                shape = RectangleShape,
                singleLine = true,
                label = { Text("Tile label (e.g. Desk Lamp)") },
            )
            OutlinedTextField(
                value = url,
                onValueChange = { url = it.take(126) },
                modifier = Modifier.fillMaxWidth(),
                shape = RectangleShape,
                singleLine = true,
                label = { Text("Webhook URL (http://... or https://...)") },
            )
            Row(horizontalArrangement = Arrangement.spacedBy(10.dp), verticalAlignment = Alignment.CenterVertically) {
                MetroButton(
                    text = if (method == 0) "Method: POST" else "Method: GET",
                    primary = false,
                    onClick = { method = if (method == 0) 1 else 0 },
                )
                MetroButton(
                    text = "Add action",
                    primary = true,
                    enabled = label.isNotBlank() && (url.trim().startsWith("http://") || url.trim().startsWith("https://")),
                    onClick = {
                        commit(hooks + WebhookItem(label.trim(), url.trim(), method))
                        label = ""
                        url = ""
                    },
                )
            }
        }
    }
}

@Composable
internal fun CustomFacesBuilder(watch: WatchState, settings: Settings) {
    val canSync = watch.connected && ("cfaces" in watch.caps || "studio" in watch.caps)
    val canLive = watch.connected && "studio" in watch.caps
    val clock24 = watch.config?.clock24 == true
    var editingSlot by remember { mutableStateOf<Int?>(null) }
    var pendingNew by remember { mutableStateOf<CustomFaceItem?>(null) }

    val list = watch.customFaces.ifEmpty { CustomFaceItem.TEMPLATES.take(3) }

    fun commit(next: List<CustomFaceItem>, activeSlot: Int? = null) {
        if (Hub.service != null && canSync) {
            Hub.service?.saveCustomFaces(next, activeSlot)
        } else {
            settings.saveCustomFaces(next)
            settings.customFacesDirty = true
            Hub.state.update { it.copy(customFaces = next) }
        }
    }

    Column(Modifier.padding(vertical = 10.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Text(
            "Face studio",
            Modifier.padding(horizontal = 16.dp),
            style = MaterialTheme.typography.bodyLarge,
        )
        Text(
            if (canLive) "Tap a face to open the studio, drag elements, or preview live on your wrist."
            else if (canSync) "Tap a face to customize its clock style, effects, and layout."
            else "Design faces here anytime; they sync to your watch when connected.",
            Modifier.padding(horizontal = 16.dp),
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )

        Row(
            Modifier
                .fillMaxWidth()
                .horizontalScroll(rememberScrollState())
                .padding(horizontal = 16.dp),
            horizontalArrangement = Arrangement.spacedBy(14.dp),
        ) {
            list.forEachIndexed { idx, face ->
                Column(
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    CustomFaceCanvas(
                        face = face,
                        clock24 = clock24,
                        modifier = Modifier
                            .size(96.dp)
                            .clip(CircleShape)
                            .clickable {
                                pendingNew = null
                                editingSlot = idx
                            },
                    )
                    Text(face.name, style = MaterialTheme.typography.labelLarge)
                    MetroButton("Studio", primary = false, onClick = {
                        pendingNew = null
                        editingSlot = idx
                    })
                }
            }
            if (list.size < 6) {
                Column(
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    Box(
                        Modifier
                            .size(96.dp)
                            .clip(CircleShape)
                            .border(2.dp, MaterialTheme.colorScheme.outlineVariant, CircleShape)
                            .clickable {
                                pendingNew = CustomFaceItem.TEMPLATES[list.size % CustomFaceItem.TEMPLATES.size]
                                editingSlot = list.size
                            },
                        contentAlignment = Alignment.Center,
                    ) {
                        Text("+", style = MaterialTheme.typography.headlineMedium, color = MaterialTheme.colorScheme.primary)
                    }
                    Text("New face", style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
            }
        }
    }

    editingSlot?.let { slot ->
        val isNew = pendingNew != null && slot == list.size
        val current = if (isNew) pendingNew!! else (list.getOrNull(slot) ?: return@let)
        FaceStudioDialog(
            slot = slot,
            initial = current,
            canLive = canLive,
            clock24 = clock24,
            onDismiss = {
                editingSlot = null
                pendingNew = null
            },
            onSave = { updated, useNow ->
                val next = if (isNew) {
                    list + updated
                } else {
                    list.toMutableList().apply { this[slot] = updated }
                }
                commit(next, activeSlot = if (useNow) slot else null)
                editingSlot = null
                pendingNew = null
            },
            onRemove = if (!isNew && list.size > 1) {
                {
                    val next = list.filterIndexed { i, _ -> i != slot }
                    commit(next)
                    editingSlot = null
                }
            } else null,
        )
    }
}

@Composable
internal fun WeatherCitiesSection(settings: Settings) {
    val scope = rememberCoroutineScope()
    var cities by remember { mutableStateOf(settings.loadWeatherCities()) }
    var query by remember { mutableStateOf("") }
    var searching by remember { mutableStateOf(false) }
    var results by remember { mutableStateOf<List<WeatherCity>>(emptyList()) }
    var error by remember { mutableStateOf("") }

    fun save(next: List<WeatherCity>) {
        val dedup = ArrayList<WeatherCity>(2)
        for (c in next) {
            val dup = dedup.any {
                it.name.equals(c.name, ignoreCase = true) ||
                    (com.anari.orbit.link.Messages.coarse(it.lat) == com.anari.orbit.link.Messages.coarse(c.lat) &&
                        com.anari.orbit.link.Messages.coarse(it.lon) == com.anari.orbit.link.Messages.coarse(c.lon))
            }
            if (!dup && dedup.size < 2) dedup += c
        }
        cities = dedup
        settings.saveWeatherCities(cities)
        Hub.service?.settingsChanged()
    }

    Column(Modifier.padding(horizontal = 16.dp, vertical = 10.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Text("Extra weather cities", style = MaterialTheme.typography.bodyLarge)
        Text(
            "Pin up to 2 extra cities to cycle through in the watch's Weather app.",
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        cities.forEachIndexed { idx, city ->
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Text(city.name, Modifier.weight(1f), style = MaterialTheme.typography.bodyLarge)
                TextButton(onClick = { save(cities.filterIndexed { i, _ -> i != idx }) }) {
                    Text("Remove", color = MaterialTheme.colorScheme.error)
                }
            }
        }
        if (cities.size < 2) {
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                OutlinedTextField(
                    value = query,
                    onValueChange = { query = it.take(32); error = ""; results = emptyList() },
                    modifier = Modifier.weight(1f),
                    shape = RectangleShape,
                    singleLine = true,
                    label = { Text("Search city") },
                )
                MetroButton(
                    text = if (searching) "..." else "Find",
                    primary = false,
                    enabled = !searching && query.trim().length >= 2,
                    onClick = {
                        val q = query.trim()
                        searching = true
                        error = ""
                        scope.launch {
                            try {
                                val res = withContext(Dispatchers.IO) { searchOpenMeteoCities(q) }
                                if (query.trim() == q) {
                                    if (res == null) {
                                        results = emptyList()
                                        error = "Could not reach weather service."
                                    } else {
                                        results = res
                                        if (res.isEmpty()) error = "No matching cities found."
                                    }
                                }
                            } finally {
                                searching = false
                            }
                        }
                    },
                )
            }
            if (error.isNotEmpty()) {
                Text(error, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            }
            results.forEach { hit ->
                Row(
                    Modifier
                        .fillMaxWidth()
                        .clickable {
                            save(cities + hit)
                            query = ""
                            results = emptyList()
                        }
                        .padding(vertical = 6.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(hit.name, Modifier.weight(1f), style = MaterialTheme.typography.bodyMedium)
                    Text("Pin", style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.primary)
                }
            }
        }
    }
}

@Composable
internal fun StartTilesSection(config: WatchConfig) {
    val (accent, onAccent) = Brand.Accents.getOrElse(config.accent) { Brand.Accents[0] }
    var selected by remember { mutableStateOf<Int?>(null) }
    val pinned = config.tiles.filter { it in 1..WatchConfig.TILES.size }.distinct().take(6)
    val available = (1..WatchConfig.TILES.size).filter { it !in pinned }
    LaunchedEffect(pinned) {
        if (selected != null && selected !in pinned) selected = null
    }

    fun sendTiles(next: List<Int>) {
        Hub.service?.configure("tiles", next.distinct().take(6))
    }

    Column(Modifier.padding(horizontal = 16.dp, vertical = 10.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        Text(
            "Arrange up to 6 Live Tiles on the watch's Start Screen. Tap a tile to reorder or unpin.",
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )

        if (pinned.isEmpty()) {
            Text(
                "No tiles pinned. Add tiles below.",
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        } else {
            // Mirror home.c WP8/W10M mosaic packing: wide tiles full width, medium tiles 2-across.
            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                var i = 0
                while (i < pinned.size) {
                    val kind = pinned[i]
                    val isWide = kind in WatchConfig.WIDE_TILES
                    if (isWide) {
                        StartTilePreviewCard(
                            kind = kind,
                            accent = accent,
                            onAccent = onAccent,
                            selected = selected == kind,
                            modifier = Modifier.fillMaxWidth(),
                            onClick = { selected = if (selected == kind) null else kind },
                        )
                        i++
                    } else {
                        val hasSecond = i + 1 < pinned.size && pinned[i + 1] !in WatchConfig.WIDE_TILES
                        Row(
                            Modifier
                                .fillMaxWidth()
                                .height(IntrinsicSize.Min),
                            horizontalArrangement = Arrangement.spacedBy(6.dp),
                        ) {
                            StartTilePreviewCard(
                                kind = kind,
                                accent = accent,
                                onAccent = onAccent,
                                selected = selected == kind,
                                modifier = Modifier.weight(1f).fillMaxHeight(),
                                onClick = { selected = if (selected == kind) null else kind },
                            )
                            if (hasSecond) {
                                val second = pinned[i + 1]
                                StartTilePreviewCard(
                                    kind = second,
                                    accent = accent,
                                    onAccent = onAccent,
                                    selected = selected == second,
                                    modifier = Modifier.weight(1f).fillMaxHeight(),
                                    onClick = { selected = if (selected == second) null else second },
                                )
                                i += 2
                            } else {
                                i++
                            }
                        }
                    }
                }
            }
        }

        val sel = selected?.takeIf { it in pinned }
        if (sel != null) {
            val pos = pinned.indexOf(sel)
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                MetroButton("Up", primary = false, enabled = pos > 0, onClick = {
                    val next = pinned.toMutableList()
                    next[pos] = next[pos - 1].also { next[pos - 1] = next[pos] }
                    sendTiles(next)
                })
                MetroButton("Down", primary = false, enabled = pos < pinned.lastIndex, onClick = {
                    val next = pinned.toMutableList()
                    next[pos] = next[pos + 1].also { next[pos + 1] = next[pos] }
                    sendTiles(next)
                })
                TextButton(onClick = {
                    sendTiles(pinned.filter { it != sel })
                    selected = null
                }) {
                    Text("Unpin", color = MaterialTheme.colorScheme.error)
                }
            }
        }

        if (available.isNotEmpty() && pinned.size < 6) {
            Text("Add tile", style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.onSurfaceVariant)
            @OptIn(ExperimentalLayoutApi::class)
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                available.forEach { kind ->
                    val name = WatchConfig.TILES.getOrElse(kind - 1) { "Tile" }
                    Box(
                        Modifier
                            .border(2.dp, MaterialTheme.colorScheme.outlineVariant, RectangleShape)
                            .clickable { sendTiles(pinned + kind) }
                            .padding(horizontal = 12.dp, vertical = 6.dp),
                    ) {
                        Text("+ $name", style = MaterialTheme.typography.labelMedium)
                    }
                }
            }
        }
    }
}

@Composable
private fun StartTilePreviewCard(
    kind: Int,
    accent: Color,
    onAccent: Color,
    selected: Boolean,
    modifier: Modifier = Modifier,
    onClick: () -> Unit,
) {
    val name = WatchConfig.TILES.getOrElse(kind - 1) { "Tile" }
    val filled = kind in setOf(1, 2, 3) // Music, Steps, Weather use solid accent fill on watch
    val bg = if (filled) accent else MaterialTheme.colorScheme.surfaceVariant
    val fg = if (filled) onAccent else MaterialTheme.colorScheme.onSurface
    val subtitle = when (kind) {
        1 -> "Wide  •  Now playing"
        2 -> "Medium  •  Daily goal"
        3 -> "Wide  •  Forecast"
        4 -> "Medium  •  Countdown"
        5 -> "Medium  •  Next alarm"
        6 -> "Medium  •  Virtual pet"
        7 -> "Wide  •  Upcoming"
        else -> ""
    }
    Box(
        modifier
            .background(bg, RectangleShape)
            .border(
                width = if (selected) 3.dp else 0.dp,
                color = if (selected) MaterialTheme.colorScheme.onSurface else Color.Transparent,
                shape = RectangleShape,
            )
            .clickable(onClick = onClick)
            .padding(horizontal = 12.dp, vertical = 10.dp),
    ) {
        Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Text(name.lowercase(), style = MaterialTheme.typography.titleMedium, color = fg, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text(subtitle, style = MaterialTheme.typography.labelSmall, color = fg.copy(alpha = 0.78f), maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
    }
}

private fun searchOpenMeteoCities(query: String): List<WeatherCity>? = try {
    val enc = URLEncoder.encode(query, "UTF-8")
    val conn = URL("https://geocoding-api.open-meteo.com/v1/search?name=$enc&count=5&language=en&format=json")
        .openConnection() as HttpURLConnection
    try {
        conn.connectTimeout = 10_000
        conn.readTimeout = 10_000
        if (conn.responseCode != 200) null
        else {
            val out = java.io.ByteArrayOutputStream()
            val buf = ByteArray(4096)
            var total = 0
            conn.inputStream.use { inp ->
                while (true) {
                    val n = inp.read(buf)
                    if (n <= 0) break
                    total += n
                    if (total > 64 * 1024) break
                    out.write(buf, 0, n)
                }
            }
            val arr = JSONObject(out.toByteArray().toString(Charsets.UTF_8)).optJSONArray("results")
            if (arr == null) emptyList()
            else (0 until arr.length()).mapNotNull { i ->
                val o = arr.optJSONObject(i) ?: return@mapNotNull null
                val name = o.opt("name")?.takeUnless { it === JSONObject.NULL }?.toString()?.trim().orEmpty()
                val country = o.opt("country_code")?.takeUnless { it === JSONObject.NULL }?.toString()?.trim().orEmpty()
                val lat = o.optDouble("latitude", Double.NaN)
                val lon = o.optDouble("longitude", Double.NaN)
                if (name.isEmpty() || !lat.isFinite() || !lon.isFinite()) null
                else WeatherCity(
                    name = com.anari.orbit.link.Link.clipUtf8(if (country.isNotEmpty()) "$name, $country" else name, 23),
                    lat = lat.coerceIn(-90.0, 90.0),
                    lon = lon.coerceIn(-180.0, 180.0),
                )
            }
        }
    } finally {
        conn.disconnect()
    }
} catch (_: Exception) {
    null
}

private val RADIO_GENRES = listOf("Ambient", "Jazz", "Lo-Fi", "Classical", "Electronic", "News")

@Composable
internal fun RadioSection(watch: WatchState, settings: Settings) {
    val stations = watch.radioStations
    val scope = rememberCoroutineScope()
    val accent = MaterialTheme.colorScheme.primary
    var query by remember { mutableStateOf("") }
    var searching by remember { mutableStateOf(false) }
    var results by remember { mutableStateOf<List<RadioStation>>(emptyList()) }
    var searchNote by remember { mutableStateOf("") }
    var searchGen by remember { mutableIntStateOf(0) }
    var showCustom by remember { mutableStateOf(false) }
    var customName by remember { mutableStateOf("") }
    var customGenre by remember { mutableStateOf("") }
    var customUrl by remember { mutableStateOf("") }
    var customErr by remember { mutableStateOf("") }

    fun commit(next: List<RadioStation>) {
        val clean = next.filter { RadioStation.isValidUrl(it.url) }.take(RadioStation.MAX)
        if (Hub.service != null) {
            Hub.service?.saveRadioStations(clean)
        } else {
            settings.saveRadioStations(clean)
            settings.radioStationsDirty = true
            Hub.state.update { it.copy(radioStations = clean) }
        }
    }

    fun runSearch(q: String, byTag: Boolean) {
        val term = q.trim()
        if (term.isEmpty()) return
        val gen = ++searchGen
        searching = true
        searchNote = ""
        scope.launch {
            val found = withContext(Dispatchers.IO) { searchRadioBrowser(term, byTag) }
            if (gen != searchGen) return@launch
            searching = false
            if (found == null) {
                results = emptyList()
                searchNote = "Search failed. Check internet connection."
            } else {
                results = found
                searchNote = if (found.isEmpty()) "No compatible MP3 or AAC stations found." else ""
            }
        }
    }

    Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        Text(
            "Stations stream over the watch's Wi-Fi (${stations.size}/${RadioStation.MAX} saved). Search Radio Browser or add a direct MP3/AAC stream URL.",
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )

        if (watch.connected && "radio" !in watch.caps) {
            Text(OLD_SOFTWARE, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }

        if (stations.isEmpty()) {
            Text("No stations saved yet.", style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
        } else {
            stations.forEachIndexed { i, st ->
                Row(
                    Modifier
                        .fillMaxWidth()
                        .border(1.dp, MaterialTheme.colorScheme.outlineVariant, RectangleShape)
                        .padding(horizontal = 12.dp, vertical = 8.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    Column(Modifier.weight(1f)) {
                        Text(st.name, style = MaterialTheme.typography.bodyLarge, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Text(
                            st.genre.ifEmpty { st.url },
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                    if (i > 0) {
                        TextButton(onClick = {
                            val list = stations.toMutableList()
                            val tmp = list[i - 1]
                            list[i - 1] = list[i]
                            list[i] = tmp
                            commit(list)
                        }) { Text("Up") }
                    }
                    TextButton(onClick = { commit(stations.filterIndexed { idx, _ -> idx != i }) }) {
                        Text("Remove", color = MaterialTheme.colorScheme.error)
                    }
                }
            }
        }

        if (stations.size < RadioStation.MAX) {
            Row(
                Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                OutlinedTextField(
                    value = query,
                    onValueChange = { query = it },
                    placeholder = { Text("Search stations (e.g. SomaFM, Jazz)") },
                    singleLine = true,
                    shape = RectangleShape,
                    modifier = Modifier.weight(1f),
                )
                TextButton(
                    enabled = query.isNotBlank() && !searching,
                    onClick = { runSearch(query, byTag = false) },
                ) { Text(if (searching) "..." else "Search") }
            }

            @OptIn(ExperimentalLayoutApi::class)
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                RADIO_GENRES.forEach { genre ->
                    Box(
                        Modifier
                            .border(1.dp, MaterialTheme.colorScheme.outlineVariant, RectangleShape)
                            .clickable(enabled = !searching) {
                                query = genre
                                runSearch(genre.lowercase(), byTag = true)
                            }
                            .padding(horizontal = 10.dp, vertical = 5.dp),
                    ) {
                        Text(genre, style = MaterialTheme.typography.labelMedium)
                    }
                }
            }

            if (searchNote.isNotEmpty()) {
                Text(searchNote, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }

            results.forEach { hit ->
                val already = stations.any { it.url.equals(hit.url, ignoreCase = true) }
                Row(
                    Modifier
                        .fillMaxWidth()
                        .border(1.dp, MaterialTheme.colorScheme.outlineVariant, RectangleShape)
                        .padding(horizontal = 12.dp, vertical = 6.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Column(Modifier.weight(1f)) {
                        Text(hit.name, style = MaterialTheme.typography.bodyMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Text(
                            hit.genre.ifEmpty { "MP3 / AAC" },
                            style = MaterialTheme.typography.labelSmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                    TextButton(
                        enabled = !already && stations.size < RadioStation.MAX,
                        onClick = { commit(stations + hit) },
                    ) { Text(if (already) "Saved" else "Add") }
                }
            }

            Row(
                Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                TextButton(onClick = {
                    showCustom = !showCustom
                    customErr = ""
                }) { Text(if (showCustom) "Hide custom URL" else "Add custom stream URL") }
                if (stations.isEmpty()) {
                    TextButton(onClick = { commit(RadioStation.DEFAULTS) }) {
                        Text("Restore defaults", color = accent)
                    }
                }
            }

            if (showCustom) {
                Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedTextField(
                        value = customName,
                        onValueChange = { customName = Link.clipUtf8(it, 23) },
                        placeholder = { Text("Station name (max 23 bytes)") },
                        singleLine = true,
                        shape = RectangleShape,
                        modifier = Modifier.fillMaxWidth(),
                    )
                    OutlinedTextField(
                        value = customGenre,
                        onValueChange = { customGenre = Link.clipUtf8(it, 15) },
                        placeholder = { Text("Genre (optional, max 15 bytes)") },
                        singleLine = true,
                        shape = RectangleShape,
                        modifier = Modifier.fillMaxWidth(),
                    )
                    OutlinedTextField(
                        value = customUrl,
                        onValueChange = {
                            customUrl = it
                            customErr = ""
                        },
                        placeholder = { Text("https://... (direct MP3/AAC stream, <= 127 bytes)") },
                        singleLine = true,
                        shape = RectangleShape,
                        modifier = Modifier.fillMaxWidth(),
                    )
                    if (customErr.isNotEmpty()) {
                        Text(customErr, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
                    }
                    TextButton(
                        onClick = {
                            val u = customUrl.trim()
                            if (!RadioStation.isValidUrl(u)) {
                                customErr = "Enter a valid http:// or https:// URL without spaces (10 to 127 bytes)."
                            } else if (RadioStation.isPlaylistUrl(u)) {
                                customErr = "Playlist URLs (.m3u, .m3u8, .pls) are not supported; use a direct stream URL."
                            } else if (stations.any { it.url.equals(u, ignoreCase = true) }) {
                                customErr = "That stream is already saved."
                            } else {
                                val st = RadioStation(
                                    name = Link.clipUtf8(customName.trim().ifEmpty { "Custom" }, 23),
                                    genre = Link.clipUtf8(customGenre.trim(), 15),
                                    url = u,
                                )
                                commit(stations + st)
                                customName = ""
                                customGenre = ""
                                customUrl = ""
                                customErr = ""
                                showCustom = false
                            }
                        },
                    ) { Text("Save station") }
                }
            }
        }
    }
}

private fun searchRadioBrowser(query: String, byTag: Boolean): List<RadioStation>? = try {
    val enc = URLEncoder.encode(query, "UTF-8")
    val param = if (byTag) "tag=$enc" else "name=$enc"
    val url = "https://de1.api.radio-browser.info/json/stations/search?$param&hidebroken=true&order=votes&reverse=true&limit=25"
    val conn = URL(url).openConnection() as HttpURLConnection
    try {
        conn.connectTimeout = 10_000
        conn.readTimeout = 10_000
        conn.setRequestProperty("User-Agent", "OrbitCompanion/1.0")
        if (conn.responseCode != 200) null
        else {
            val seen = mutableSetOf<String>()
            val hits = mutableListOf<RadioStation>()
            // Stream-parse JSON so huge favicon/tag fields never cause mid-JSON truncation failures.
            val capped = object : java.io.FilterInputStream(conn.inputStream) {
                private var readTotal = 0
                private val limit = 512 * 1024
                override fun read(): Int {
                    if (readTotal >= limit) return -1
                    val b = super.read()
                    if (b >= 0) readTotal++
                    return b
                }
                override fun read(b: ByteArray, off: Int, len: Int): Int {
                    val left = limit - readTotal
                    if (left <= 0) return -1
                    val n = super.read(b, off, minOf(len, left))
                    if (n > 0) readTotal += n
                    return n
                }
            }
            JsonReader(capped.bufferedReader(Charsets.UTF_8)).use { reader ->
                reader.beginArray()
                while (reader.hasNext() && hits.size < 6) {
                    var name = ""
                    var codec = ""
                    var hls = 0
                    var tags = ""
                    var urlResolved = ""
                    var urlRaw = ""
                    reader.beginObject()
                    while (reader.hasNext()) {
                        when (reader.nextName()) {
                            "name" -> name = if (reader.peek() == JsonToken.NULL) { reader.nextNull(); "" } else reader.nextString().trim()
                            "codec" -> codec = if (reader.peek() == JsonToken.NULL) { reader.nextNull(); "" } else reader.nextString().trim()
                            "hls" -> hls = if (reader.peek() == JsonToken.NULL) { reader.nextNull(); 0 } else reader.nextInt()
                            "tags" -> tags = if (reader.peek() == JsonToken.NULL) { reader.nextNull(); "" } else reader.nextString()
                            "url_resolved" -> urlResolved = if (reader.peek() == JsonToken.NULL) { reader.nextNull(); "" } else reader.nextString().trim()
                            "url" -> urlRaw = if (reader.peek() == JsonToken.NULL) { reader.nextNull(); "" } else reader.nextString().trim()
                            else -> reader.skipValue()
                        }
                    }
                    reader.endObject()

                    val pickUrl = urlResolved.ifEmpty { urlRaw }
                    if (name.isEmpty() || !RadioStation.isCompatibleStream(pickUrl, codec, hls)) continue
                    if (!seen.add(pickUrl.lowercase())) continue
                    val firstTag = tags.split(',').firstOrNull { it.isNotBlank() }?.trim().orEmpty()
                        .replaceFirstChar { if (it.isLowerCase()) it.titlecase() else it.toString() }
                    hits += RadioStation(
                        name = Link.clipUtf8(name, 23),
                        genre = Link.clipUtf8(firstTag.ifEmpty { codec.uppercase() }, 15),
                        url = pickUrl,
                    )
                }
            }
            hits
        }
    } finally {
        conn.disconnect()
    }
} catch (_: Exception) {
    null
}
