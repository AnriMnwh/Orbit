package com.anari.orbit

import android.Manifest
import android.content.BroadcastReceiver
import android.content.ContentUris
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.database.ContentObserver
import android.location.Location
import android.location.LocationManager
import android.os.BatteryManager
import android.os.Handler
import android.provider.CalendarContract
import android.util.Log
import com.anari.orbit.link.Agenda
import com.anari.orbit.link.AgendaEvent
import com.anari.orbit.link.Messages
import com.anari.orbit.link.Weather
import com.anari.orbit.link.WatchLink
import com.anari.orbit.link.WeatherReport
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import java.net.HttpURLConnection
import java.net.URL
import java.time.Instant
import java.time.LocalDate
import java.time.YearMonth
import java.time.ZoneId
import java.time.format.DateTimeFormatter
import kotlin.math.abs

/**
 * The things the phone looks up so the watch does not have to: weather, the
 * next calendar entries, roughly where it is, and the phone's own battery.
 *
 * Sent when the watch connects and about once an hour after that, so the
 * phone's radios are barely used. Runs on the link thread; the one internet
 * call runs on [scope].
 */
class DailyRelay(
    private val context: Context,
    private val settings: Settings,
    private val scope: CoroutineScope,
    private val handler: Handler,
    private val link: WatchLink,
) {
    /** The extras the watch's software knows. Weather needs none: the watch already reads it. */
    var caps: Set<String> = emptySet()

    /** How many calendar entries the watch wants and how far ahead, from its hello. */
    var agendaMax = 8
    var agendaDays = 2
    private var sentAgenda = ""

    private var watching = false
    private var watchingCalendar = false
    private var sentBattery = -100
    private var sentCharging = false
    private var weatherJob: Job? = null
    private var weatherGen = 0L

    private val hourly = Runnable { refresh() }
    private val calendarSettled = Runnable { sendAgenda() }

    private val calendarChanged = object : ContentObserver(handler) {
        override fun onChange(selfChange: Boolean) {
            // Calendar apps save in bursts; wait for the burst to end.
            handler.removeCallbacks(calendarSettled)
            handler.postDelayed(calendarSettled, 5000)
        }
    }

    private val batteryChanged = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) = sendBattery(intent, force = false)
    }

    fun start() {
        if (!watching) {
            watching = true
            context.registerReceiver(batteryChanged, IntentFilter(Intent.ACTION_BATTERY_CHANGED), null, handler, Context.RECEIVER_NOT_EXPORTED)
        }
        // A moment's grace so the watch's hello, which says what it understands, arrives first.
        handler.removeCallbacks(hourly)
        handler.postDelayed(hourly, 3000)
    }

    fun stop() {
        handler.removeCallbacks(hourly)
        handler.removeCallbacks(calendarSettled)
        weatherJob?.cancel()
        weatherJob = null
        weatherGen++
        if (watching) {
            watching = false
            context.unregisterReceiver(batteryChanged)
        }
        if (watchingCalendar) {
            watchingCalendar = false
            context.contentResolver.unregisterContentObserver(calendarChanged)
        }
        caps = emptySet()
        agendaMax = 8
        agendaDays = 2
        sentAgenda = ""
        sentBattery = -100
    }

    /** Sends everything afresh. Called on connect, hourly, and when a setting on the phone changes. */
    fun refresh() {
        handler.removeCallbacks(hourly)
        if (!link.up) return
        handler.postDelayed(hourly, 60 * 60 * 1000L)
        // Calendar access may have been granted since the watch connected.
        if (!watchingCalendar && has(Manifest.permission.READ_CALENDAR)) {
            watchingCalendar = true
            context.contentResolver.registerContentObserver(CalendarContract.Events.CONTENT_URI, true, calendarChanged)
        }
        sendReplies()
        sendAgenda()
        sendBattery(context.registerReceiver(null, IntentFilter(Intent.ACTION_BATTERY_CHANGED)), force = true)
        sendWeatherAndPlace()
    }

    // --------------------------------------------------------------- weather

    private fun sendWeatherAndPlace() {
        weatherJob?.cancel()
        weatherJob = null
        val gen = ++weatherGen
        val pinned = settings.loadWeatherCities()
        if (!settings.weatherOn && pinned.isEmpty()) {
            if (link.up && "weather2" in caps) link.send(Messages.weatherClear())
            Hub.state.update { it.copy(weather = "") }
            return
        }
        val here = if (settings.weatherOn) {
            lastPosition()?.takeIf {
                it.latitude.isFinite() && it.longitude.isFinite() &&
                    it.latitude in -90.0..90.0 && it.longitude in -180.0..180.0
            }
        } else null
        if (here == null && pinned.isEmpty()) {
            Hub.state.update { it.copy(weather = "Waiting for the phone's location") }
            return
        }
        val targets = ArrayList<Triple<String, Double, Double>>(3)
        if (here != null) {
            val latitude = Messages.coarse(here.latitude)
            val longitude = Messages.coarse(here.longitude)
            if ("place" in caps) link.send(Messages.place(latitude, longitude))
            targets += Triple("Current", latitude, longitude)
        }
        for (c in pinned) {
            if (targets.size >= 3) break
            targets += Triple(c.name, Messages.coarse(c.lat), Messages.coarse(c.lon))
        }
        weatherJob = scope.launch {
            val reports = targets.mapNotNull { (name, lat, lon) -> fetchWeather(lat, lon, name) }
            handler.post {
                if (gen != weatherGen) return@post
                if (reports.isNotEmpty() && link.up) {
                    if ("weather2" in caps) {
                        reports.forEachIndexed { idx, rep ->
                            link.send(Messages.weather2(idx, reports.size, rep))
                        }
                    } else {
                        link.send(Messages.weather(reports[0]))
                    }
                }
                Hub.state.update { it.copy(weather = reports.firstOrNull()?.summary ?: "Weather is not available right now") }
            }
        }
    }

    /** The most recent position any app has already found; this never switches GPS on. */
    private fun lastPosition(): Location? {
        if (!has(Manifest.permission.ACCESS_COARSE_LOCATION)) return null
        val manager = context.getSystemService(LocationManager::class.java) ?: return null
        return manager.allProviders.mapNotNull {
            try {
                manager.getLastKnownLocation(it)
            } catch (e: SecurityException) {
                null
            }
        }.maxByOrNull { it.time }
    }

    /** One small request to Open-Meteo, which needs no account. The position is already blurred. */
    private fun fetchWeather(latitude: Double, longitude: Double, city: String = "Current"): WeatherReport? {
        val url = "https://api.open-meteo.com/v1/forecast?latitude=$latitude&longitude=$longitude" +
            "&current=temperature_2m,apparent_temperature,relative_humidity_2m,surface_pressure,wind_speed_10m,weather_code" +
            "&hourly=temperature_2m,precipitation_probability,surface_pressure" +
            "&daily=temperature_2m_max,temperature_2m_min&timezone=auto&forecast_days=2"
        val connection = URL(url).openConnection() as HttpURLConnection
        return try {
            connection.connectTimeout = 15_000
            connection.readTimeout = 15_000
            if (connection.responseCode != 200) null
            else connection.inputStream.use { input ->
                val out = java.io.ByteArrayOutputStream()
                val buf = ByteArray(4096)
                var total = 0
                while (true) {
                    val n = input.read(buf)
                    if (n <= 0) break
                    total += n
                    if (total > 192 * 1024) return@use null
                    out.write(buf, 0, n)
                }
                Weather.parse(out.toByteArray().toString(Charsets.UTF_8), city)
            }
        } catch (e: Exception) {
            Log.i(TAG, "weather: $e")
            null
        } finally {
            connection.disconnect()
        }
    }

    // -------------------------------------------------------------- calendar

    private fun sendAgenda() {
        if (!link.up) return
        val allowed = settings.calendarOn && has(Manifest.permission.READ_CALENDAR)
        val now = System.currentTimeMillis()
        val max = agendaMax
        val days = agendaDays
        // The calendar query can be slow; it runs off the link thread and the result comes back to it.
        scope.launch {
            val events = if (allowed) {
                Agenda.upcoming(calendar(now - DAY, now + (days + 1) * DAY), now, ZoneId.systemDefault(), max, days)
            } else {
                emptyList()
            }
            handler.post { showAgenda(events) }
        }
    }

    private fun showAgenda(events: List<AgendaEvent>) {
        if (!link.up) return
        if ("agenda" in caps) {
            // A long list is a lot of radio; say it again only when it has changed.
            val lines = Messages.agenda(events)
            val text = lines.joinToString("\n")
            if (text != sentAgenda) {
                sentAgenda = text
                lines.forEach(link::send)
            }
        }
        Hub.state.update { it.copy(nextEvent = events.firstOrNull()?.let(::describe) ?: "") }
        sendBusy(YearMonth.now())
    }

    /** One date's entries, when the watch's month view is tapped on a day. Nothing is sent while the calendar is off. */
    fun sendDay(date: LocalDate) {
        if ("day" !in caps || !link.up || !settings.calendarOn || !has(Manifest.permission.READ_CALENDAR)) return
        val zone = ZoneId.systemDefault()
        val from = date.atStartOfDay(zone).toInstant().toEpochMilli()
        scope.launch {
            val lines = Messages.day(date, Agenda.onDate(calendar(from - DAY, from + 2 * DAY), date, zone))
            handler.post { if (link.up) lines.forEach(link::send) }
        }
    }

    /**
     * Which days of a month have something on, for the dots in the watch's
     * month view. Sent for this month alongside the agenda, and for any month
     * the watch asks about. Nothing is sent while the calendar is off.
     */
    fun sendBusy(month: YearMonth) {
        if ("busy" !in caps || !link.up || !settings.calendarOn || !has(Manifest.permission.READ_CALENDAR)) return
        val zone = ZoneId.systemDefault()
        val from = month.atDay(1).atStartOfDay(zone).toInstant().toEpochMilli()
        val to = month.plusMonths(1).atDay(1).atStartOfDay(zone).toInstant().toEpochMilli()
        scope.launch {
            val message = Messages.busy(month, Agenda.busyDays(calendar(from - DAY, to + DAY), month, zone))
            handler.post { if (link.up) link.send(message) }
        }
    }

    /**
     * Calendar entries between two moments, leaving out anything declined.
     * Callers ask for a day either side of what they want: all-day entries are
     * filed under UTC midnights, which can sit most of a day away from the
     * phone's own midnight.
     */
    private fun calendar(fromMs: Long, toMs: Long): List<Agenda.Row> {
        val window = CalendarContract.Instances.CONTENT_URI.buildUpon().also {
            ContentUris.appendId(it, fromMs)
            ContentUris.appendId(it, toMs)
        }.build()
        val columns = arrayOf(
            CalendarContract.Instances.BEGIN,
            CalendarContract.Instances.END,
            CalendarContract.Instances.TITLE,
            CalendarContract.Instances.EVENT_LOCATION,
            CalendarContract.Instances.ALL_DAY,
            CalendarContract.Instances.SELF_ATTENDEE_STATUS,
        )
        val found = ArrayList<Agenda.Row>()
        try {
            context.contentResolver.query(
                window, columns, "${CalendarContract.Instances.VISIBLE} = 1", null, "${CalendarContract.Instances.BEGIN} ASC",
            )?.use { rows ->
                while (rows.moveToNext() && found.size < 2000) {
                    if (rows.getInt(5) == CalendarContract.Attendees.ATTENDEE_STATUS_DECLINED) continue
                    found += Agenda.Row(
                        beginMs = rows.getLong(0),
                        endMs = rows.getLong(1),
                        title = rows.getString(2).orEmpty(),
                        place = rows.getString(3).orEmpty(),
                        allDay = rows.getInt(4) != 0,
                    )
                }
            }
        } catch (e: Exception) {
            Log.w(TAG, "calendar: $e")
        }
        return found
    }

    private fun describe(event: AgendaEvent): String {
        val title = event.title.ifBlank { "Busy" }
        if (event.allDay) return "$title, all day"
        val time = DateTimeFormatter.ofPattern("EEE HH:mm").format(Instant.ofEpochSecond(event.start).atZone(ZoneId.systemDefault()))
        return "$title, $time"
    }

    // ------------------------------------------------ battery, quick replies

    private fun sendBattery(intent: Intent?, force: Boolean) {
        if (intent == null || "phone" !in caps || !link.up) return
        val scale = intent.getIntExtra(BatteryManager.EXTRA_SCALE, 100).coerceAtLeast(1)
        val percent = intent.getIntExtra(BatteryManager.EXTRA_LEVEL, 0) * 100 / scale
        val charging = intent.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) != 0
        // The system reports every percent; the watch only needs the broad picture.
        if (!force && charging == sentCharging && abs(percent - sentBattery) < 5) return
        sentBattery = percent
        sentCharging = charging
        link.send(Messages.phone(percent, charging))
    }

    fun sendReplies() {
        if ("replies" in caps && link.up) link.send(Messages.replies(settings.quickReplies))
    }

    private fun has(permission: String) = context.checkSelfPermission(permission) == PackageManager.PERMISSION_GRANTED

    private companion object {
        const val TAG = "OrbitDaily"
        const val DAY = 24 * 60 * 60 * 1000L
    }
}
