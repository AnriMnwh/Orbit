package com.anari.orbit

import android.Manifest
import android.bluetooth.le.ScanFilter
import android.companion.AssociationInfo
import android.companion.AssociationRequest
import android.companion.BluetoothLeDeviceFilter
import android.companion.CompanionDeviceManager
import android.content.Context
import android.content.IntentSender
import android.content.pm.PackageManager
import android.graphics.Color as AndroidColor
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.defaultMinSize
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.pager.HorizontalPager
import androidx.compose.foundation.pager.rememberPagerState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Text
import androidx.compose.material3.minimumInteractiveComponentSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.RectangleShape
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.app.NotificationManagerCompat
import androidx.lifecycle.compose.LifecycleResumeEffect
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.anari.orbit.link.Link
import com.anari.orbit.link.RadioStation
import com.anari.orbit.link.StepLog
import com.anari.orbit.link.WatchConfig
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import java.time.LocalDate
import java.util.regex.Pattern

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        val settings = Settings(this)
        Hub.state.update {
            it.copy(
                address = settings.watchAddress,
                steps = StepLog(settings.stepLog).recent(LocalDate.now(), 7),
                notes = settings.loadNotes(),
                webhooks = settings.loadHooks(),
                customFaces = settings.loadCustomFaces(),
                radioStations = settings.loadRadioStations(),
            )
        }
        LinkService.start(this, quick = true)
        if (BuildConfig.DEBUG && intent.getBooleanExtra("demo", false)) {
            Hub.state.value = demoWatch(intent.getIntExtra("accent", 0))
        }
        setContent {
            val watch by Hub.state.collectAsStateWithLifecycle()
            var themeMode by remember { mutableIntStateOf(settings.themeMode) }
            val systemDark = isSystemInDarkTheme()
            val isDark = when (themeMode) {
                1 -> true
                2 -> false
                else -> systemDark
            }
            SideEffect {
                val style = if (isDark) {
                    SystemBarStyle.dark(AndroidColor.TRANSPARENT)
                } else {
                    SystemBarStyle.light(AndroidColor.TRANSPARENT, AndroidColor.TRANSPARENT)
                }
                enableEdgeToEdge(statusBarStyle = style, navigationBarStyle = style)
            }
            OrbitTheme(accent = watch.config?.accent ?: settings.accent, themeMode = themeMode) {
                OrbitApp(
                    watch = watch,
                    settings = settings,
                    isDark = isDark,
                    onToggleTheme = { next ->
                        themeMode = next
                        settings.themeMode = next
                    },
                )
            }
        }
    }
}

private fun demoWatch(accent: Int) = WatchState(
    address = "00:00:00:00:00:00",
    connected = true,
    orbitLink = true,
    firmware = "Orbit 2.2.0",
    battery = 82,
    track = "Low Tide",
    artist = "Paper Lanterns",
    caps = Link.CAPS.toSet(),
    config = WatchConfig(face = 0, accent = accent, alwaysOn = 1, clock24 = true, tilesReported = true),
    weather = "18°, clear",
    nextEvent = "Band practice, Wed 19:00",
    steps = listOf(5200, 8100, 3900, 11200, 6400, 7300, 3482).mapIndexed { i, n -> LocalDate.now().minusDays(6L - i) to n },
    radioStations = RadioStation.DEFAULTS,
)

private enum class Pivot(val label: String) {
    Home("home"),
    Alerts("alerts"),
    Photos("photos"),
    Watch("watch"),
}

data class Access(
    val bluetooth: Boolean,
    val statusNotification: Boolean,
    val notifications: Boolean,
    val roughLocation: Boolean,
    val location: Boolean,
    val locationAlways: Boolean,
    val calendar: Boolean,
) {
    companion object {
        fun read(context: Context): Access {
            fun has(permission: String) = context.checkSelfPermission(permission) == PackageManager.PERMISSION_GRANTED
            return Access(
                bluetooth = has(Manifest.permission.BLUETOOTH_CONNECT),
                statusNotification = has(Manifest.permission.POST_NOTIFICATIONS),
                notifications = context.packageName in NotificationManagerCompat.getEnabledListenerPackages(context),
                roughLocation = has(Manifest.permission.ACCESS_COARSE_LOCATION),
                location = has(Manifest.permission.ACCESS_FINE_LOCATION),
                locationAlways = has(Manifest.permission.ACCESS_BACKGROUND_LOCATION),
                calendar = has(Manifest.permission.READ_CALENDAR),
            )
        }
    }
}

@Composable
private fun OrbitApp(
    watch: WatchState,
    settings: Settings,
    isDark: Boolean,
    onToggleTheme: (Int) -> Unit,
) {
    val context = LocalContext.current
    val pagerState = rememberPagerState(pageCount = { Pivot.entries.size })
    val pivotListState = rememberLazyListState()
    var access by remember { mutableStateOf(Access.read(context)) }
    val messages = remember { SnackbarHostState() }
    val scope = rememberCoroutineScope()

    LaunchedEffect(pagerState.currentPage) {
        pivotListState.animateScrollToItem(pagerState.currentPage)
    }

    LifecycleResumeEffect(Unit) {
        access = Access.read(context)
        onPauseOrDispose { }
    }
    val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        access = Access.read(context)
        LinkService.start(context, quick = true)
        Hub.service?.settingsChanged()
    }
    val request: (Array<String>) -> Unit = { ask.launch(it) }
    val say: (String) -> Unit = { text -> scope.launch { messages.showSnackbar(text) } }

    Scaffold(
        containerColor = MaterialTheme.colorScheme.background,
        snackbarHost = { SnackbarHost(messages) },
        topBar = {
            Column(
                Modifier
                    .fillMaxWidth()
                    .background(MaterialTheme.colorScheme.background)
                    .statusBarsPadding()
                    .padding(top = 14.dp),
            ) {
                // Top tracked uppercase kicker + quick Dark/Light toggle
                Row(
                    Modifier.fillMaxWidth().padding(horizontal = 24.dp),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        "ORBIT",
                        style = MaterialTheme.typography.labelMedium.copy(letterSpacing = 2.4.sp),
                        color = MaterialTheme.colorScheme.primary,
                    )
                    Box(
                        Modifier
                            .defaultMinSize(minWidth = 48.dp, minHeight = 48.dp)
                            .clickable(role = Role.Button) { onToggleTheme(if (isDark) 2 else 1) },
                        contentAlignment = Alignment.CenterEnd,
                    ) {
                        Text(
                            if (isDark) "LIGHT" else "DARK",
                            style = MaterialTheme.typography.labelSmall.copy(letterSpacing = 1.6.sp),
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier
                                .border(1.dp, MaterialTheme.colorScheme.outlineVariant, RectangleShape)
                                .padding(horizontal = 10.dp, vertical = 4.dp),
                        )
                    }
                }

                // Authentic Windows Phone 8 / 10 giant lowercase horizontal Pivot header strip
                LazyRow(
                    state = pivotListState,
                    modifier = Modifier.fillMaxWidth(),
                    contentPadding = PaddingValues(start = 24.dp, end = 48.dp, top = 4.dp, bottom = 10.dp),
                    horizontalArrangement = Arrangement.spacedBy(24.dp),
                    verticalAlignment = Alignment.Bottom,
                ) {
                    itemsIndexed(Pivot.entries) { index, pivot ->
                        val active = pagerState.currentPage == index
                        Column(
                            Modifier.selectable(
                                selected = active,
                                interactionSource = remember { MutableInteractionSource() },
                                indication = null,
                                role = Role.Tab,
                            ) { scope.launch { pagerState.animateScrollToPage(index) } },
                        ) {
                            Text(
                                pivot.label,
                                fontFamily = Selawik,
                                fontWeight = FontWeight.Light,
                                fontSize = 42.sp,
                                lineHeight = 46.sp,
                                letterSpacing = (-1.0).sp,
                                color = MaterialTheme.colorScheme.onBackground,
                                modifier = Modifier.alpha(if (active) 1f else 0.34f),
                            )
                            Box(
                                Modifier
                                    .padding(top = 4.dp)
                                    .width(if (active) 36.dp else 0.dp)
                                    .height(3.dp)
                                    .background(MaterialTheme.colorScheme.primary),
                            )
                        }
                    }
                }
                HorizontalDivider(thickness = 1.dp, color = MaterialTheme.colorScheme.outlineVariant)
            }
        },
    ) { bars ->
        HorizontalPager(
            state = pagerState,
            beyondViewportPageCount = Pivot.entries.size - 1,
            modifier = Modifier
                .fillMaxSize()
                .padding(bars)
                .consumeWindowInsets(bars)
                .imePadding(),
        ) { page ->
            Column(
                Modifier
                    .fillMaxSize()
                    .verticalScroll(rememberScrollState())
                    .padding(top = 12.dp, bottom = 40.dp),
            ) {
                when (Pivot.entries[page]) {
                    Pivot.Home -> HomeTab(watch, access, settings, request, say)
                    Pivot.Alerts -> AlertsTab(watch, access, settings)
                    Pivot.Photos -> PhotosTab(watch)
                    Pivot.Watch -> WatchTab(watch, access, settings, request)
                }
            }
        }
    }
}

// ------------------------------------------------------- Metro shared pieces

/** Optional subtitle line below the Pivot header for secondary context. */
@Composable
fun Heading(below: String = "") {
    if (below.isNotEmpty()) {
        Text(
            below,
            Modifier.padding(start = 24.dp, end = 24.dp, top = 4.dp, bottom = 8.dp),
            style = MaterialTheme.typography.bodyLarge,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}

/** Tracked uppercase Metro section kicker in the active accent colour. */
@Composable
fun Section(title: String) {
    Text(
        title.uppercase(),
        Modifier.padding(start = 24.dp, end = 24.dp, top = 26.dp, bottom = 10.dp),
        style = MaterialTheme.typography.labelMedium.copy(letterSpacing = 2.0.sp),
        color = MaterialTheme.colorScheme.primary,
    )
}

/** Flat 0 dp Metro block with generous 24 dp horizontal screen margins. */
@Composable
fun Group(content: @Composable ColumnScope.() -> Unit) {
    Column(
        Modifier
            .padding(horizontal = 24.dp)
            .fillMaxWidth()
            .background(MaterialTheme.colorScheme.surfaceContainer, RectangleShape)
            .padding(vertical = 6.dp),
        content = content,
    )
}

@Composable
fun Note(text: String, modifier: Modifier = Modifier) {
    Text(
        text,
        modifier.padding(horizontal = 16.dp, vertical = 8.dp),
        style = MaterialTheme.typography.bodyMedium,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
    )
}

@Composable
fun Line(title: String, why: String = "", trailing: @Composable () -> Unit) {
    Row(
        Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 12.dp),
        horizontalArrangement = Arrangement.spacedBy(16.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Text(title, style = MaterialTheme.typography.bodyLarge, color = MaterialTheme.colorScheme.onSurface)
            if (why.isNotEmpty()) {
                Text(why, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
        trailing()
    }
}

/** Sharp 0 dp Windows Phone / Metro rectangular toggle switch. */
@Composable
fun MetroSwitch(
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
) {
    val accent = MaterialTheme.colorScheme.primary
    val ink = MaterialTheme.colorScheme.onSurface
    val dim = MaterialTheme.colorScheme.onSurfaceVariant
    val bg = MaterialTheme.colorScheme.background

    Box(
        modifier
            .minimumInteractiveComponentSize()
            .toggleable(value = checked, enabled = enabled, role = Role.Switch, onValueChange = onCheckedChange),
        contentAlignment = Alignment.Center,
    ) {
        Box(
            Modifier
                .alpha(if (enabled) 1f else 0.4f)
                .size(width = 52.dp, height = 24.dp)
                .border(2.dp, if (checked) accent else dim, RectangleShape)
                .background(bg, RectangleShape),
        ) {
            // Interior fill bar
            Box(
                Modifier
                    .fillMaxSize()
                    .padding(4.dp)
                    .background(if (checked) accent else Color.Transparent, RectangleShape),
            )
            // Crisp rectangular thumb
            Box(
                Modifier
                    .align(if (checked) Alignment.CenterEnd else Alignment.CenterStart)
                    .width(12.dp)
                    .height(24.dp)
                    .background(ink, RectangleShape),
            )
        }
    }
}

/** Sharp 0 dp Metro button: solid accent (primary) or 2 dp ink outline (secondary). */
@Composable
fun MetroButton(
    text: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    primary: Boolean = true,
    enabled: Boolean = true,
) {
    if (primary) {
        Button(
            onClick = onClick,
            enabled = enabled,
            modifier = modifier,
            shape = RectangleShape,
            contentPadding = PaddingValues(horizontal = 20.dp, vertical = 10.dp),
            colors = ButtonDefaults.buttonColors(
                containerColor = MaterialTheme.colorScheme.primary,
                contentColor = MaterialTheme.colorScheme.onPrimary,
            ),
        ) { Text(text, style = MaterialTheme.typography.labelLarge) }
    } else {
        OutlinedButton(
            onClick = onClick,
            enabled = enabled,
            modifier = modifier,
            shape = RectangleShape,
            border = BorderStroke(
                2.dp,
                if (enabled) MaterialTheme.colorScheme.onSurface else MaterialTheme.colorScheme.outlineVariant,
            ),
            contentPadding = PaddingValues(horizontal = 18.dp, vertical = 10.dp),
            colors = ButtonDefaults.outlinedButtonColors(contentColor = MaterialTheme.colorScheme.onSurface),
        ) { Text(text, style = MaterialTheme.typography.labelLarge) }
    }
}

@Composable
fun Step(title: String, why: String, done: Boolean, action: String, onClick: () -> Unit) = Line(title, why) {
    if (done) {
        Text("DONE", style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.primary)
    } else {
        MetroButton(action, onClick = onClick, primary = false)
    }
}

@Composable
fun SwitchLine(title: String, why: String, on: Boolean, enabled: Boolean = true, onChange: (Boolean) -> Unit) =
    Line(title, why) { MetroSwitch(checked = on, onCheckedChange = onChange, enabled = enabled) }

fun pair(context: Context, show: (IntentSender) -> Unit, paired: (String) -> Unit, failed: (String) -> Unit) {
    val filter = BluetoothLeDeviceFilter.Builder()
        .setNamePattern(Pattern.compile("^Orbit$"))
        .setScanFilter(ScanFilter.Builder().build())
        .build()
    val request = AssociationRequest.Builder().addDeviceFilter(filter).setSingleDevice(false).build()
    val manager = context.getSystemService(CompanionDeviceManager::class.java)
    try {
        manager.associate(request, context.mainExecutor, object : CompanionDeviceManager.Callback() {
            override fun onAssociationPending(intentSender: IntentSender) = show(intentSender)

            override fun onAssociationCreated(associationInfo: AssociationInfo) {
                val address = associationInfo.deviceMacAddress?.toString()?.uppercase()
                if (address != null) paired(address) else failed("Android did not say which watch was chosen.")
            }

            override fun onFailure(error: CharSequence?) = failed("No watch was paired. Make sure it is nearby, awake and not in Keys or MIDI mode.")
        })
    } catch (e: Exception) {
        failed("Pairing could not start: ${e.message}")
    }
}

fun forget(context: Context) {
    val manager = context.getSystemService(CompanionDeviceManager::class.java)
    for (association in manager.myAssociations) manager.disassociate(association.id)
}
