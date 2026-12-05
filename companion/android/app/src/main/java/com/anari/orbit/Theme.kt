package com.anari.orbit

import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.CubicBezierEasing
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Shapes
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.Font
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlin.math.ceil
import kotlin.math.cos
import kotlin.math.sin

/**
 * Zune x Windows Phone 8 / Windows 10 Mobile Metro design tokens shared with
 * the watch firmware and embedded web setup page: pure black / pure white
 * grounds, Selawik light-to-bold typography, strict 0 dp corners, and eight
 * classic single-accent Metro swatches.
 */
object Brand {
    val Ink = Color(0xFF000000)
    val Surface = Color(0xFF141414)
    val Raised = Color(0xFF222222)
    val Line = Color(0xFF333333)
    val Text = Color(0xFFFFFFFF)
    val TextDim = Color(0xFF9A9A9A)
    val TextFaint = Color(0xFF555555)

    val Paper = Color(0xFFFFFFFF)
    val LightSurface = Color(0xFFF2F2F2)
    val LightRaised = Color(0xFFE2E2E2)
    val LightLine = Color(0xFFCCCCCC)
    val LightText = Color(0xFF000000)
    val LightDim = Color(0xFF555555)

    val Good = Color(0xFF00A300)
    val Warn = Color(0xFFF0A30A)
    val Bad = Color(0xFFE51400)

    /** Eight classic Metro accent colours paired with their high-contrast ink colour. */
    val Accents = listOf(
        Color(0xFFE6007E) to Color.White, // Magenta (Zune)
        Color(0xFFFA6800) to Color.White, // Orange
        Color(0xFF1BA1E2) to Color.White, // Cyan
        Color(0xFFA4C400) to Color.Black, // Lime
        Color(0xFF0050EF) to Color.White, // Cobalt
        Color(0xFFE51400) to Color.White, // Crimson
        Color(0xFF00ABA9) to Color.White, // Teal
        Color(0xFFF0A30A) to Color.Black, // Amber
    )
}

val Selawik = FontFamily(
    Font(R.font.selawik_light, FontWeight.Light),
    Font(R.font.selawik_semilight, FontWeight.ExtraLight),
    Font(R.font.selawik_regular, FontWeight.Normal),
    Font(R.font.selawik_semibold, FontWeight.SemiBold),
    Font(R.font.selawik_bold, FontWeight.Bold),
)

/** Zune / Windows Phone typographic scale: monumental light headers, tracked uppercase kickers, crisp regular body. */
private val OrbitType = Typography().run {
    copy(
        displayLarge = displayLarge.copy(fontFamily = Selawik, fontWeight = FontWeight.Light, letterSpacing = (-1.5).sp),
        displayMedium = displayMedium.copy(fontFamily = Selawik, fontWeight = FontWeight.Light, letterSpacing = (-1.0).sp),
        displaySmall = displaySmall.copy(fontFamily = Selawik, fontWeight = FontWeight.Light, letterSpacing = (-0.5).sp),
        headlineLarge = headlineLarge.copy(fontFamily = Selawik, fontWeight = FontWeight.Light, fontSize = 36.sp, lineHeight = 40.sp, letterSpacing = (-0.5).sp),
        headlineMedium = headlineMedium.copy(fontFamily = Selawik, fontWeight = FontWeight.Light, fontSize = 28.sp, lineHeight = 32.sp),
        headlineSmall = headlineSmall.copy(fontFamily = Selawik, fontWeight = FontWeight.Light, fontSize = 24.sp, lineHeight = 28.sp),
        titleLarge = titleLarge.copy(fontFamily = Selawik, fontWeight = FontWeight.Light, fontSize = 22.sp),
        titleMedium = titleMedium.copy(fontFamily = Selawik, fontWeight = FontWeight.SemiBold, fontSize = 16.sp),
        titleSmall = titleSmall.copy(fontFamily = Selawik, fontWeight = FontWeight.SemiBold, fontSize = 14.sp),
        bodyLarge = bodyLarge.copy(fontFamily = Selawik, fontWeight = FontWeight.Normal, fontSize = 16.sp, letterSpacing = 0.sp),
        bodyMedium = bodyMedium.copy(fontFamily = Selawik, fontWeight = FontWeight.Normal, fontSize = 14.sp, letterSpacing = 0.sp),
        bodySmall = bodySmall.copy(fontFamily = Selawik, fontWeight = FontWeight.Normal, fontSize = 12.sp),
        labelLarge = labelLarge.copy(fontFamily = Selawik, fontWeight = FontWeight.SemiBold, fontSize = 14.sp),
        labelMedium = labelMedium.copy(fontFamily = Selawik, fontWeight = FontWeight.SemiBold, fontSize = 12.sp, letterSpacing = 1.4.sp),
        labelSmall = labelSmall.copy(fontFamily = Selawik, fontWeight = FontWeight.SemiBold, fontSize = 11.sp, letterSpacing = 1.4.sp),
    )
}

/** Strict Metro geometry: 0 dp corners everywhere. */
private val OrbitShapes = Shapes(
    extraSmall = RoundedCornerShape(0.dp),
    small = RoundedCornerShape(0.dp),
    medium = RoundedCornerShape(0.dp),
    large = RoundedCornerShape(0.dp),
    extraLarge = RoundedCornerShape(0.dp),
)

/**
 * [accent] is the index of the Metro colour chosen on the watch.
 * [themeMode]: 0 = follow system, 1 = dark, 2 = light.
 */
@Composable
fun OrbitTheme(accent: Int, themeMode: Int = 0, content: @Composable () -> Unit) {
    val systemDark = isSystemInDarkTheme()
    val dark = when (themeMode) {
        1 -> true
        2 -> false
        else -> systemDark
    }
    val idx = accent.coerceIn(0, Brand.Accents.lastIndex)
    val colors = remember(idx, dark) {
        val (primary, onPrimary) = Brand.Accents[idx]
        if (dark) {
            darkColorScheme(
                primary = primary, onPrimary = onPrimary,
                primaryContainer = primary, onPrimaryContainer = onPrimary,
                secondary = primary, onSecondary = onPrimary,
                secondaryContainer = Brand.Raised, onSecondaryContainer = Brand.Text,
                tertiary = primary, onTertiary = onPrimary,
                background = Brand.Ink, onBackground = Brand.Text,
                surface = Brand.Ink, onSurface = Brand.Text,
                surfaceVariant = Brand.Raised, onSurfaceVariant = Brand.TextDim,
                surfaceContainerLowest = Brand.Ink, surfaceContainerLow = Brand.Surface,
                surfaceContainer = Brand.Surface, surfaceContainerHigh = Brand.Raised, surfaceContainerHighest = Brand.Raised,
                outline = Brand.TextDim, outlineVariant = Brand.Line,
                error = Brand.Bad, onError = Color.White,
            )
        } else {
            lightColorScheme(
                primary = primary, onPrimary = onPrimary,
                primaryContainer = primary, onPrimaryContainer = onPrimary,
                secondary = primary, onSecondary = onPrimary,
                secondaryContainer = Brand.LightRaised, onSecondaryContainer = Brand.LightText,
                tertiary = primary, onTertiary = onPrimary,
                background = Brand.Paper, onBackground = Brand.LightText,
                surface = Brand.Paper, onSurface = Brand.LightText,
                surfaceVariant = Brand.LightRaised, onSurfaceVariant = Brand.LightDim,
                surfaceContainerLowest = Brand.Paper, surfaceContainerLow = Brand.LightSurface,
                surfaceContainer = Brand.LightSurface, surfaceContainerHigh = Brand.LightRaised, surfaceContainerHighest = Brand.LightRaised,
                outline = Brand.LightDim, outlineVariant = Brand.LightLine,
                error = Brand.Bad, onError = Color.White,
            )
        }
    }
    MaterialTheme(colorScheme = colors, typography = OrbitType, shapes = OrbitShapes, content = content)
}

/**
 * Flat Metro Orbit mark: sharp flat-capped 270° geometric ring in monochrome
 * ink + orbiting diamond satellite in the active Metro accent. Zero gradients,
 * zero per-frame allocations.
 */
@Composable
fun OrbitMark(searching: Boolean, modifier: Modifier = Modifier) {
    val context = LocalContext.current
    val ringColor = MaterialTheme.colorScheme.onBackground
    val accentColor = MaterialTheme.colorScheme.primary
    val still = remember {
        android.provider.Settings.Global.getFloat(
            context.contentResolver, android.provider.Settings.Global.ANIMATOR_DURATION_SCALE, 1f,
        ) == 0f
    }
    val angle = remember { Animatable(REST) }
    val diamond = remember { Path() }

    LaunchedEffect(searching, still) {
        if (searching && !still) {
            while (true) angle.animateTo(angle.value + 360f, tween(2400, easing = LinearEasing))
        } else if (angle.value != REST) {
            val home = REST + ceil((angle.value - REST) / 360f) * 360f
            angle.animateTo(home, tween(800, easing = CubicBezierEasing(0.16f, 1f, 0.3f, 1f)))
            angle.snapTo(REST)
        }
    }

    Canvas(modifier) {
        val side = size.minDimension
        val cx = size.width / 2f
        val cy = size.height / 2f
        val stroke = side * 0.105f
        val r = side * 0.36f

        // 270° flat-capped broken ring leaving a crisp 90° top-left gap for the satellite.
        drawArc(
            color = ringColor,
            startAngle = -90f,
            sweepAngle = 270f,
            useCenter = false,
            topLeft = Offset(cx - r, cy - r),
            size = Size(r * 2f, r * 2f),
            style = Stroke(width = stroke, cap = StrokeCap.Butt),
        )

        val rad = Math.toRadians(angle.value.toDouble())
        val dx = cx + (r * cos(rad)).toFloat()
        val dy = cy + (r * sin(rad)).toFloat()
        val d = side * 0.115f
        diamond.reset()
        diamond.moveTo(dx, dy - d)
        diamond.lineTo(dx + d, dy)
        diamond.lineTo(dx, dy + d)
        diamond.lineTo(dx - d, dy)
        diamond.close()
        drawPath(diamond, color = accentColor)
    }
}

private const val REST = 225f
