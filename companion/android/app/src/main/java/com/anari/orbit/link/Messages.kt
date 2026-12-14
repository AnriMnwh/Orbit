package com.anari.orbit.link

import org.json.JSONArray
import org.json.JSONObject
import java.time.Instant
import java.time.LocalDate
import java.time.YearMonth
import java.time.ZoneId
import java.time.ZoneOffset
import java.util.TreeMap
import java.util.TreeSet
import kotlin.math.roundToInt

/** One calendar entry as the watch needs it. Times are seconds since 1970, UTC. */
data class AgendaEvent(val start: Long, val end: Long, val title: String, val place: String, val allDay: Boolean)

/** Chooses which calendar entries the watch should hear about. */
object Agenda {
    /**
     * A calendar entry as Android hands it over, times in milliseconds. A
     * timed entry is a real moment. An all-day entry is not: it runs from
     * midnight UTC on its first date to midnight UTC after its last, whatever
     * the phone's own time zone.
     */
    data class Row(val beginMs: Long, val endMs: Long, val title: String, val place: String, val allDay: Boolean)

    /**
     * What is on from now through the next [days] days, soonest first, at
     * most [limit]. All-day entries are judged by the calendar date where the
     * phone is, so today's stays listed until local midnight rather than
     * vanishing early or late.
     */
    fun upcoming(rows: List<Row>, nowMs: Long, zone: ZoneId, limit: Int = 8, days: Int = 2): List<AgendaEvent> {
        val today = Instant.ofEpochMilli(nowMs).atZone(zone).toLocalDate()
        val horizon = nowMs + days * 24 * 60 * 60 * 1000L
        val lastDate = today.plusDays(days - 1L)

        fun firstDate(row: Row) = utcDate(row.beginMs)
        fun dateAfter(row: Row) = maxOf(utcDate(row.endMs), firstDate(row).plusDays(1))
        fun sortKey(row: Row) =
            if (row.allDay) maxOf(firstDate(row), today).atStartOfDay(zone).toInstant().toEpochMilli() else row.beginMs

        return rows
            .filter { row ->
                if (row.allDay) firstDate(row) <= lastDate && dateAfter(row) > today
                else row.endMs > nowMs && row.beginMs < horizon
            }
            .sortedWith(compareBy<Row>(::sortKey).thenBy { !it.allDay })
            .take(limit)
            .map { AgendaEvent(it.beginMs / 1000, it.endMs / 1000, it.title, it.place, it.allDay) }
    }

    /**
     * The days of [month], by the phone's own calendar, that have something
     * on. An entry that runs over several days marks each of them; one that
     * ends exactly at midnight does not mark the day that follows.
     */
    fun busyDays(rows: List<Row>, month: YearMonth, zone: ZoneId): List<Int> {
        val days = TreeSet<Int>()
        for (row in rows) {
            val (first, last) = dates(row, zone)
            var day = maxOf(first, month.atDay(1))
            val stop = minOf(last, month.atEndOfMonth())
            while (!day.isAfter(stop)) {
                days += day.dayOfMonth
                day = day.plusDays(1)
            }
        }
        return days.toList()
    }

    /** Everything that touches one date, by the same test as [busyDays]: all-day entries first, then by start. */
    fun onDate(rows: List<Row>, date: LocalDate, zone: ZoneId, limit: Int = 12): List<AgendaEvent> = rows
        .filter { row -> dates(row, zone).let { (first, last) -> !date.isBefore(first) && !date.isAfter(last) } }
        .sortedWith(compareBy<Row> { !it.allDay }.thenBy { it.beginMs })
        .take(limit)
        .map { AgendaEvent(it.beginMs / 1000, it.endMs / 1000, it.title, it.place, it.allDay) }

    /** The first and last phone-local dates an entry touches. */
    private fun dates(row: Row, zone: ZoneId): Pair<LocalDate, LocalDate> =
        if (row.allDay) {
            val first = utcDate(row.beginMs)
            first to maxOf(utcDate(row.endMs), first.plusDays(1)).minusDays(1)
        } else {
            Instant.ofEpochMilli(row.beginMs).atZone(zone).toLocalDate() to
                Instant.ofEpochMilli(maxOf(row.endMs - 1, row.beginMs)).atZone(zone).toLocalDate()
        }

    private fun utcDate(ms: Long): LocalDate = Instant.ofEpochMilli(ms).atZone(ZoneOffset.UTC).toLocalDate()
}

/** A user-pinned city for multi-city weather sync. */
data class WeatherCity(val name: String, val lat: Double, val lon: Double)

/** Today's weather. Temperatures in Celsius; [code] is the World Meteorological Organization's weather code. */
data class WeatherReport(
    val temp: Double,
    val high: Double,
    val low: Double,
    val code: Int,
    val city: String = "Current",
    val feelsLike: Double = temp,
    val humidity: Int = -1,
    val windKmh: Int = -1,
    val pressureHpa: Int = 0,
    val pressureTrend: Int = 0,
    val hourStart: Int = 0,
    val hourTemps: List<Int> = emptyList(),
    val hourPops: List<Int> = emptyList(),
) {
    val text get() = Weather.describe(code)
    val summary get() = if (temp.isFinite()) "${temp.roundToInt()}°, ${text.lowercase()}" else text
}

object Weather {
    /** Reads Open-Meteo's forecast reply. Null when it is not what was asked for. */
    fun parse(body: String, city: String = "Current"): WeatherReport? = try {
        val json = JSONObject(body)
        val now = json.getJSONObject("current")
        val day = json.getJSONObject("daily")
        val temp = now.getDouble("temperature_2m")
        val high = day.getJSONArray("temperature_2m_max").getDouble(0)
        val low = day.getJSONArray("temperature_2m_min").getDouble(0)
        if (!temp.isFinite() || !high.isFinite() || !low.isFinite()) null
        else {
            val feelsRaw = now.optDouble("apparent_temperature", temp)
            val feels = if (feelsRaw.isFinite()) feelsRaw else temp
            val humRaw = now.optDouble("relative_humidity_2m", Double.NaN)
            val hum = if (humRaw.isFinite()) humRaw.roundToInt().coerceIn(0, 100) else -1
            val wndRaw = now.optDouble("wind_speed_10m", Double.NaN)
            val wnd = if (wndRaw.isFinite()) wndRaw.roundToInt().coerceIn(0, 300) else -1
            val prsRaw = now.optDouble("surface_pressure", Double.NaN)
            val prs = if (prsRaw.isFinite()) prsRaw.roundToInt().coerceIn(0, 1200) else 0

            val curTime = if (!now.isNull("time")) now.optString("time", "") else ""
            val curHourPrefix = if (curTime.length >= 13) curTime.substring(0, 13) else ""
            val curHour = if (curTime.length >= 13) curTime.substring(11, 13).toIntOrNull()?.coerceIn(0, 23) ?: 0 else 0

            var trend = 0
            val hourTemps = ArrayList<Int>(12)
            val hourPops = ArrayList<Int>(12)
            val hourly = json.optJSONObject("hourly")
            if (hourly != null) {
                val times = hourly.optJSONArray("time")
                val temps = hourly.optJSONArray("temperature_2m")
                val pops = hourly.optJSONArray("precipitation_probability")
                val presses = hourly.optJSONArray("surface_pressure")
                if (times != null && temps != null && times.length() > 0) {
                    var startIdx = if (curHourPrefix.isEmpty()) 0 else -1
                    if (curHourPrefix.isNotEmpty()) {
                        for (i in 0 until times.length()) {
                            val ts = if (!times.isNull(i)) times.optString(i, "") else ""
                            if (ts.startsWith(curHourPrefix)) {
                                startIdx = i
                                break
                            }
                        }
                    }
                    if (startIdx >= 0) {
                        val count = minOf(12, temps.length() - startIdx)
                        for (k in 0 until count) {
                            val tv = temps.optDouble(startIdx + k, temp)
                            hourTemps += (if (tv.isFinite()) tv else temp).roundToInt().coerceIn(-90, 90)
                            val pv = pops?.optDouble(startIdx + k, 0.0) ?: 0.0
                            hourPops += (if (pv.isFinite()) pv else 0.0).roundToInt().coerceIn(0, 100)
                        }
                        if (presses != null && startIdx + 3 < presses.length() && startIdx < presses.length()) {
                            val p0 = presses.optDouble(startIdx, Double.NaN)
                            val p3 = presses.optDouble(startIdx + 3, Double.NaN)
                            if (p0.isFinite() && p3.isFinite()) {
                                trend = when {
                                    p3 - p0 >= 1.5 -> 1
                                    p3 - p0 <= -1.5 -> -1
                                    else -> 0
                                }
                            }
                        }
                    }
                }
            }
            WeatherReport(
                temp = temp,
                high = high,
                low = low,
                code = now.optInt("weather_code", -1),
                city = Link.clipUtf8(city.trim().ifEmpty { "Current" }, 23),
                feelsLike = feels,
                humidity = hum,
                windKmh = wnd,
                pressureHpa = prs,
                pressureTrend = trend,
                hourStart = curHour,
                hourTemps = hourTemps,
                hourPops = hourPops,
            )
        }
    } catch (e: Exception) {
        null
    }

    /** Short enough for the watch's 23-character weather line. */
    fun describe(code: Int): String = when (code) {
        0 -> "Clear"
        1 -> "Mostly clear"
        2 -> "Partly cloudy"
        3 -> "Overcast"
        45, 48 -> "Fog"
        51, 53, 55 -> "Drizzle"
        56, 57 -> "Freezing drizzle"
        61 -> "Light rain"
        63 -> "Rain"
        65 -> "Heavy rain"
        66, 67 -> "Freezing rain"
        71 -> "Light snow"
        73 -> "Snow"
        75 -> "Heavy snow"
        77 -> "Snow grains"
        80, 81 -> "Showers"
        82 -> "Heavy showers"
        85, 86 -> "Snow showers"
        95 -> "Thunderstorm"
        96, 99 -> "Thunder and hail"
        else -> "Weather"
    }
}

/** Messages the phone sends beyond the ones in Protocol.kt. See companion/PROTOCOL.md. */
object Messages {
    /** The watch already reads this one (it is Gadgetbridge's), with temperatures in kelvin. */
    fun weather(report: WeatherReport): JSONObject = JSONObject().put("t", "weather")
        .put("temp", kelvin(report.temp)).put("hi", kelvin(report.high)).put("lo", kelvin(report.low))
        .put("txt", report.text)

    /** Rich multi-city weather with 12-hour curve and barometer (one line per city). */
    fun weather2(slot: Int, total: Int, report: WeatherReport): JSONObject = JSONObject()
        .put("t", "weather2")
        .put("i", slot.coerceIn(0, 2))
        .put("tot", total.coerceIn(1, 3))
        .put("city", Link.clipUtf8(report.city.trim().ifEmpty { "Current" }, 23))
        .put("temp", safeC(report.temp))
        .put("hi", safeC(report.high))
        .put("lo", safeC(report.low))
        .put("fl", safeC(report.feelsLike))
        .put("hum", report.humidity.coerceIn(-1, 100))
        .put("wnd", report.windKmh.coerceIn(-1, 300))
        .put("prs", report.pressureHpa.coerceIn(0, 1200))
        .put("tr", report.pressureTrend.coerceIn(-1, 1))
        .put("code", if (report.code in 0..99) report.code else 255)
        .put("txt", Link.clipUtf8(report.text, 23))
        .put("h0", report.hourStart.coerceIn(0, 23))
        .put("ht", JSONArray(report.hourTemps.take(12).map { it.coerceIn(-90, 90) }))
        .put("hp", JSONArray(report.hourPops.take(12).map { it.coerceIn(0, 100) }))

    fun weatherClear(): JSONObject = JSONObject().put("t", "weather2").put("tot", 0)

    private fun safeC(celsius: Double) =
        if (celsius.isFinite()) celsius.roundToInt().coerceIn(-90, 90) else 0

    private fun kelvin(celsius: Double) =
        if (celsius.isFinite()) ((celsius.coerceIn(-100.0, 100.0) + 273.15) * 100).roundToInt() / 100.0 else 273.15

    /** Roughly where the phone is, to the nearest kilometre or so, for sunrise and sunset. */
    fun place(latitude: Double, longitude: Double): JSONObject = JSONObject().put("t", "place")
        .put("lat", if (latitude.isFinite()) coarse(latitude.coerceIn(-90.0, 90.0)) else 0.0)
        .put("lon", if (longitude.isFinite()) coarse(longitude.coerceIn(-180.0, 180.0)) else 0.0)

    fun coarse(degrees: Double) = if (degrees.isFinite()) (degrees.coerceIn(-180.0, 180.0) * 100).roundToInt() / 100.0 else 0.0

    /**
     * The next few calendar entries, one line each so no line grows too long.
     * Line 0 tells the watch to forget the old list. An empty calendar is one
     * line with "n":0.
     */
    fun agenda(events: List<AgendaEvent>): List<JSONObject> {
        if (events.isEmpty()) return listOf(JSONObject().put("t", "agenda").put("i", 0).put("n", 0))
        return events.mapIndexed { i, event -> entry("agenda", i, events.size, event) }
    }

    /** One date's entries, in answer to the watch asking for that date. Same lines as [agenda], each naming the date. */
    fun day(date: LocalDate, events: List<AgendaEvent>): List<JSONObject> {
        if (events.isEmpty()) return listOf(JSONObject().put("t", "day").put("date", date.toString()).put("n", 0))
        return events.mapIndexed { i, event -> entry("day", i, events.size, event).put("date", date.toString()) }
    }

    private fun entry(kind: String, index: Int, count: Int, event: AgendaEvent): JSONObject =
        JSONObject().put("t", kind).put("i", index).put("n", count)
            .put("s", event.start).put("e", event.end)
            .put("title", Link.clipUtf8(event.title.ifBlank { "Busy" }, 40))
            .put("loc", Link.clipUtf8(event.place, 30))
            .put("allday", event.allDay)

    /** The quick replies offered under a notification. At most five, each short enough for a chip. */
    fun replies(list: List<String>): JSONObject = JSONObject().put("t", "replies")
        .put("list", JSONArray(list.map { Link.clipUtf8(it.trim(), 24) }.filter { it.isNotEmpty() }.take(5)))

    fun phone(battery: Int, charging: Boolean): JSONObject =
        JSONObject().put("t", "phone").put("bat", battery).put("chg", charging)

    /** "Find my watch": the watch already answers this one by ringing. */
    fun find(on: Boolean): JSONObject = JSONObject().put("t", "find").put("n", on)

    /** Changes one of the watch's settings from the phone. */
    fun configure(key: String, value: Any): JSONObject {
        val v = if (value is Collection<*>) JSONArray(value) else value
        return JSONObject().put("t", "cfg").put("set", JSONObject().put(key, v))
    }

    fun photo(key: String, bytes: ByteArray): JSONObject = JSONObject().put("t", "blob").put("kind", "photo")
        .put("key", key).put("len", bytes.size).put("crc", Link.crc32Hex(bytes))

    fun photoDelete(name: String): JSONObject = JSONObject().put("t", "photos").put("n", "delete").put("name", name)

    /** The days of a month that have something on, for the dots in the watch's calendar. */
    fun busy(month: YearMonth, days: List<Int>): JSONObject =
        JSONObject().put("t", "busy").put("month", month.toString()).put("days", JSONArray(days))

    fun notes(items: List<NoteItem>): JSONObject = JSONObject().put("t", "notes").put(
        "list",
        JSONArray(
            items.take(16).map {
                JSONObject().put("t", Link.clipUtf8(it.text.trim(), 38)).put("d", it.done)
            },
        ),
    )

    fun hooks(items: List<WebhookItem>): JSONObject = JSONObject().put("t", "hooks").put(
        "list",
        JSONArray(
            items.take(6).map {
                JSONObject()
                    .put("l", Link.clipUtf8(it.label.trim().ifEmpty { "Action" }, 15))
                    .put("u", Link.clipUtf8(it.url.trim(), 126))
                    .put("m", it.method.coerceIn(0, 1))
            },
        ),
    )

    /** Legacy v1 compact list (fits 6 max-length faces well inside Link.MAX_LINE = 1000 B). */
    fun customFaces(items: List<CustomFaceItem>): JSONObject = JSONObject().put("t", "cfaces").put(
        "list",
        JSONArray(
            items.take(6).map {
                JSONObject()
                    .put("n", Link.clipUtf8(it.name.trim().ifEmpty { "Custom" }, 15))
                    .put("s", it.style.coerceIn(0, 3))
                    .put("a", it.accent.coerceIn(0, WatchConfig.ACCENTS.lastIndex))
                    .put("p", it.photoIdx.coerceIn(0, 60))
                    .put("d", it.showDate)
                    .put("c", it.showComps)
                    .put("b", CustomFaceItem.sanitizeHex(it.bgHex, "#000000"))
            },
        ),
    )

    /** Single custom face slot message for Studio live preview or per-slot save. */
    fun customFaceSlot(
        slot: Int,
        total: Int,
        face: CustomFaceItem,
        live: Boolean = false,
        use: Boolean = false,
        save: Boolean = !live,
    ): JSONObject = face.toWireJson()
        .put("t", "cface")
        .put("i", slot.coerceIn(0, 5))
        .put("tot", total.coerceIn(1, 6))
        .put("live", live)
        .put("use", use)
        .put("save", save)

    /** Ends a transient Studio live preview and restores the watch's saved face. */
    fun customFacePreviewEnd(): JSONObject = JSONObject().put("t", "cface").put("cancel", true)

    /** Single Internet Radio station slot for per-slot BLE sync (well under Link.MAX_LINE). */
    fun radioSlot(slot: Int, total: Int, station: RadioStation, save: Boolean): JSONObject {
        val cleanUrl = station.url.trim()
        require(RadioStation.isValidUrl(cleanUrl)) { "Invalid radio stream URL" }
        return JSONObject()
            .put("t", "radio")
            .put("i", slot.coerceIn(0, RadioStation.MAX - 1))
            .put("tot", total.coerceIn(1, RadioStation.MAX))
            .put("n", Link.clipUtf8(station.name.trim().ifEmpty { "Station" }, 23))
            .put("g", Link.clipUtf8(station.genre.trim(), 15))
            .put("u", cleanUrl)
            .put("save", save)
    }

    /** Clears all Internet Radio stations on the watch. */
    fun radioClear(): JSONObject = JSONObject().put("t", "radio").put("tot", 0)
}

data class RadioStation(val name: String, val genre: String, val url: String) {
    fun toWireJson(): JSONObject {
        val cleanUrl = url.trim()
        require(isValidUrl(cleanUrl)) { "Invalid radio stream URL" }
        return JSONObject()
            .put("n", Link.clipUtf8(name.trim().ifEmpty { "Station" }, 23))
            .put("g", Link.clipUtf8(genre.trim(), 15))
            .put("u", cleanUrl)
    }

    companion object {
        const val MAX = 12
        private val PLAYLIST_EXTS = listOf(".m3u8", ".m3u", ".pls", ".xspf", ".asx")

        val DEFAULTS = listOf(
            RadioStation("Groove Salad", "Ambient", "https://ice1.somafm.com/groovesalad-128-mp3"),
            RadioStation("Drone Zone", "Space", "https://ice1.somafm.com/dronezone-128-mp3"),
            RadioStation("DEF CON Radio", "Electronic", "https://ice1.somafm.com/defcon-128-mp3"),
            RadioStation("Sonic Universe", "Nu Jazz", "https://ice1.somafm.com/sonicuniverse-128-mp3"),
        )

        fun isValidUrl(raw: String): Boolean {
            val u = raw.trim()
            if (!u.startsWith("http://", ignoreCase = true) && !u.startsWith("https://", ignoreCase = true)) return false
            val bytes = u.toByteArray(Charsets.UTF_8)
            if (bytes.size < 10 || bytes.size > 127) return false
            return u.none { it.code <= 0x20 || it.code == 0x7F }
        }

        fun isPlaylistUrl(raw: String): Boolean {
            val path = raw.trim().substringBefore('?').substringBefore('#').lowercase()
            return PLAYLIST_EXTS.any { path.endsWith(it) }
        }

        /** True when a Radio Browser entry is a direct MP3/AAC stream the watch decoder can play. */
        fun isCompatibleStream(url: String, codec: String, hls: Int): Boolean {
            if (hls != 0) return false
            if (!isValidUrl(url) || isPlaylistUrl(url)) return false
            val c = codec.trim().lowercase()
            return c.contains("mp3") || c.contains("aac")
        }

        private fun cleanStr(o: JSONObject, key: String): String {
            val v = o.opt(key)
            return if (v == null || v === JSONObject.NULL) "" else v.toString().trim()
        }

        fun fromWireJson(o: JSONObject): RadioStation? {
            val u = cleanStr(o, "u")
            if (!isValidUrl(u)) return null
            val n = Link.clipUtf8(cleanStr(o, "n").ifEmpty { "Station" }, 23)
            val g = Link.clipUtf8(cleanStr(o, "g"), 15)
            return RadioStation(n, g, u)
        }
    }
}

data class NoteItem(val text: String, val done: Boolean = false)

data class WebhookItem(val label: String, val url: String, val method: Int = 0)

data class CustomFaceItem(
    val name: String,
    val style: Int = 0,
    val accent: Int = 0,
    val photoIdx: Int = 0,
    val showDate: Boolean = true,
    val showComps: Boolean = true,
    val bgHex: String = "#000000",
    val fx: Int = 0,
    val showSec: Boolean = true,
    val rimBind: Int = 0,
    val rimText: String = "",
    val clockX: Int = 0,
    val clockY: Int = 0,
    val dateX: Int = 0,
    val dateY: Int = 0,
    val compY: Int = 0,
    val clockScale: Int = 100,
    val accentHex: String = "",
) {
    fun toWireJson(): JSONObject = JSONObject()
        .put("n", Link.clipUtf8(name.trim().ifEmpty { "Custom" }, 15))
        .put("s", style.coerceIn(0, LAYOUTS.lastIndex))
        .put("a", accent.coerceIn(0, WatchConfig.ACCENTS.lastIndex))
        .put("p", photoIdx.coerceIn(0, 60))
        .put("d", showDate)
        .put("c", showComps)
        .put("b", sanitizeHex(bgHex, "#000000"))
        .put("fx", fx.coerceIn(0, FX_NAMES.lastIndex))
        .put("sec", showSec)
        .put("rb", rimBind.coerceIn(0, RIM_BINDS.lastIndex))
        .put("cx", clockX.coerceIn(-60, 60))
        .put("cy", clockY.coerceIn(-70, 70))
        .put("dx", dateX.coerceIn(-60, 60))
        .put("dy", dateY.coerceIn(-80, 80))
        .put("ky", compY.coerceIn(-80, 45))
        .put("sc", clockScale.coerceIn(70, 120))
        .apply {
            val ah = sanitizeHex(accentHex, "")
            if (ah.isNotEmpty()) put("ah", ah)
            val rt = Link.clipUtf8(rimText.trim(), 23)
            if (rt.isNotEmpty()) put("rt", rt)
        }

    fun toShareJson(): String = toWireJson().put("orbitface", 2).toString(2)

    companion object {
        val LAYOUTS = listOf("Digital", "Compact", "Analog", "Minimal", "LCD", "Neon", "Flip", "Dot", "Comet")
        val FX_NAMES = listOf("None", "Stars", "Meteors", "Grid", "Halo")
        val RIM_BINDS = listOf("Off", "Date", "Battery", "Steps", "Weather", "Custom")

        fun sanitizeHex(raw: String, fallback: String): String {
            val s = raw.trim()
            val normalized = if (Regex("^[0-9a-fA-F]{6}$").matches(s)) "#$s" else s
            return if (Regex("^#[0-9a-fA-F]{6}$").matches(normalized)) normalized.uppercase() else fallback
        }

        private fun JSONObject.optStr(key: String): String? =
            opt(key)?.takeUnless { it === JSONObject.NULL }?.toString()

        fun fromWireJson(o: JSONObject): CustomFaceItem = CustomFaceItem(
            name = (o.optStr("n") ?: o.optStr("name") ?: "Custom").trim().ifEmpty { "Custom" }.take(15),
            style = o.optInt("s", o.optInt("style", 0)).coerceIn(0, LAYOUTS.lastIndex),
            accent = o.optInt("a", o.optInt("accent", 0)).coerceIn(0, WatchConfig.ACCENTS.lastIndex),
            photoIdx = o.optInt("p", o.optInt("photo_idx", 0)).coerceIn(0, 60),
            showDate = o.optBoolean("d", o.optBoolean("show_date", true)),
            showComps = o.optBoolean("c", o.optBoolean("show_comps", true)),
            bgHex = sanitizeHex(o.optStr("b") ?: o.optStr("bg") ?: "#000000", "#000000"),
            fx = o.optInt("fx", 0).coerceIn(0, FX_NAMES.lastIndex),
            showSec = o.optBoolean("sec", o.optBoolean("show_sec", true)),
            rimBind = o.optInt("rb", o.optInt("rim_bind", 0)).coerceIn(0, RIM_BINDS.lastIndex),
            rimText = (o.optStr("rt") ?: o.optStr("rim_text") ?: "").take(23),
            clockX = o.optInt("cx", o.optInt("clock_x", 0)).coerceIn(-60, 60),
            clockY = o.optInt("cy", o.optInt("clock_y", 0)).coerceIn(-70, 70),
            dateX = o.optInt("dx", o.optInt("date_x", 0)).coerceIn(-60, 60),
            dateY = o.optInt("dy", o.optInt("date_y", 0)).coerceIn(-80, 80),
            compY = o.optInt("ky", o.optInt("comp_y", 0)).coerceIn(-80, 45),
            clockScale = o.optInt("sc", o.optInt("clock_scale", 100)).coerceIn(70, 120),
            accentHex = sanitizeHex(o.optStr("ah") ?: o.optStr("accent_hex") ?: "", ""),
        )

        val TEMPLATES = listOf(
            CustomFaceItem("Comet", style = 8, accent = 2, bgHex = "#000000", fx = 1, showDate = true, showComps = false, showSec = true, rimBind = 1),
            CustomFaceItem("Cyber Neon", style = 5, accent = 0, bgHex = "#06020A", fx = 3, showDate = true, showComps = true, showSec = true, rimBind = 2),
            CustomFaceItem("Retro LCD", style = 4, accent = 3, bgHex = "#040A04", fx = 0, showDate = true, showComps = true, showSec = true, rimBind = 3),
            CustomFaceItem("Split Flap", style = 6, accent = 1, bgHex = "#0A0A0A", fx = 4, showDate = true, showComps = true, showSec = false, rimBind = 4),
            CustomFaceItem("Dot Matrix", style = 7, accent = 6, bgHex = "#000000", fx = 0, showDate = true, showComps = false, showSec = true, rimBind = 1),
            CustomFaceItem("Starfield", style = 3, accent = 7, bgHex = "#02040C", fx = 2, showDate = true, showComps = false, showSec = true, rimBind = 5, rimText = "ORBIT"),
        )
    }
}

/** The watch's own settings, as it reports them. Unknown until the watch sends its first "cfg". */
data class WatchConfig(
    val brightness: Int = 70,
    val doNotDisturb: Boolean = false,
    val clock24: Boolean = false,
    val raiseToWake: Boolean = true,
    val sound: Boolean = true,
    /** 0 off, 1 clock, 2 photos. Matches firmware default (AOD_CLOCK = 1). */
    val alwaysOn: Int = 1,
    val timeoutSeconds: Int = 12,
    val stepGoal: Int = 8000,
    /** Index into [FACES]. */
    val face: Int = 0,
    /** Index into [ACCENTS]. */
    val accent: Int = 0,
    val compLeft: Int = 0,
    val compRight: Int = 1,
    val faces: List<Int> = listOf(0, 1, 2, 3, 4, 5),
    val styles: List<Int> = listOf(0, 0, 0, 0, 0, 0),
    val tiles: List<Int> = listOf(1, 2, 3, 4, 5, 7),
    val tilesReported: Boolean = false,
    val gridLauncher: Boolean = false,
    val themeLight: Boolean = false,
    val wristFlick: Boolean = true,
    val nightstand: Boolean = true,
) {
    /** The watch may send every setting or only the ones that changed. */
    fun merge(json: JSONObject) = copy(
        face = json.optInt("face", face).coerceIn(0, FACES.lastIndex),
        accent = json.optInt("accent", accent).coerceIn(0, ACCENTS.lastIndex),
        brightness = json.optInt("brightness", brightness).coerceIn(5, 100),
        doNotDisturb = json.optBoolean("dnd", doNotDisturb),
        clock24 = json.optBoolean("h24", clock24),
        raiseToWake = json.optBoolean("raise", raiseToWake),
        sound = json.optBoolean("sound", sound),
        alwaysOn = json.optInt("aod", alwaysOn).coerceIn(0, 2),
        timeoutSeconds = json.optInt("timeout", timeoutSeconds).coerceIn(5, 120),
        stepGoal = json.optInt("goal", stepGoal).coerceIn(1000, 60000),
        compLeft = json.optInt("compL", compLeft).coerceIn(0, COMPLICATIONS.lastIndex),
        compRight = json.optInt("compR", compRight).coerceIn(0, COMPLICATIONS.lastIndex),
        gridLauncher = json.optBoolean("grid", gridLauncher),
        themeLight = json.optBoolean("light", themeLight),
        wristFlick = json.optBoolean("flick", wristFlick),
        nightstand = json.optBoolean("night", nightstand),
        faces = json.optJSONArray("faces")?.let { arr ->
            (0 until arr.length()).map { arr.optInt(it, -1) }.distinct().filter { it in FACES.indices }.ifEmpty { faces }
        } ?: faces,
        styles = json.optJSONArray("styles")?.let { arr ->
            (0 until FACES.size).map { i -> if (i < arr.length()) arr.optInt(i, 0).coerceIn(0, 2) else styles.getOrElse(i) { 0 } }
        } ?: styles,
        tiles = json.optJSONArray("tiles")?.let { arr ->
            (0 until arr.length()).map { arr.optInt(it, -1) }.filter { it in 1..TILES.size }.distinct().take(6)
        } ?: tiles,
        tilesReported = tilesReported || json.optJSONArray("tiles") != null,
    )

    companion object {
        val FACES = listOf("Digital", "Analog", "Modular", "Photo", "Minimal", "Custom")
        val COMPLICATIONS = listOf("Battery", "Steps", "Weather", "Day", "Pet", "Agenda", "None")
        /** 1-based tile IDs matching orbit.h TILE_MUSIC(1)..TILE_AGENDA(7). */
        val TILES = listOf("Music", "Steps", "Weather", "Timer", "Alarm", "Pet", "Agenda")
        /** Wide tiles span full Start Screen width (matching home.c is_wide_tile). */
        val WIDE_TILES = setOf(1, 3, 7)
        /** Matches main/ui/face_picker.c STYLE_NAMES; Minimal and Custom have no style variants. */
        val FACE_STYLES = listOf(
            listOf("Lock", "Stacked", "Pure"),
            listOf("Classic", "Minimal", "Sport"),
            listOf("Agenda", "Weather", "Pet"),
            listOf("Bottom", "Top", "Compact"),
        )

        /** The watch's eight classic Metro accent colours, as names and 0xRRGGBB. */
        val ACCENTS = listOf(
            "Magenta" to 0xE6007E,
            "Orange" to 0xFA6800,
            "Cyan" to 0x1BA1E2,
            "Lime" to 0xA4C400,
            "Cobalt" to 0x0050EF,
            "Crimson" to 0xE51400,
            "Teal" to 0x00ABA9,
            "Amber" to 0xF0A30A,
        )
    }
}

/** Steps per day, as counted by the watch and remembered by the phone. */
class StepLog(saved: String? = null) {
    private val days = TreeMap<String, Int>()

    init {
        try {
            val json = JSONObject(saved ?: "{}")
            for (day in json.keys()) days[day] = json.getInt(day)
        } catch (e: Exception) {
            days.clear() // a damaged log starts afresh
        }
    }

    /** The watch counts up through the day, so the highest number seen for a day is that day's total. */
    fun record(day: String, steps: Int) {
        if (steps < 0 || runCatching { LocalDate.parse(day) }.isFailure) return
        days[day] = maxOf(days[day] ?: 0, steps)
        while (days.size > KEEP_DAYS) days.pollFirstEntry()
    }

    /** The last [count] days ending today, oldest first, with zero for days the watch said nothing about. */
    fun recent(today: LocalDate, count: Int): List<Pair<LocalDate, Int>> =
        (count - 1 downTo 0).map { today.minusDays(it.toLong()) }.map { it to (days[it.toString()] ?: 0) }

    fun save(): String = JSONObject(days as Map<*, *>).toString()

    private companion object {
        const val KEEP_DAYS = 120
    }
}
