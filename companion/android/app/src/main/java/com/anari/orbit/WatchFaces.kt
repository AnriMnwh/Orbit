package com.anari.orbit

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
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
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.RectangleShape
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.anari.orbit.link.WatchConfig
import kotlin.math.cos
import kotlin.math.sin

@Composable
internal fun WatchFacesSection(config: WatchConfig) {
    val (accent, onAccent) = Brand.Accents.getOrElse(config.accent) { Brand.Accents[0] }
    var editingFace by remember { mutableStateOf<Int?>(null) }
    val hiddenFaces = WatchConfig.FACES.indices.filter { it !in config.faces }

    Column(Modifier.padding(vertical = 10.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Text("My faces", Modifier.padding(horizontal = 16.dp), style = MaterialTheme.typography.bodyLarge)
        Row(
            Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()).padding(horizontal = 16.dp),
            horizontalArrangement = Arrangement.spacedBy(16.dp),
        ) {
            for (faceId in config.faces) {
                val isActive = config.face == faceId
                val style = config.styles.getOrElse(faceId) { 0 }
                Column(horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    Box(contentAlignment = Alignment.BottomCenter) {
                        WatchFacePreview(
                            face = faceId,
                            style = style,
                            accentColor = accent,
                            compLeft = config.compLeft,
                            compRight = config.compRight,
                            active = isActive,
                            modifier = Modifier.size(104.dp).clip(CircleShape).clickable {
                                Hub.service?.configure("face", faceId)
                            },
                        )
                        if (isActive) {
                            Text(
                                "ACTIVE",
                                style = MaterialTheme.typography.labelSmall,
                                fontWeight = FontWeight.Bold,
                                color = onAccent,
                                modifier = Modifier
                                    .padding(bottom = 6.dp)
                                    .background(accent, RectangleShape)
                                    .padding(horizontal = 6.dp, vertical = 2.dp),
                            )
                        }
                    }
                    Text(
                        WatchConfig.FACES.getOrElse(faceId) { "Face" },
                        style = MaterialTheme.typography.labelLarge,
                        fontWeight = if (isActive) FontWeight.Bold else FontWeight.Normal,
                    )
                    MetroButton("Edit", onClick = { editingFace = faceId }, primary = false)
                }
            }
        }

        if (hiddenFaces.isNotEmpty()) {
            Spacer(Modifier.height(4.dp))
            Text("Face gallery", Modifier.padding(horizontal = 16.dp), style = MaterialTheme.typography.bodyLarge)
            Row(
                Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()).padding(horizontal = 16.dp),
                horizontalArrangement = Arrangement.spacedBy(16.dp),
            ) {
                for (faceId in hiddenFaces) {
                    val style = config.styles.getOrElse(faceId) { 0 }
                    Column(horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(6.dp)) {
                        WatchFacePreview(
                            face = faceId,
                            style = style,
                            accentColor = accent,
                            compLeft = config.compLeft,
                            compRight = config.compRight,
                            active = false,
                            modifier = Modifier.size(88.dp).clip(CircleShape).clickable {
                                Hub.service?.configure("faces", config.faces + faceId)
                                Hub.service?.configure("face", faceId)
                            },
                        )
                        Text(WatchConfig.FACES.getOrElse(faceId) { "Face" }, style = MaterialTheme.typography.labelMedium)
                        TextButton(onClick = {
                            Hub.service?.configure("faces", config.faces + faceId)
                            Hub.service?.configure("face", faceId)
                        }) { Text("Add") }
                    }
                }
            }
        }
    }

    editingFace?.let { faceId ->
        FaceEditDialog(
            faceId = faceId,
            config = config,
            accentColor = accent,
            onDismiss = { editingFace = null },
        )
    }
}

@Composable
private fun WatchFacePreview(
    face: Int,
    style: Int,
    accentColor: Color,
    compLeft: Int,
    compRight: Int,
    active: Boolean,
    modifier: Modifier = Modifier,
) {
    val borderColor = if (active) accentColor else MaterialTheme.colorScheme.outlineVariant
    Box(
        modifier
            .background(Color.Black, CircleShape)
            .border(if (active) 3.dp else 1.5.dp, borderColor, CircleShape),
        contentAlignment = Alignment.Center,
    ) {
        Canvas(Modifier.matchParentSize().padding(6.dp)) {
            val w = size.width
            val h = size.height
            val cx = w / 2f
            val cy = h / 2f
            when (face) {
                0 -> { // Digital — WP10 Lock Screen / Stacked / Pure
                    if (style == 1) {
                        drawRect(accentColor, Offset(cx - w * 0.16f, cy - h * 0.28f), Size(w * 0.32f, h * 0.19f))
                        drawRect(Color.White, Offset(cx - w * 0.16f, cy - h * 0.03f), Size(w * 0.32f, h * 0.19f))
                    } else if (style == 2) {
                        drawRect(Color.White, Offset(cx - w * 0.26f, cy - h * 0.16f), Size(w * 0.52f, h * 0.16f))
                        drawRect(accentColor, Offset(cx - w * 0.22f, cy + h * 0.08f), Size(w * 0.44f, 2.5f))
                    } else {
                        drawRect(Color.White, Offset(cx - w * 0.30f, cy - h * 0.28f), Size(w * 0.54f, h * 0.18f))
                        drawRect(accentColor, Offset(cx - w * 0.30f, cy - h * 0.04f), Size(w * 0.36f, h * 0.06f))
                        if (compLeft != 6) drawRect(accentColor, Offset(cx - w * 0.30f, cy + h * 0.14f), Size(w * 0.24f, 3f))
                        if (compRight != 6) drawRect(Color.White, Offset(cx + w * 0.02f, cy + h * 0.14f), Size(w * 0.24f, 3f))
                    }
                }
                1 -> { // Analog — Metro flat baton dial
                    val ticks = if (style == 1) 12 else 24
                    for (i in 0 until ticks) {
                        val ang = (i * (360f / ticks) - 90f) * Math.PI / 180.0
                        val r0 = w * 0.40f
                        val r1 = w * 0.46f
                        drawLine(
                            color = if (i == 0) accentColor else Color(0xFF9A9A9A),
                            start = Offset(cx + (r0 * cos(ang)).toFloat(), cy + (r0 * sin(ang)).toFloat()),
                            end = Offset(cx + (r1 * cos(ang)).toFloat(), cy + (r1 * sin(ang)).toFloat()),
                            strokeWidth = if (i % (ticks / 12) == 0) 3f else 1.5f,
                            cap = StrokeCap.Butt,
                        )
                    }
                    if (style == 0) {
                        if (compLeft != 6) drawRect(accentColor, Offset(cx - w * 0.30f, cy + 6f), Size(w * 0.18f, 2.5f))
                        if (compRight != 6) drawRect(Color.White, Offset(cx + w * 0.12f, cy + 6f), Size(w * 0.18f, 2.5f))
                    }
                    drawLine(Color.White, Offset(cx, cy), Offset(cx - w * 0.16f, cy - h * 0.14f), strokeWidth = 5f, cap = StrokeCap.Butt)
                    drawLine(if (style == 2) accentColor else Color.White, Offset(cx, cy), Offset(cx + w * 0.22f, cy - h * 0.24f), strokeWidth = 3f, cap = StrokeCap.Butt)
                    drawLine(accentColor, Offset(cx, cy), Offset(cx, cy + h * 0.28f), strokeWidth = 1.8f, cap = StrokeCap.Butt)
                    drawRect(accentColor, Offset(cx - 3.5f, cy - 3.5f), Size(7f, 7f))
                }
                2 -> { // Modular — W10M Live Glance
                    drawRect(Color.White, Offset(cx - w * 0.30f, cy - h * 0.34f), Size(w * 0.40f, h * 0.13f))
                    drawRect(accentColor, Offset(cx - w * 0.32f, cy - h * 0.12f), Size(w * 0.64f, h * 0.22f))
                    if (compLeft != 6) drawRect(accentColor, Offset(cx - w * 0.30f, cy + h * 0.20f), Size(w * 0.24f, 3f))
                    if (compRight != 6) drawRect(Color.White, Offset(cx + w * 0.04f, cy + h * 0.20f), Size(w * 0.24f, 3f))
                }
                3 -> { // Photo — Bottom / Top / Compact
                    drawCircle(
                        Brush.verticalGradient(listOf(accentColor.copy(alpha = 0.5f), Color(0xFF141414))),
                        radius = w * 0.46f,
                        center = Offset(cx, cy),
                    )
                    when (style) {
                        1 -> drawRect(Color.White, Offset(cx - w * 0.24f, cy - h * 0.24f), Size(w * 0.48f, h * 0.13f))
                        2 -> {
                            drawRect(Color.White, Offset(cx - w * 0.16f, cy + h * 0.18f), Size(w * 0.32f, h * 0.09f))
                            drawRect(accentColor, Offset(cx - w * 0.10f, cy + h * 0.30f), Size(w * 0.20f, 2f))
                        }
                        else -> drawRect(Color.White, Offset(cx - w * 0.24f, cy + h * 0.14f), Size(w * 0.48f, h * 0.13f))
                    }
                }
                4 -> { // Minimal — Zune typographic face
                    drawRect(accentColor, Offset(cx - w * 0.12f, cy - h * 0.28f), Size(w * 0.24f, 2.5f))
                    drawRect(Color.White, Offset(cx - w * 0.28f, cy - h * 0.12f), Size(w * 0.56f, h * 0.16f))
                    drawRect(accentColor, Offset(cx - w * 0.22f, cy + h * 0.12f), Size(w * 0.44f, 2.5f))
                }
                5 -> { // Custom
                    drawCircle(Color(0xFF101010), radius = w * 0.46f, center = Offset(cx, cy))
                    drawRect(Color.White, Offset(cx - w * 0.24f, cy - h * 0.12f), Size(w * 0.48f, h * 0.16f))
                    for (i in -1..1) {
                        drawRect(
                            if (i == 0) accentColor else accentColor.copy(alpha = 0.4f),
                            Offset(cx + i * w * 0.12f - 4f, cy + h * 0.18f),
                            Size(8f, 3f),
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun FaceEditDialog(faceId: Int, config: WatchConfig, accentColor: Color, onDismiss: () -> Unit) {
    val faceName = WatchConfig.FACES.getOrElse(faceId) { "Face" }
    val styles = WatchConfig.FACE_STYLES.getOrNull(faceId)
    val currentStyle = config.styles.getOrElse(faceId) { 0 }
    val pos = config.faces.indexOf(faceId)
    val canHide = config.faces.size > 1
    val hasComps = faceId in 0..2

    AlertDialog(
        onDismissRequest = onDismiss,
        shape = RectangleShape,
        title = { Text("edit ${faceName.lowercase()}", style = MaterialTheme.typography.headlineSmall) },
        text = {
            Column(
                Modifier.verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                Box(Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
                    WatchFacePreview(
                        face = faceId,
                        style = currentStyle,
                        accentColor = accentColor,
                        compLeft = config.compLeft,
                        compRight = config.compRight,
                        active = config.face == faceId,
                        modifier = Modifier.size(132.dp).clip(CircleShape),
                    )
                }
                if (styles != null) {
                    Picker("Style", styles, currentStyle) { newStyle ->
                        val next = config.styles.toMutableList().apply { while (size < WatchConfig.FACES.size) add(0); this[faceId] = newStyle }
                        Hub.service?.configure("styles", next)
                    }
                }
                Accents(config.accent) { Hub.service?.configure("accent", it) }
                if (hasComps) {
                    Picker("Left stat", WatchConfig.COMPLICATIONS, config.compLeft) {
                        Hub.service?.configure("compL", it)
                    }
                    Picker("Right stat", WatchConfig.COMPLICATIONS, config.compRight) {
                        Hub.service?.configure("compR", it)
                    }
                }
                if (config.faces.size > 1 && pos >= 0) {
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        MetroButton("Move left", primary = false, enabled = pos > 0, onClick = {
                            val next = config.faces.toMutableList()
                            next[pos] = next[pos - 1].also { next[pos - 1] = next[pos] }
                            Hub.service?.configure("faces", next)
                        })
                        MetroButton("Move right", primary = false, enabled = pos < config.faces.lastIndex, onClick = {
                            val next = config.faces.toMutableList()
                            next[pos] = next[pos + 1].also { next[pos + 1] = next[pos] }
                            Hub.service?.configure("faces", next)
                        })
                    }
                }
                if (canHide) {
                    TextButton(onClick = {
                        Hub.service?.configure("faces", config.faces.filter { it != faceId })
                        onDismiss()
                    }) { Text("Hide from watch", color = MaterialTheme.colorScheme.error) }
                }
            }
        },
        confirmButton = {
            MetroButton("Use face", primary = true, onClick = {
                Hub.service?.configure("face", faceId)
                onDismiss()
            })
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Done") } },
    )
}

/** Sharp 0 dp Metro choice blocks. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun Picker(title: String, options: List<String>, current: Int, choose: (Int) -> Unit) {
    Column(Modifier.padding(horizontal = 16.dp, vertical = 10.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Text(title, style = MaterialTheme.typography.bodyLarge)
        FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            options.forEachIndexed { index, label ->
                val active = current == index
                Box(
                    Modifier
                        .background(
                            if (active) MaterialTheme.colorScheme.primary else Color.Transparent,
                            RectangleShape,
                        )
                        .border(
                            width = 2.dp,
                            color = if (active) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outlineVariant,
                            shape = RectangleShape,
                        )
                        .clickable { choose(index) }
                        .padding(horizontal = 14.dp, vertical = 8.dp),
                ) {
                    Text(
                        label,
                        style = MaterialTheme.typography.labelLarge,
                        color = if (active) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSurface,
                    )
                }
            }
        }
    }
}

/** Crisp 2x4 square Metro swatch grid for all eight classic accents. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun Accents(current: Int, choose: (Int) -> Unit) {
    Column(Modifier.padding(horizontal = 16.dp, vertical = 10.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        Text("Accent colour", style = MaterialTheme.typography.bodyLarge)
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Brand.Accents.forEachIndexed { index, (swatch, _) ->
                val chosen = index == current
                Box(
                    Modifier
                        .size(48.dp)
                        .background(swatch, RectangleShape)
                        .then(
                            if (chosen) Modifier.border(3.dp, MaterialTheme.colorScheme.onSurface, RectangleShape)
                            else Modifier,
                        )
                        .clickable(role = Role.RadioButton) { choose(index) }
                        .semantics {
                            contentDescription = WatchConfig.ACCENTS[index].first
                            selected = chosen
                        },
                )
            }
        }
    }
}
