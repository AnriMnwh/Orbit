package com.anari.orbit

import android.content.Intent
import android.graphics.Paint
import android.graphics.Typeface
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.RectangleShape
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import com.anari.orbit.link.CustomFaceItem
import com.anari.orbit.link.WatchConfig
import kotlinx.coroutines.delay
import org.json.JSONObject
import java.time.LocalDateTime
import java.time.format.DateTimeFormatter
import java.util.Locale
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.math.sqrt

private enum class StudioTab(val label: String) {
    Style("style"),
    Backdrop("backdrop"),
    Layers("layers"),
    Templates("templates"),
}

private enum class DragLayer(val label: String) {
    Clock("Clock"),
    Date("Date"),
    Stats("Stats"),
}

private val SEG7 = intArrayOf(0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F)
private val DOT5X7 = arrayOf(
    intArrayOf(0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E),
    intArrayOf(0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E),
    intArrayOf(0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F),
    intArrayOf(0x0E, 0x11, 0x01, 0x06, 0x01, 0x11, 0x0E),
    intArrayOf(0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02),
    intArrayOf(0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E),
    intArrayOf(0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E),
    intArrayOf(0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08),
    intArrayOf(0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E),
    intArrayOf(0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C),
)

internal fun faceAccentColor(face: CustomFaceItem): Color {
    if (face.accentHex.length == 7 && face.accentHex.startsWith("#")) {
        runCatching { return Color(android.graphics.Color.parseColor(face.accentHex)) }
    }
    return Brand.Accents.getOrElse(face.accent) { Brand.Accents[0] }.first
}

internal fun faceBgColor(face: CustomFaceItem): Color = runCatching {
    Color(android.graphics.Color.parseColor(CustomFaceItem.sanitizeHex(face.bgHex, "#000000")))
}.getOrDefault(Color.Black)

private fun isLightColor(c: Color): Boolean {
    val lum = c.red * 299f + c.green * 587f + c.blue * 114f
    return lum > 620f
}

/**
 * Full-screen Orbit Face Studio for designing custom watch faces with direct canvas
 * dragging, 9 clock styles, backdrop FX, curved rim text, templates, and live BLE preview.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun FaceStudioDialog(
    slot: Int,
    initial: CustomFaceItem,
    canLive: Boolean,
    clock24: Boolean,
    onDismiss: () -> Unit,
    onSave: (CustomFaceItem, Boolean) -> Unit,
    onRemove: (() -> Unit)?,
) {
    val context = LocalContext.current
    var draft by remember(slot) { mutableStateOf(initial) }
    var tab by remember { mutableStateOf(StudioTab.Style) }
    var dragLayer by remember { mutableStateOf(DragLayer.Clock) }
    var liveOn by remember { mutableStateOf(false) }
    var dragging by remember { mutableStateOf(false) }
    var rawDragX by remember { mutableStateOf(0f) }
    var rawDragY by remember { mutableStateOf(0f) }
    var now by remember { mutableStateOf(LocalDateTime.now()) }
    var importOpen by remember { mutableStateOf(false) }
    var accentHexInput by remember(slot) { mutableStateOf(initial.accentHex) }
    var bgHexInput by remember(slot) { mutableStateOf(initial.bgHex) }

    fun closeStudio() {
        if (liveOn) Hub.service?.cancelCustomFacePreview()
        onDismiss()
    }

    LaunchedEffect(Unit) {
        while (true) {
            now = LocalDateTime.now()
            delay(1000L)
        }
    }

    // Live BLE preview: debounced push to watch RAM without wearing NVS flash.
    LaunchedEffect(draft, liveOn) {
        if (!canLive) return@LaunchedEffect
        if (!liveOn) {
            Hub.service?.cancelCustomFacePreview()
            return@LaunchedEffect
        }
        delay(160L)
        Hub.service?.previewCustomFace(slot, draft)
    }

    val latestDraft by rememberUpdatedState(draft)
    val latestLayer by rememberUpdatedState(dragLayer)

    Dialog(
        onDismissRequest = ::closeStudio,
        properties = DialogProperties(usePlatformDefaultWidth = false, decorFitsSystemWindows = false),
    ) {
        Surface(
            modifier = Modifier.fillMaxSize(),
            color = MaterialTheme.colorScheme.background,
        ) {
            Column(
                Modifier
                    .fillMaxSize()
                    .statusBarsPadding()
                    .navigationBarsPadding()
                    .imePadding(),
            ) {
                // Top action bar
                Row(
                    Modifier
                        .fillMaxWidth()
                        .padding(horizontal = 12.dp, vertical = 8.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.SpaceBetween,
                ) {
                    TextButton(onClick = ::closeStudio) { Text("Close") }
                    Text(
                        draft.name.ifBlank { "Face ${slot + 1}" },
                        style = MaterialTheme.typography.titleMedium,
                        fontWeight = FontWeight.SemiBold,
                    )
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                        if (canLive) {
                            Box(
                                Modifier
                                    .background(
                                        if (liveOn) MaterialTheme.colorScheme.primary else Color.Transparent,
                                        RectangleShape,
                                    )
                                    .border(
                                        2.dp,
                                        if (liveOn) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outlineVariant,
                                        RectangleShape,
                                    )
                                    .clickable { liveOn = !liveOn }
                                    .padding(horizontal = 10.dp, vertical = 6.dp),
                            ) {
                                Text(
                                    if (liveOn) "Live on" else "Live",
                                    style = MaterialTheme.typography.labelMedium,
                                    color = if (liveOn) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSurface,
                                )
                            }
                        }
                        MetroButton("Save", primary = true, onClick = { onSave(draft, true) })
                    }
                }

                // Interactive 466x466 circular watch canvas
                Box(
                    Modifier
                        .fillMaxWidth()
                        .padding(vertical = 8.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    CustomFaceCanvas(
                        face = draft,
                        clock24 = clock24,
                        now = now,
                        showGuides = dragging,
                        modifier = Modifier
                            .size(252.dp)
                            .clip(CircleShape)
                            .pointerInput(Unit) {
                                detectDragGestures(
                                    onDragStart = {
                                        dragging = true
                                        val cur = latestDraft
                                        when (latestLayer) {
                                            DragLayer.Clock -> { rawDragX = cur.clockX.toFloat(); rawDragY = cur.clockY.toFloat() }
                                            DragLayer.Date -> { rawDragX = cur.dateX.toFloat(); rawDragY = cur.dateY.toFloat() }
                                            DragLayer.Stats -> { rawDragX = 0f; rawDragY = cur.compY.toFloat() }
                                        }
                                    },
                                    onDragEnd = { dragging = false },
                                    onDragCancel = { dragging = false },
                                    onDrag = { change, dragAmount ->
                                        change.consume()
                                        val pxScale = 466f / size.width.toFloat().coerceAtLeast(1f)
                                        rawDragX += dragAmount.x * pxScale
                                        rawDragY += dragAmount.y * pxScale
                                        val cur = latestDraft
                                        draft = when (latestLayer) {
                                            DragLayer.Clock -> {
                                                rawDragX = rawDragX.coerceIn(-60f, 60f)
                                                rawDragY = rawDragY.coerceIn(-70f, 70f)
                                                cur.copy(clockX = snapZero(rawDragX.roundToInt()), clockY = snapZero(rawDragY.roundToInt()))
                                            }
                                            DragLayer.Date -> {
                                                rawDragX = rawDragX.coerceIn(-60f, 60f)
                                                rawDragY = rawDragY.coerceIn(-80f, 80f)
                                                cur.copy(dateX = snapZero(rawDragX.roundToInt()), dateY = snapZero(rawDragY.roundToInt()))
                                            }
                                            DragLayer.Stats -> {
                                                rawDragY = rawDragY.coerceIn(-80f, 45f)
                                                cur.copy(compY = snapZero(rawDragY.roundToInt()))
                                            }
                                        }
                                    },
                                )
                            },
                    )
                }

                // Drag target switcher + center reset
                Row(
                    Modifier
                        .fillMaxWidth()
                        .padding(horizontal = 16.dp, vertical = 4.dp),
                    horizontalArrangement = Arrangement.Center,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        "Drag:",
                        style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.padding(end = 8.dp),
                    )
                    DragLayer.entries.forEach { layer ->
                        val active = dragLayer == layer
                        Box(
                            Modifier
                                .padding(end = 6.dp)
                                .background(if (active) MaterialTheme.colorScheme.primary else Color.Transparent, RectangleShape)
                                .border(
                                    1.5.dp,
                                    if (active) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outlineVariant,
                                    RectangleShape,
                                )
                                .clickable { dragLayer = layer }
                                .padding(horizontal = 10.dp, vertical = 4.dp),
                        ) {
                            Text(
                                layer.label,
                                style = MaterialTheme.typography.labelMedium,
                                color = if (active) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSurface,
                            )
                        }
                    }
                    TextButton(onClick = {
                        draft = draft.copy(clockX = 0, clockY = 0, dateX = 0, dateY = 0, compY = 0)
                    }) {
                        Text("Center")
                    }
                }

                // Metro lowercase pivot tabs
                Row(
                    Modifier
                        .fillMaxWidth()
                        .horizontalScroll(rememberScrollState())
                        .padding(horizontal = 16.dp, vertical = 4.dp),
                    horizontalArrangement = Arrangement.spacedBy(20.dp),
                ) {
                    StudioTab.entries.forEach { t ->
                        val on = tab == t
                        Column(
                            Modifier
                                .clickable { tab = t }
                                .padding(vertical = 4.dp),
                        ) {
                            Text(
                                t.label,
                                style = MaterialTheme.typography.headlineSmall,
                                color = MaterialTheme.colorScheme.onSurface.copy(alpha = if (on) 1f else 0.38f),
                            )
                            Spacer(Modifier.height(3.dp))
                            Box(
                                Modifier
                                    .size(width = 36.dp, height = 3.dp)
                                    .background(if (on) MaterialTheme.colorScheme.primary else Color.Transparent),
                            )
                        }
                    }
                }
                HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)

                // Tab contents
                Column(
                    Modifier
                        .weight(1f)
                        .verticalScroll(rememberScrollState())
                        .padding(horizontal = 16.dp, vertical = 12.dp),
                    verticalArrangement = Arrangement.spacedBy(14.dp),
                ) {
                    when (tab) {
                        StudioTab.Style -> {
                            Text("Clock style", style = MaterialTheme.typography.bodyLarge)
                            FlowRow(
                                horizontalArrangement = Arrangement.spacedBy(6.dp),
                                verticalArrangement = Arrangement.spacedBy(6.dp),
                            ) {
                                CustomFaceItem.LAYOUTS.forEachIndexed { idx, label ->
                                    ChoiceChip(label = label, selected = draft.style == idx) {
                                        draft = draft.copy(style = idx)
                                    }
                                }
                            }

                            Text("Accent colour", style = MaterialTheme.typography.bodyLarge)
                            FlowRow(
                                horizontalArrangement = Arrangement.spacedBy(8.dp),
                                verticalArrangement = Arrangement.spacedBy(8.dp),
                            ) {
                                Brand.Accents.forEachIndexed { idx, (swatch, _) ->
                                    val chosen = draft.accentHex.isEmpty() && draft.accent == idx
                                    Box(
                                        Modifier
                                            .size(40.dp)
                                            .background(swatch, RectangleShape)
                                            .then(
                                                if (chosen) Modifier.border(3.dp, MaterialTheme.colorScheme.onSurface, RectangleShape)
                                                else Modifier,
                                            )
                                            .clickable {
                                                accentHexInput = ""
                                                draft = draft.copy(accent = idx, accentHex = "")
                                            },
                                    )
                                }
                            }

                            val accentBad = accentHexInput.isNotEmpty() && CustomFaceItem.sanitizeHex(accentHexInput, "").isEmpty()
                            OutlinedTextField(
                                value = accentHexInput,
                                onValueChange = { raw ->
                                    accentHexInput = raw.take(7)
                                    val clean = CustomFaceItem.sanitizeHex(accentHexInput, "")
                                    if (clean.isNotEmpty() || accentHexInput.isEmpty()) {
                                        draft = draft.copy(accentHex = clean)
                                    }
                                },
                                isError = accentBad,
                                supportingText = if (accentBad) ({ Text("Enter 6 hex digits, e.g. #00FF88") }) else null,
                                modifier = Modifier.fillMaxWidth(),
                                shape = RectangleShape,
                                singleLine = true,
                                label = { Text("Custom accent hex (optional)") },
                            )

                            if (draft.style in setOf(4, 5, 7)) {
                                Column {
                                    Text("Clock scale: ${draft.clockScale}%", style = MaterialTheme.typography.bodyLarge)
                                    @Suppress("DEPRECATION")
                                    Slider(
                                        value = draft.clockScale.toFloat(),
                                        onValueChange = { draft = draft.copy(clockScale = it.roundToInt().coerceIn(70, 120)) },
                                        valueRange = 70f..120f,
                                    )
                                }
                            }

                            SwitchLine("Seconds indicator", "Live seconds bar, digits, or blink on supported clocks.", draft.showSec) {
                                draft = draft.copy(showSec = it)
                            }
                        }

                        StudioTab.Backdrop -> {
                            Text("Background colour", style = MaterialTheme.typography.bodyLarge)
                            val bgPresets = listOf("#000000", "#141414", "#0A1424", "#180A14", "#0E0704", "#040A04", "#0C1118", "#FFFFFF")
                            FlowRow(
                                horizontalArrangement = Arrangement.spacedBy(8.dp),
                                verticalArrangement = Arrangement.spacedBy(8.dp),
                            ) {
                                bgPresets.forEach { hex ->
                                    val col = Color(android.graphics.Color.parseColor(hex))
                                    val chosen = draft.photoIdx == 0 && draft.bgHex.equals(hex, ignoreCase = true)
                                    Box(
                                        Modifier
                                            .size(38.dp)
                                            .background(col, RectangleShape)
                                            .border(
                                                if (chosen) 3.dp else 1.dp,
                                                if (chosen) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outlineVariant,
                                                RectangleShape,
                                            )
                                            .clickable {
                                                bgHexInput = hex
                                                draft = draft.copy(bgHex = hex, photoIdx = 0)
                                            },
                                    )
                                }
                            }

                            val bgBad = bgHexInput.isNotEmpty() && CustomFaceItem.sanitizeHex(bgHexInput, "").isEmpty()
                            OutlinedTextField(
                                value = bgHexInput,
                                onValueChange = { raw ->
                                    bgHexInput = raw.take(7)
                                    val clean = CustomFaceItem.sanitizeHex(bgHexInput, "")
                                    if (clean.isNotEmpty()) draft = draft.copy(bgHex = clean, photoIdx = 0)
                                },
                                isError = bgBad,
                                supportingText = if (bgBad) ({ Text("Enter 6 hex digits, e.g. #050208") }) else null,
                                modifier = Modifier.fillMaxWidth(),
                                shape = RectangleShape,
                                singleLine = true,
                                label = { Text("Custom background hex") },
                            )

                            Text("Backdrop effect", style = MaterialTheme.typography.bodyLarge)
                            FlowRow(
                                horizontalArrangement = Arrangement.spacedBy(6.dp),
                                verticalArrangement = Arrangement.spacedBy(6.dp),
                            ) {
                                CustomFaceItem.FX_NAMES.forEachIndexed { idx, label ->
                                    ChoiceChip(label = label, selected = draft.fx == idx) {
                                        draft = draft.copy(fx = idx)
                                    }
                                }
                            }

                            Text("Photo slot (0 = colour background)", style = MaterialTheme.typography.bodyLarge)
                            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                                MetroButton("-", primary = false, enabled = draft.photoIdx > 0, onClick = {
                                    draft = draft.copy(photoIdx = (draft.photoIdx - 1).coerceAtLeast(0))
                                })
                                Text(
                                    if (draft.photoIdx == 0) "Off" else "Photo #${draft.photoIdx}",
                                    style = MaterialTheme.typography.titleMedium,
                                )
                                MetroButton("+", primary = false, enabled = draft.photoIdx < 60, onClick = {
                                    draft = draft.copy(photoIdx = (draft.photoIdx + 1).coerceAtMost(60))
                                })
                            }
                        }

                        StudioTab.Layers -> {
                            OutlinedTextField(
                                value = draft.name,
                                onValueChange = { draft = draft.copy(name = it.take(15)) },
                                modifier = Modifier.fillMaxWidth(),
                                shape = RectangleShape,
                                singleLine = true,
                                label = { Text("Face name") },
                            )

                            SwitchLine("Show date", "", draft.showDate) {
                                draft = draft.copy(showDate = it)
                            }
                            SwitchLine("Show stats", "Shows your left and right complications.", draft.showComps) {
                                draft = draft.copy(showComps = it)
                            }

                            Text("Curved bezel text", style = MaterialTheme.typography.bodyLarge)
                            FlowRow(
                                horizontalArrangement = Arrangement.spacedBy(6.dp),
                                verticalArrangement = Arrangement.spacedBy(6.dp),
                            ) {
                                CustomFaceItem.RIM_BINDS.forEachIndexed { idx, label ->
                                    ChoiceChip(label = label, selected = draft.rimBind == idx) {
                                        draft = draft.copy(rimBind = idx)
                                    }
                                }
                            }

                            if (draft.rimBind == 5) {
                                OutlinedTextField(
                                    value = draft.rimText,
                                    onValueChange = { draft = draft.copy(rimText = it.take(23)) },
                                    modifier = Modifier.fillMaxWidth(),
                                    shape = RectangleShape,
                                    singleLine = true,
                                    label = { Text("Custom bezel text (max 23 chars)") },
                                )
                            }

                            if (onRemove != null) {
                                TextButton(onClick = onRemove) {
                                    Text("Delete this custom face", color = MaterialTheme.colorScheme.error)
                                }
                            }
                        }

                        StudioTab.Templates -> {
                            Text("Starter templates", style = MaterialTheme.typography.bodyLarge)
                            FlowRow(
                                horizontalArrangement = Arrangement.spacedBy(12.dp),
                                verticalArrangement = Arrangement.spacedBy(12.dp),
                            ) {
                                CustomFaceItem.TEMPLATES.forEach { tpl ->
                                    Column(
                                        horizontalAlignment = Alignment.CenterHorizontally,
                                        verticalArrangement = Arrangement.spacedBy(4.dp),
                                        modifier = Modifier.clickable {
                                            draft = tpl
                                            accentHexInput = tpl.accentHex
                                            bgHexInput = tpl.bgHex
                                        },
                                    ) {
                                        CustomFaceCanvas(
                                            face = tpl,
                                            clock24 = clock24,
                                            now = now,
                                            showGuides = false,
                                            modifier = Modifier
                                                .size(92.dp)
                                                .clip(CircleShape),
                                        )
                                        Text(tpl.name, style = MaterialTheme.typography.labelMedium)
                                    }
                                }
                            }

                            HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                            Text("Share or import", style = MaterialTheme.typography.bodyLarge)
                            Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                                MetroButton("Share JSON", primary = false, onClick = {
                                    val send = Intent(Intent.ACTION_SEND).apply {
                                        type = "text/plain"
                                        putExtra(Intent.EXTRA_SUBJECT, "${draft.name}.orbitface.json")
                                        putExtra(Intent.EXTRA_TEXT, draft.toShareJson())
                                    }
                                    context.startActivity(Intent.createChooser(send, "Share Orbit face"))
                                })
                                MetroButton("Import JSON", primary = false, onClick = { importOpen = true })
                            }
                        }
                    }
                    Spacer(Modifier.height(16.dp))
                }
            }
        }
    }

    if (importOpen) {
        var text by remember { mutableStateOf("") }
        var err by remember { mutableStateOf("") }
        AlertDialog(
            onDismissRequest = { importOpen = false },
            shape = RectangleShape,
            title = { Text("Import face JSON") },
            text = {
                Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedTextField(
                        value = text,
                        onValueChange = { text = it; err = "" },
                        modifier = Modifier.fillMaxWidth().height(140.dp),
                        shape = RectangleShape,
                        label = { Text("Paste .orbitface JSON") },
                    )
                    if (err.isNotEmpty()) {
                        Text(err, color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall)
                    }
                }
            },
            confirmButton = {
                MetroButton("Import", primary = true, onClick = {
                    runCatching { CustomFaceItem.fromWireJson(JSONObject(text.trim())) }
                        .onSuccess {
                            draft = it
                            accentHexInput = it.accentHex
                            bgHexInput = it.bgHex
                            importOpen = false
                        }
                        .onFailure { err = "Invalid face JSON" }
                })
            },
            dismissButton = { TextButton(onClick = { importOpen = false }) { Text("Cancel") } },
        )
    }
}

private fun snapZero(v: Int): Int = if (abs(v) <= 6) 0 else v

@Composable
private fun ChoiceChip(label: String, selected: Boolean, onClick: () -> Unit) {
    Box(
        Modifier
            .background(if (selected) MaterialTheme.colorScheme.primary else Color.Transparent, RectangleShape)
            .border(
                2.dp,
                if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outlineVariant,
                RectangleShape,
            )
            .clickable(onClick = onClick)
            .padding(horizontal = 12.dp, vertical = 7.dp),
    ) {
        Text(
            label,
            style = MaterialTheme.typography.labelMedium,
            color = if (selected) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSurface,
        )
    }
}

/**
 * Faithful circular 466x466-coordinate preview of a [CustomFaceItem], matching all 9 watch
 * clock styles, backdrop FX, curved bezel rim text, date, and stat complications.
 */
@Composable
internal fun CustomFaceCanvas(
    face: CustomFaceItem,
    clock24: Boolean,
    now: LocalDateTime = LocalDateTime.now(),
    showGuides: Boolean = false,
    activeBorder: Boolean = false,
    modifier: Modifier = Modifier,
) {
    val acc = faceAccentColor(face)
    val bg = faceBgColor(face)
    val fg = if (face.photoIdx > 0 || !isLightColor(bg)) Color.White else Color.Black
    val dim = fg.copy(alpha = 0.65f)
    val borderCol = if (activeBorder) acc else MaterialTheme.colorScheme.outlineVariant

    Box(
        modifier
            .background(bg, CircleShape)
            .border(if (activeBorder) 3.dp else 1.5.dp, borderCol, CircleShape),
    ) {
        Canvas(Modifier.fillMaxSize()) {
            val s = size.width / 466f
            val cx0 = size.width / 2f
            val cy0 = size.height / 2f

            // Photo placeholder subtle tint if photoIdx > 0
            if (face.photoIdx > 0) {
                drawCircle(Color(0xFF1A2230), radius = size.width * 0.5f, center = Offset(cx0, cy0))
            }

            // Backdrop FX
            val darkBg = face.photoIdx > 0 || !isLightColor(bg)
            drawBackdropFx(face.fx, acc, now.second, s, darkBg)

            // Curved bezel rim text
            if (face.rimBind != 0) {
                val rimStr = when (face.rimBind) {
                    1 -> now.format(DateTimeFormatter.ofPattern("EEE  MMM d", Locale.US)).uppercase()
                    2 -> "BATTERY 84%"
                    3 -> "6420 STEPS"
                    4 -> "19° CLEAR"
                    5 -> face.rimText.ifBlank { "ORBIT" }
                    else -> ""
                }
                if (rimStr.isNotEmpty()) {
                    drawCurvedRimText(rimStr, acc, s)
                }
            }

            val hour24 = now.hour
            val hour = if (clock24) hour24 else (if (hour24 % 12 == 0) 12 else hour24 % 12)
            val minute = now.minute
            val second = now.second
            val d0 = if (clock24 || hour >= 10) hour / 10 else -1
            val d1 = hour % 10
            val d2 = minute / 10
            val d3 = minute % 10

            val sc = (face.clockScale.coerceIn(70, 130)) / 100f
            val clkX = cx0 + face.clockX * s
            val clkY = cy0 + face.clockY * s
            val dateStr = now.format(DateTimeFormatter.ofPattern("EEE, MMM d", Locale.US)).lowercase()

            when (face.style) {
                2 -> { // Analog
                    drawAnalogDial(acc, fg, hour, minute, second, s, minimal = false)
                    if (face.showDate) drawCenteredText(dateStr, cx0 + face.dateX * s, cy0 + (108 + face.dateY) * s, 16f * s, dim)
                }
                3 -> { // Minimal
                    drawAnalogDial(acc, fg, hour, minute, second, s, minimal = true)
                    if (face.showDate) drawCenteredText(dateStr, cx0 + face.dateX * s, cy0 + (92 + face.dateY) * s, 16f * s, fg)
                }
                4 -> { // LCD 7-seg
                    drawLcdClock(clkX, clkY, s * sc, d0, d1, d2, d3, second, face.showSec, acc, fg)
                    if (face.showDate) drawCenteredText(dateStr, cx0 + face.dateX * s, cy0 + (-92 + face.dateY) * s, 20f * s, acc)
                    if (face.showComps) drawStatComps(cx0, cy0 + (104 + face.compY) * s, s, acc, fg)
                }
                5 -> { // Neon
                    drawNeonClock(clkX, clkY, s * sc, d0, d1, d2, d3, second, face.showSec, acc)
                    if (face.showDate) drawCenteredText(dateStr, cx0 + face.dateX * s, cy0 + (-92 + face.dateY) * s, 20f * s, acc)
                    if (face.showComps) drawStatComps(cx0, cy0 + (104 + face.compY) * s, s, acc, fg)
                }
                6 -> { // Flip
                    val hStr = if (clock24) "%02d".format(hour) else "%d".format(hour)
                    val mStr = "%02d".format(minute)
                    drawFlipClock(clkX, clkY, s, hStr, mStr, acc, fg, bg)
                    if (face.showDate) drawCenteredText(dateStr, cx0 + face.dateX * s, cy0 + (-104 + face.dateY) * s, 20f * s, acc)
                    if (face.showComps) drawStatComps(cx0, cy0 + (102 + face.compY) * s, s, acc, fg)
                }
                7 -> { // Dot Matrix
                    drawDotClock(clkX, clkY, s * sc, d0, d1, d2, d3, second, face.showSec, acc, fg)
                    if (face.showDate) drawCenteredText(dateStr, cx0 + face.dateX * s, cy0 + (-92 + face.dateY) * s, 20f * s, acc)
                    if (face.showComps) drawStatComps(cx0, cy0 + (104 + face.compY) * s, s, acc, fg)
                }
                8 -> { // Comet
                    drawCometArc(second, acc, s, darkBg)
                    val tStr = if (clock24) "%02d:%02d".format(hour, minute) else "%d:%02d".format(hour, minute)
                    drawCenteredText(tStr, clkX, clkY - 8f * s, 84f * s, fg, light = true)
                    if (face.showDate) drawCenteredText(dateStr, cx0 + face.dateX * s, cy0 + (-88 + face.dateY) * s, 20f * s, acc)
                    if (face.showComps) drawStatComps(cx0, cy0 + (92 + face.compY) * s, s, acc, fg)
                }
                1 -> { // Compact
                    val tStr = if (clock24) "%02d:%02d".format(hour, minute) else "%d:%02d".format(hour, minute)
                    val yOff = if (face.showComps) -34f else 0f
                    drawCenteredText(tStr, clkX, clkY + yOff * s, 84f * s, fg, light = true)
                    if (face.showDate) drawCenteredText(dateStr, cx0 + face.dateX * s, (72 + face.dateY) * s, 20f * s, acc)
                    if (face.showComps) drawStatComps(cx0, cy0 + (78 + face.compY) * s, s, acc, fg)
                }
                else -> { // Digital (Stacked)
                    val hStr = if (clock24) "%02d".format(hour) else "%d".format(hour)
                    val mStr = "%02d".format(minute)
                    drawCenteredText(hStr, clkX, clkY - 62f * s, 126f * s, acc, bold = true)
                    drawCenteredText(mStr, clkX, clkY + 54f * s, 126f * s, fg, light = true)
                    if (face.showDate) drawCenteredText(dateStr, cx0 + face.dateX * s, (52 + face.dateY) * s, 16f * s, dim)
                    if (face.showComps) drawStatComps(cx0, cy0 + (118 + face.compY) * s, s, acc, fg)
                }
            }

            if (showGuides) {
                drawLine(acc.copy(alpha = 0.55f), Offset(cx0, 0f), Offset(cx0, size.height), strokeWidth = 1f)
                drawLine(acc.copy(alpha = 0.55f), Offset(0f, cy0), Offset(size.width, cy0), strokeWidth = 1f)
                drawCircle(acc.copy(alpha = 0.35f), radius = 195f * s, center = Offset(cx0, cy0), style = Stroke(1f))
            }
        }
    }
}

private fun DrawScope.drawBackdropFx(fx: Int, acc: Color, sec: Int, s: Float, darkBg: Boolean) {
    val cx = size.width / 2f
    val cy = size.height / 2f
    val starInk = if (darkBg) Color.White else Color(0xFF333333)
    when (fx) {
        3 -> { // Grid
            val col = acc.copy(alpha = 0.14f)
            var g = -192
            while (g <= 192) {
                drawLine(col, Offset(cx + g * s, 20f * s), Offset(cx + g * s, size.height - 20f * s), 1f)
                drawLine(col, Offset(20f * s, cy + g * s), Offset(size.width - 20f * s, cy + g * s), 1f)
                g += 32
            }
        }
        4 -> { // Halo
            drawCircle(acc.copy(alpha = 0.5f), radius = 222f * s, center = Offset(cx, cy), style = Stroke(2f * s))
            for (i in 0 until 12) {
                val rad = (i * 30.0 - 90.0) * PI / 180.0
                val p0 = Offset(cx + (206f * s * cos(rad)).toFloat(), cy + (206f * s * sin(rad)).toFloat())
                val p1 = Offset(cx + (218f * s * cos(rad)).toFloat(), cy + (218f * s * sin(rad)).toFloat())
                drawLine(if (i % 3 == 0) acc else Color(0xFF666666), p0, p1, strokeWidth = (if (i % 3 == 0) 3f else 1f) * s)
            }
        }
        1, 2 -> { // Stars / Meteors
            var seed = 0x13579BDFu
            for (i in 0 until 44) {
                seed = seed * 1664525u + 1013904223u
                val ang = (seed and 0x3FFu).toFloat() * (2f * PI.toFloat() / 1024f)
                seed = seed * 1664525u + 1013904223u
                val rad = 28f + sqrt((seed and 0x3FFu).toFloat() / 1024f) * 194f
                val sx = cx + rad * s * cos(ang)
                val sy = cy + rad * s * sin(ang)
                val sz = (if (i % 7 == 0) 3f else if (i % 3 == 0) 2f else 1.2f) * s
                val phase = (sec + i * 3) % 7
                val alpha = if (phase == 0) 0.9f else if (phase <= 2) 0.6f else 0.3f
                val col = (if (i % 5 == 0) acc else starInk).copy(alpha = alpha)
                drawRect(col, Offset(sx, sy), Size(sz, sz))
            }
            if (fx == 2 && sec % 4 < 2) {
                val slot = sec % 4
                val idx = (sec / 4) % 5
                val mx = (110 + idx * 48 + slot * 34) * s
                val my = (92 + (idx % 3) * 32 + slot * 16) * s
                drawLine(
                    acc.copy(alpha = if (slot == 0) 0.9f else 0.4f),
                    Offset(mx, my),
                    Offset(mx - 46f * s, my - 22f * s),
                    strokeWidth = 2f * s,
                    cap = StrokeCap.Round,
                )
            }
        }
    }
}

private fun DrawScope.drawCurvedRimText(text: String, color: Color, s: Float) {
    val chars = text.take(24)
    val step = if (chars.length > 16) 4.4f else 5.4f
    val startDeg = -90f - step * (chars.length - 1) * 0.5f
    val r = 204f * s
    val cx = size.width / 2f
    val cy = size.height / 2f
    val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        this.color = color.toArgb()
        textSize = 14f * s
        textAlign = Paint.Align.CENTER
        typeface = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD)
    }
    drawIntoCanvas { canvas ->
        chars.forEachIndexed { i, ch ->
            if (ch == ' ') return@forEachIndexed
            val deg = startDeg + step * i
            val rad = deg * PI / 180.0
            val x = cx + (r * cos(rad)).toFloat()
            val y = cy + (r * sin(rad)).toFloat()
            canvas.nativeCanvas.save()
            canvas.nativeCanvas.translate(x, y)
            canvas.nativeCanvas.rotate(deg + 90f)
            canvas.nativeCanvas.drawText(ch.toString(), 0f, paint.textSize * 0.35f, paint)
            canvas.nativeCanvas.restore()
        }
    }
}

private fun DrawScope.drawCenteredText(
    text: String,
    x: Float,
    y: Float,
    sizePx: Float,
    color: Color,
    bold: Boolean = false,
    light: Boolean = false,
) {
    val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        this.color = color.toArgb()
        textSize = sizePx
        textAlign = Paint.Align.CENTER
        typeface = when {
            bold -> Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD)
            light -> Typeface.create("sans-serif-light", Typeface.NORMAL)
            else -> Typeface.SANS_SERIF
        }
    }
    drawIntoCanvas { canvas ->
        val fm = paint.fontMetrics
        val baseline = y - (fm.ascent + fm.descent) / 2f
        canvas.nativeCanvas.drawText(text, x, baseline, paint)
    }
}

private fun DrawScope.drawAnalogDial(acc: Color, fg: Color, hour: Int, min: Int, sec: Int, s: Float, minimal: Boolean) {
    val cx = size.width / 2f
    val cy = size.height / 2f
    val count = if (minimal) 12 else 60
    for (i in 0 until count) {
        val deg = i * (360f / count) - 90f
        val rad = deg * PI / 180.0
        val card = if (minimal) i % 3 == 0 else i % 15 == 0
        val major = minimal || i % 5 == 0
        val r0 = (if (card) 190f else if (major) 202f else 210f) * s
        val r1 = 220f * s
        val col = if (card) acc else if (major) fg else Color(0xFF555555)
        drawLine(
            col,
            Offset(cx + (r0 * cos(rad)).toFloat(), cy + (r0 * sin(rad)).toFloat()),
            Offset(cx + (r1 * cos(rad)).toFloat(), cy + (r1 * sin(rad)).toFloat()),
            strokeWidth = (if (card) 4f else if (major) 2.5f else 1f) * s,
        )
    }
    fun hand(deg: Float, r0: Float, r1: Float, w: Float, col: Color) {
        val rad = (deg - 90f) * PI / 180.0
        drawLine(
            col,
            Offset(cx + (r0 * s * cos(rad)).toFloat(), cy + (r0 * s * sin(rad)).toFloat()),
            Offset(cx + (r1 * s * cos(rad)).toFloat(), cy + (r1 * s * sin(rad)).toFloat()),
            strokeWidth = w * s,
            cap = StrokeCap.Butt,
        )
    }
    val m = min + sec / 60f
    val h = (hour % 12) + m / 60f
    hand(h * 30f, -14f, 106f, 9f, fg)
    hand(m * 6f, -18f, 166f, 5.5f, fg)
    hand(sec * 6f, -28f, 188f, 2f, acc)
    drawRect(acc, Offset(cx - 6f * s, cy - 6f * s), Size(12f * s, 12f * s))
}

private fun DrawScope.drawLcdDigit(x: Float, y: Float, w: Float, h: Float, th: Float, digit: Int, on: Color, ghost: Color) {
    val mask = if (digit in 0..9) SEG7[digit] else 0
    val g = (th * 0.5f).coerceAtLeast(1.5f)
    val mid = y + h / 2f - th / 2f
    val rects = arrayOf(
        Offset(x + g, y) to Size(w - 2 * g, th),
        Offset(x + w - th, y + g) to Size(th, h / 2f - g - th / 2f),
        Offset(x + w - th, mid + th / 2f + g) to Size(th, h / 2f - g - th / 2f),
        Offset(x + g, y + h - th) to Size(w - 2 * g, th),
        Offset(x, mid + th / 2f + g) to Size(th, h / 2f - g - th / 2f),
        Offset(x, y + g) to Size(th, h / 2f - g - th / 2f),
        Offset(x + g, mid) to Size(w - 2 * g, th),
    )
    rects.forEachIndexed { idx, (pos, sz) ->
        val lit = (mask and (1 shl idx)) != 0
        drawRoundRect(if (lit) on else ghost, pos, sz, CornerRadius(1f, 1f))
    }
}

private fun DrawScope.drawLcdClock(
    cx: Float,
    cy: Float,
    s: Float,
    d0: Int,
    d1: Int,
    d2: Int,
    d3: Int,
    sec: Int,
    showSec: Boolean,
    acc: Color,
    fg: Color,
) {
    val dw = 52f * s
    val dh = 94f * s
    val th = (9f * s).coerceAtLeast(2.5f)
    val gap = 12f * s
    val colW = 20f * s
    val total = 4 * dw + 2 * gap + colW
    val x0 = cx - total / 2f
    val y0 = cy - dh / 2f
    val ghost = acc.copy(alpha = 0.11f)
    drawLcdDigit(x0, y0, dw, dh, th, d0, acc, ghost)
    drawLcdDigit(x0 + dw + gap, y0, dw, dh, th, d1, acc, ghost)
    if (!showSec || sec % 2 == 0) {
        val colX = x0 + 2 * dw + gap + (colW - th) / 2f
        drawRect(acc, Offset(colX, y0 + dh / 3f - th / 2f), Size(th, th))
        drawRect(acc, Offset(colX, y0 + 2 * dh / 3f - th / 2f), Size(th, th))
    }
    val rx = x0 + 2 * dw + gap + colW
    drawLcdDigit(rx, y0, dw, dh, th, d2, acc, ghost)
    drawLcdDigit(rx + dw + gap, y0, dw, dh, th, d3, acc, ghost)
    if (showSec) {
        val sw = 18f * s
        val sh = 30f * s
        val sth = (4f * s).coerceAtLeast(1.5f)
        val sx = cx - (2 * sw + 8f * s) / 2f
        val sy = y0 + dh + 16f * s
        drawLcdDigit(sx, sy, sw, sh, sth, sec / 10, fg, fg.copy(alpha = 0.1f))
        drawLcdDigit(sx + sw + 8f * s, sy, sw, sh, sth, sec % 10, fg, fg.copy(alpha = 0.1f))
    }
}

private fun DrawScope.drawNeonDigit(x: Float, y: Float, w: Float, h: Float, digit: Int, acc: Color, s: Float) {
    val mask = if (digit in 0..9) SEG7[digit] else 0
    val mid = y + h / 2f
    val pad = 4f * s
    val segs = arrayOf(
        Offset(x + pad, y) to Offset(x + w - pad, y),
        Offset(x + w, y + pad) to Offset(x + w, mid - pad),
        Offset(x + w, mid + pad) to Offset(x + w, y + h - pad),
        Offset(x + pad, y + h) to Offset(x + w - pad, y + h),
        Offset(x, mid + pad) to Offset(x, y + h - pad),
        Offset(x, y + pad) to Offset(x, mid - pad),
        Offset(x + pad, mid) to Offset(x + w - pad, mid),
    )
    val core = Color(
        red = (acc.red * 0.25f + 0.75f).coerceIn(0f, 1f),
        green = (acc.green * 0.25f + 0.75f).coerceIn(0f, 1f),
        blue = (acc.blue * 0.25f + 0.75f).coerceIn(0f, 1f),
        alpha = 1f,
    )
    val passes = listOf(
        Triple(acc.copy(alpha = 0.18f), 16f * s, StrokeCap.Round),
        Triple(acc.copy(alpha = 0.48f), 9f * s, StrokeCap.Round),
        Triple(core, 3f * s, StrokeCap.Round),
    )
    for ((col, width, cap) in passes) {
        segs.forEachIndexed { idx, (p1, p2) ->
            if ((mask and (1 shl idx)) != 0) drawLine(col, p1, p2, strokeWidth = width, cap = cap)
        }
    }
}

private fun DrawScope.drawNeonClock(
    cx: Float,
    cy: Float,
    s: Float,
    d0: Int,
    d1: Int,
    d2: Int,
    d3: Int,
    sec: Int,
    showSec: Boolean,
    acc: Color,
) {
    val dw = 50f * s
    val dh = 94f * s
    val gap = 16f * s
    val colW = 22f * s
    val total = 4 * dw + 2 * gap + colW
    val x0 = cx - total / 2f
    val y0 = cy - dh / 2f
    drawNeonDigit(x0, y0, dw, dh, d0, acc, s)
    drawNeonDigit(x0 + dw + gap, y0, dw, dh, d1, acc, s)
    val colX = x0 + 2 * dw + gap + colW / 2f
    val alpha = if (!showSec || sec % 2 == 0) 1f else 0.2f
    drawCircle(Color.White.copy(alpha = alpha), radius = 3.5f * s, center = Offset(colX, y0 + dh / 3f))
    drawCircle(Color.White.copy(alpha = alpha), radius = 3.5f * s, center = Offset(colX, y0 + 2 * dh / 3f))
    val rx = x0 + 2 * dw + gap + colW
    drawNeonDigit(rx, y0, dw, dh, d2, acc, s)
    drawNeonDigit(rx + dw + gap, y0, dw, dh, d3, acc, s)
    if (showSec) {
        val fill = total * sec / 59f
        if (fill > 2f) {
            val sy = y0 + dh + 22f * s
            drawLine(acc.copy(alpha = 0.25f), Offset(x0, sy), Offset(x0 + fill, sy), 8f * s, StrokeCap.Round)
            drawLine(Color.White.copy(alpha = 0.9f), Offset(x0, sy), Offset(x0 + fill, sy), 3f * s, StrokeCap.Round)
        }
    }
}

private fun DrawScope.drawFlipClock(cx: Float, cy: Float, s: Float, hStr: String, mStr: String, acc: Color, fg: Color, bg: Color) {
    val cw = 124f * s
    val ch = 126f * s
    val gap = 12f * s
    val x0 = cx - (2 * cw + gap) / 2f
    val y0 = cy - ch / 2f
    val cardBg = if (isLightColor(bg)) Color(0xFFEBEBEB) else Color(0xFF161616)
    val border = Color(0xFF3D3D3D)
    for (idx in 0..1) {
        val fx = x0 + idx * (cw + gap)
        drawRect(cardBg, Offset(fx, y0), Size(cw, ch))
        drawRect(border, Offset(fx, y0), Size(cw, ch), style = Stroke(2f * s))
        drawRect(acc, Offset(fx + 2f * s, y0 + 2f * s), Size(cw - 4f * s, 3f * s))
        drawCenteredText(if (idx == 0) hStr else mStr, fx + cw / 2f, y0 + ch / 2f, 64f * s, if (idx == 0) fg else acc, bold = true)
        drawRect(bg, Offset(fx, y0 + ch / 2f - 1.5f * s), Size(cw, 3f * s))
    }
}

private fun DrawScope.drawDotDigit(x: Float, y: Float, pitch: Float, dsz: Float, digit: Int, on: Color, off: Color) {
    if (digit !in 0..9) return
    val bmp = DOT5X7[digit]
    for (r in 0 until 7) {
        for (c in 0 until 5) {
            val lit = (bmp[r] and (1 shl (4 - c))) != 0
            drawCircle(
                if (lit) on else off,
                radius = dsz / 2f,
                center = Offset(x + c * pitch + dsz / 2f, y + r * pitch + dsz / 2f),
            )
        }
    }
}

private fun DrawScope.drawDotClock(
    cx: Float,
    cy: Float,
    s: Float,
    d0: Int,
    d1: Int,
    d2: Int,
    d3: Int,
    sec: Int,
    showSec: Boolean,
    acc: Color,
    fg: Color,
) {
    val pitch = (10f * s).coerceAtLeast(3f)
    val dsz = pitch * 0.78f
    val dw = 5 * pitch
    val dh = 7 * pitch
    val gap = pitch
    val colW = 2 * pitch
    val total = 4 * dw + 2 * gap + colW
    val x0 = cx - total / 2f
    val y0 = cy - dh / 2f
    val off = Color(0xFF444444).copy(alpha = 0.25f)
    drawDotDigit(x0, y0, pitch, dsz, d0, acc, off)
    drawDotDigit(x0 + dw + gap, y0, pitch, dsz, d1, acc, off)
    val colX = x0 + 2 * dw + gap + colW / 2f
    val colCol = if (!showSec || sec % 2 == 0) acc else off
    drawCircle(colCol, radius = dsz / 2f, center = Offset(colX, y0 + 2 * pitch + dsz / 2f))
    drawCircle(colCol, radius = dsz / 2f, center = Offset(colX, y0 + 4 * pitch + dsz / 2f))
    val rx = x0 + 2 * dw + gap + colW
    drawDotDigit(rx, y0, pitch, dsz, d2, fg, off)
    drawDotDigit(rx + dw + gap, y0, pitch, dsz, d3, fg, off)
    if (showSec) {
        val litDots = (sec + 3) / 4
        val sp = 12f * s
        val sx0 = cx - (15 * sp) / 2f
        val sy0 = y0 + dh + 18f * s
        for (k in 0 until 15) {
            drawCircle(
                if (k < litDots) acc else off,
                radius = 3f * s,
                center = Offset(sx0 + k * sp + 3f * s, sy0),
            )
        }
    }
}

private fun DrawScope.drawCometArc(sec: Int, acc: Color, s: Float, darkBg: Boolean) {
    val cx = size.width / 2f
    val cy = size.height / 2f
    val r = 214f * s
    val headDeg = sec * 6f
    val segs = 26
    val step = 3.6f
    for (i in segs downTo 1) {
        val a0 = (headDeg - i * step - 90f) * PI / 180.0
        val a1 = (headDeg - (i - 1) * step - 90f) * PI / 180.0
        val frac = (segs - i).toFloat() / segs.toFloat()
        drawLine(
            acc.copy(alpha = 0.08f + frac * 0.85f),
            Offset(cx + (r * cos(a0)).toFloat(), cy + (r * sin(a0)).toFloat()),
            Offset(cx + (r * cos(a1)).toFloat(), cy + (r * sin(a1)).toFloat()),
            strokeWidth = (2f + frac * 5f) * s,
            cap = StrokeCap.Round,
        )
    }
    val hrad = (headDeg - 90f) * PI / 180.0
    drawCircle(if (darkBg) Color.White else acc, radius = 5f * s, center = Offset(cx + (r * cos(hrad)).toFloat(), cy + (r * sin(hrad)).toFloat()))
}

private fun DrawScope.drawStatComps(cx: Float, y: Float, s: Float, acc: Color, fg: Color) {
    val w = 112f * s
    val gap = 36f * s
    val lx = cx - gap / 2f - w
    val rx = cx + gap / 2f
    drawCenteredText("84%", lx + w * 0.35f, y - 10f * s, 20f * s, fg)
    drawRect(Color(0xFF333333), Offset(lx, y + 8f * s), Size(w, 3f * s))
    drawRect(acc, Offset(lx, y + 8f * s), Size(w * 0.84f, 3f * s))

    drawCenteredText("6.4k", rx + w * 0.35f, y - 10f * s, 20f * s, fg)
    drawRect(Color(0xFF333333), Offset(rx, y + 8f * s), Size(w, 3f * s))
    drawRect(fg, Offset(rx, y + 8f * s), Size(w * 0.72f, 3f * s))
}
