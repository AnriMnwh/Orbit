package com.anari.orbit

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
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
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.RectangleShape
import androidx.compose.ui.text.style.TextDecoration
import androidx.compose.ui.unit.dp
import com.anari.orbit.link.CustomFaceItem
import com.anari.orbit.link.NoteItem
import com.anari.orbit.link.WatchConfig
import com.anari.orbit.link.WebhookItem
import kotlinx.coroutines.flow.update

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

@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun CustomFacesBuilder(watch: WatchState) {
    val canSync = watch.connected && "cfaces" in watch.caps
    var expanded by remember { mutableStateOf(false) }
    var list by remember { mutableStateOf(watch.customFaces) }
    LaunchedEffect(watch.customFaces) {
        if (watch.customFaces.isNotEmpty()) list = watch.customFaces
    }

    Column(Modifier.padding(horizontal = 16.dp, vertical = 10.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        Text(
            "Build up to 6 watch faces for the Custom slot right from your phone over Bluetooth.",
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        if (!canSync) {
            Text(
                if (watch.connected) "Update watch firmware to v2.1.0 to edit custom faces over Bluetooth."
                else "Connect your watch to edit custom watch faces.",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            return
        }
        TextButton(onClick = { expanded = !expanded }) {
            Text(if (expanded) "Hide custom face builder" else "Edit ${list.size.coerceAtLeast(1)} custom faces")
        }
        if (!expanded) return

        val bgPresets = listOf("#000000", "#141414", "#0A1424", "#180A14", "#0E0704", "#071810")
        list.forEachIndexed { idx, face ->
            if (idx > 0) HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                Text("Custom face ${idx + 1}", style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary)
                if (list.size > 1) {
                    TextButton(onClick = { list = list.filterIndexed { i, _ -> i != idx } }) {
                        Text("Remove", color = MaterialTheme.colorScheme.error)
                    }
                }
            }
            OutlinedTextField(
                value = face.name,
                onValueChange = { v -> list = list.toMutableList().also { it[idx] = face.copy(name = v.take(15)) } },
                modifier = Modifier.fillMaxWidth(),
                shape = RectangleShape,
                singleLine = true,
                label = { Text("Name") },
            )
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                CustomFaceItem.LAYOUTS.forEachIndexed { sIdx, sName ->
                    val on = face.style == sIdx
                    Box(
                        Modifier
                            .background(if (on) MaterialTheme.colorScheme.primary else Color.Transparent, RectangleShape)
                            .border(2.dp, if (on) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outlineVariant, RectangleShape)
                            .clickable { list = list.toMutableList().also { it[idx] = face.copy(style = sIdx) } }
                            .padding(horizontal = 12.dp, vertical = 6.dp),
                    ) {
                        Text(sName, style = MaterialTheme.typography.labelMedium, color = if (on) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSurface)
                    }
                }
            }
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Brand.Accents.forEachIndexed { aIdx, (swatch, _) ->
                    Box(
                        Modifier
                            .size(34.dp)
                            .background(swatch, RectangleShape)
                            .then(if (face.accent == aIdx) Modifier.border(3.dp, MaterialTheme.colorScheme.onSurface, RectangleShape) else Modifier)
                            .clickable { list = list.toMutableList().also { it[idx] = face.copy(accent = aIdx) } },
                    )
                }
            }
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                bgPresets.forEach { hex ->
                    val col = Color(android.graphics.Color.parseColor(hex))
                    Box(
                        Modifier
                            .size(30.dp)
                            .background(col, RectangleShape)
                            .border(if (face.bgHex.equals(hex, ignoreCase = true)) 2.dp else 1.dp, if (face.bgHex.equals(hex, ignoreCase = true)) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outlineVariant, RectangleShape)
                            .clickable { list = list.toMutableList().also { it[idx] = face.copy(bgHex = hex) } },
                    )
                }
            }
            SwitchLine("Show date", "", face.showDate) { v ->
                list = list.toMutableList().also { it[idx] = face.copy(showDate = v) }
            }
            SwitchLine("Show stats", "", face.showComps) { v ->
                list = list.toMutableList().also { it[idx] = face.copy(showComps = v) }
            }
        }

        Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            MetroButton(
                text = "Add face",
                primary = false,
                enabled = list.size < 6,
                onClick = {
                    list = list + CustomFaceItem(
                        name = "Face ${list.size + 1}",
                        style = 0,
                        accent = list.size % WatchConfig.ACCENTS.size,
                    )
                },
            )
            MetroButton(
                text = "Save to watch",
                primary = true,
                enabled = list.isNotEmpty(),
                onClick = { Hub.service?.saveCustomFaces(list) },
            )
        }
    }
}
