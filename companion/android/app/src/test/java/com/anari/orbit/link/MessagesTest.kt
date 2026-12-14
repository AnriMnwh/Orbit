package com.anari.orbit.link

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.time.LocalDate

class MessagesTest {

    private val openMeteo = """
        {"latitude":51.5,"longitude":-0.12,"timezone":"Europe/London",
         "current":{"time":"2026-11-10T09:00","interval":900,"temperature_2m":11.4,"weather_code":61},
         "daily":{"time":["2026-11-10"],"temperature_2m_max":[13.9],"temperature_2m_min":[7.2]}}
    """.trimIndent()

    @Test
    fun `a forecast reply becomes today's weather`() {
        val report = Weather.parse(openMeteo)!!
        assertEquals(11.4, report.temp, 0.001)
        assertEquals(13.9, report.high, 0.001)
        assertEquals(7.2, report.low, 0.001)
        assertEquals("Light rain", report.text)
        assertEquals("11°, light rain", report.summary)
    }

    @Test
    fun `anything else is not weather`() {
        assertNull(Weather.parse("{\"error\":true,\"reason\":\"bad\"}"))
        assertNull(Weather.parse("<html>busy</html>"))
    }

    @Test
    fun `every weather description fits the watch's line`() {
        assertTrue((-1..99).all { Weather.describe(it).length <= 23 })
        assertEquals("Thunderstorm", Weather.describe(95))
        assertEquals("Weather", Weather.describe(42))
    }

    @Test
    fun `weather is sent in kelvin, as the watch already expects`() {
        val message = Messages.weather(WeatherReport(temp = 20.0, high = 25.5, low = -3.0, code = 2))
        assertEquals("weather", message.getString("t"))
        assertEquals(293.15, message.getDouble("temp"), 0.001)
        assertEquals(298.65, message.getDouble("hi"), 0.001)
        assertEquals(270.15, message.getDouble("lo"), 0.001)
        assertEquals("Partly cloudy", message.getString("txt"))
    }

    @Test
    fun `the phone's position is blurred to about a kilometre`() {
        val message = Messages.place(51.507351, -0.127758)
        assertEquals(51.51, message.getDouble("lat"), 1e-9)
        assertEquals(-0.13, message.getDouble("lon"), 1e-9)
    }

    @Test
    fun `calendar entries go one to a line and each line fits`() {
        val long = "Quarterly planning with the whole studio and the visiting team — ".repeat(4)
        val events = List(8) { AgendaEvent(1_800_000_000L + it * 3600, 1_800_003_600L + it * 3600, long, long, it == 7) }
        val lines = Messages.agenda(events)

        assertEquals(8, lines.size)
        lines.forEachIndexed { i, line ->
            assertEquals(i, line.getInt("i"))
            assertEquals(8, line.getInt("n"))
            assertTrue(line.getString("title").length <= 40)
            assertTrue(line.getString("loc").length <= 30)
            assertTrue(Link.line(line).size <= Link.MAX_LINE)
        }
        assertTrue(lines[7].getBoolean("allday"))
    }

    private fun utc(text: String) = java.time.Instant.parse(text).toEpochMilli()

    private fun allDay(date: String, title: String, days: Long = 1) = Agenda.Row(
        utc("${date}T00:00:00Z"), utc("${date}T00:00:00Z") + days * 86_400_000L, title, "", true,
    )

    @Test
    fun `today's all-day entry stays listed until local midnight, east or west of Greenwich`() {
        val rows = listOf(allDay("2026-11-09", "Yesterday"), allDay("2026-11-10", "Today"), allDay("2026-11-13", "Too far off"))

        // 23:00 on the 10th in Sydney is midday UTC; 23:00 on the 10th in Los Angeles is 07:00 UTC on the 11th.
        val sydney = Agenda.upcoming(rows, utc("2026-11-10T12:00:00Z"), java.time.ZoneId.of("Australia/Sydney"))
        val losAngeles = Agenda.upcoming(rows, utc("2026-11-11T07:00:00Z"), java.time.ZoneId.of("America/Los_Angeles"))

        assertEquals(listOf("Today"), sydney.map { it.title })
        assertEquals(listOf("Today"), losAngeles.map { it.title })
        assertTrue(sydney[0].allDay)
        // Passed on as the UTC midnights the watch expects.
        assertEquals(utc("2026-11-10T00:00:00Z") / 1000, sydney[0].start)
        assertEquals(utc("2026-11-11T00:00:00Z") / 1000, sydney[0].end)
    }

    @Test
    fun `timed entries are kept from now to two days out, soonest first`() {
        val now = utc("2026-11-10T12:00:00Z")
        fun timed(start: String, end: String, title: String) = Agenda.Row(utc(start), utc(end), title, "", false)
        val rows = listOf(
            timed("2026-11-11T09:00:00Z", "2026-11-11T10:00:00Z", "Tomorrow"),
            timed("2026-11-10T08:00:00Z", "2026-11-10T09:00:00Z", "Over"),
            timed("2026-11-10T11:30:00Z", "2026-11-10T12:30:00Z", "Under way"),
            timed("2026-11-13T09:00:00Z", "2026-11-13T10:00:00Z", "Too far off"),
            allDay("2026-11-11", "Tomorrow, all day"),
            allDay("2026-11-08", "Festival", days = 5),
        )

        val listed = Agenda.upcoming(rows, now, java.time.ZoneOffset.UTC).map { it.title }
        assertEquals(listOf("Festival", "Under way", "Tomorrow, all day", "Tomorrow"), listed)
        assertEquals(2, Agenda.upcoming(rows, now, java.time.ZoneOffset.UTC, limit = 2).size)
    }

    @Test
    fun `the dots for a month mark every local date an entry touches`() {
        val zone = java.time.ZoneId.of("America/New_York") // five hours behind UTC in November
        val month = java.time.YearMonth.of(2026, 11)
        fun timed(start: String, end: String) = Agenda.Row(utc(start), utc(end), "x", "", false)
        val rows = listOf(
            timed("2026-11-04T23:00:00Z", "2026-11-05T00:30:00Z"), // 18:00 to 19:30 on the 4th, New York time
            timed("2026-11-10T02:00:00Z", "2026-11-10T05:00:00Z"), // 21:00 on the 9th until midnight exactly
            timed("2026-11-17T22:00:00Z", "2026-11-19T15:00:00Z"), // runs over three days
            timed("2026-12-01T03:00:00Z", "2026-12-01T04:00:00Z"), // 22:00 on 30 November
            timed("2026-12-01T15:00:00Z", "2026-12-01T16:00:00Z"), // December: not this month
            allDay("2026-11-01", "All day"),                       // the 1st, whatever the time zone
            allDay("2026-10-30", "Trip", days = 3),                // ends on 1 November
        )

        assertEquals(listOf(1, 4, 9, 17, 18, 19, 30), Agenda.busyDays(rows, month, zone))
        assertEquals(emptyList<Int>(), Agenda.busyDays(emptyList(), month, zone))
        val line = Messages.busy(month, listOf(1, 4))
        assertEquals("busy", line.getString("t"))
        assertEquals("2026-11", line.getString("month"))
        assertEquals("[1,4]", line.getJSONArray("days").toString())
    }

    @Test
    fun `the agenda can reach as far as the watch asks`() {
        val now = utc("2026-11-10T12:00:00Z")
        val rows = listOf(
            Agenda.Row(utc("2026-11-25T09:00:00Z"), utc("2026-11-25T10:00:00Z"), "In two weeks", "", false),
            Agenda.Row(utc("2026-12-20T09:00:00Z"), utc("2026-12-20T10:00:00Z"), "Beyond a month", "", false),
            allDay("2026-12-09", "Last day in reach"),
            allDay("2026-12-10", "First day out of reach"),
        )
        val zone = java.time.ZoneOffset.UTC

        assertEquals(emptyList<String>(), Agenda.upcoming(rows, now, zone).map { it.title })
        assertEquals(listOf("In two weeks", "Last day in reach"), Agenda.upcoming(rows, now, zone, limit = 64, days = 30).map { it.title })
    }

    @Test
    fun `one day's entries are those that touch it, all-day ones first`() {
        val zone = java.time.ZoneId.of("America/New_York")
        val date = java.time.LocalDate.parse("2026-12-24")
        val rows = listOf(
            Agenda.Row(utc("2026-12-24T23:00:00Z"), utc("2026-12-25T01:00:00Z"), "Dinner", "Home", false), // 18:00 local
            Agenda.Row(utc("2026-12-24T14:00:00Z"), utc("2026-12-24T15:00:00Z"), "Wrap presents", "", false), // 09:00 local
            Agenda.Row(utc("2026-12-25T04:00:00Z"), utc("2026-12-25T05:00:00Z"), "Late call", "", false), // 23:00 local
            Agenda.Row(utc("2026-12-25T06:00:00Z"), utc("2026-12-25T07:00:00Z"), "Tomorrow", "", false), // 01:00 on the 25th
            allDay("2026-12-24", "Christmas Eve"),
            allDay("2026-12-25", "Christmas Day"),
        )

        val day = Agenda.onDate(rows, date, zone)
        assertEquals(listOf("Christmas Eve", "Wrap presents", "Dinner", "Late call"), day.map { it.title })
        assertEquals(2, Agenda.onDate(rows, date, zone, limit = 2).size)

        val lines = Messages.day(date, day)
        assertEquals(4, lines.size)
        assertTrue(lines.all { it.getString("t") == "day" && it.getString("date") == "2026-12-24" && it.getInt("n") == 4 })
        assertEquals(2, lines[2].getInt("i"))
        assertTrue(lines[0].getBoolean("allday"))

        val empty = Messages.day(date, emptyList())
        assertEquals(1, empty.size)
        assertEquals(0, empty[0].getInt("n"))
        assertEquals("2026-12-24", empty[0].getString("date"))
    }

    @Test
    fun `watch faces and accents merge like the rest`() {
        val config = WatchConfig().merge(JSONObject("""{"brightness":70,"face":2,"accent":2,"light":true}"""))
        assertEquals("Modular", WatchConfig.FACES[config.face])
        assertEquals("Cyan", WatchConfig.ACCENTS[config.accent].first)
        assertTrue(config.themeLight)
        assertEquals(2, config.merge(JSONObject("""{"dnd":true}""")).face)
        assertEquals(8, WatchConfig.ACCENTS.size)
        assertEquals(6, config.faces.size)
    }

    @Test
    fun `an empty calendar clears the watch's list`() {
        val lines = Messages.agenda(emptyList())
        assertEquals(1, lines.size)
        assertEquals(0, lines[0].getInt("n"))
    }

    @Test
    fun `an untitled entry is shown as busy`() {
        assertEquals("Busy", Messages.agenda(listOf(AgendaEvent(1, 2, " ", "", false)))[0].getString("title"))
    }

    @Test
    fun `quick replies are trimmed, clipped and capped at five`() {
        val list = Messages.replies(listOf(" OK ", "", "On my way", "x".repeat(40), "a", "b", "c", "d")).getJSONArray("list")
        assertEquals(5, list.length())
        assertEquals("OK", list.getString(0))
        assertEquals(24, list.getString(2).length)
    }

    @Test
    fun `a setting change names one setting`() {
        val message = Messages.configure("brightness", 40)
        assertEquals("cfg", message.getString("t"))
        assertEquals(40, message.getJSONObject("set").getInt("brightness"))
    }

    @Test
    fun `a photo is announced with its length and checksum`() {
        val bytes = "123456789".toByteArray()
        val message = Messages.photo("abc", bytes)
        assertEquals("photo", message.getString("kind"))
        assertEquals(9, message.getInt("len"))
        assertEquals("cbf43926", message.getString("crc"))
    }

    @Test
    fun `watch settings merge whole or partial reports`() {
        val first = WatchConfig().merge(JSONObject("""{"brightness":40,"dnd":true,"h24":true,"aod":2,"timeout":30,"goal":10000}"""))
        assertEquals(40, first.brightness)
        assertTrue(first.doNotDisturb)
        assertEquals(2, first.alwaysOn)
        assertEquals(10000, first.stepGoal)
        assertTrue(first.raiseToWake) // not mentioned, so unchanged

        val second = first.merge(JSONObject("""{"dnd":false}"""))
        assertFalse(second.doNotDisturb)
        assertEquals(40, second.brightness)
    }

    @Test
    fun `the step log keeps each day's highest count and survives saving`() {
        val log = StepLog()
        log.record("2026-11-09", 4000)
        log.record("2026-11-10", 1200)
        log.record("2026-11-10", 900) // the watch restarted and counted from zero again
        log.record("2026-11-10", 2500)
        log.record("not a day", 5)
        log.record("2026-11-08", -1)

        val week = StepLog(log.save()).recent(LocalDate.parse("2026-11-10"), 7)
        assertEquals(7, week.size)
        assertEquals(LocalDate.parse("2026-11-04"), week.first().first)
        assertEquals(listOf(0, 0, 0, 0, 0, 4000, 2500), week.map { it.second })
    }

    @Test
    fun `a damaged step log starts afresh and old days fall off`() {
        assertEquals(0, StepLog("{broken").recent(LocalDate.parse("2026-11-10"), 1)[0].second)

        val log = StepLog()
        val start = LocalDate.parse("2026-01-01")
        repeat(200) { log.record(start.plusDays(it.toLong()).toString(), it + 1) }
        val restored = StepLog(log.save())
        assertEquals(0, restored.recent(start, 1)[0].second)
        assertEquals(200, restored.recent(start.plusDays(199), 1)[0].second)
    }

    @Test
    fun `watch config clamps out-of-range values and deduplicates faces`() {
        val defaults = WatchConfig()
        assertEquals(1, defaults.alwaysOn)
        assertEquals(listOf("Classic", "Minimal", "Sport"), WatchConfig.FACE_STYLES[1])
        assertEquals(listOf("Bottom", "Top", "Compact"), WatchConfig.FACE_STYLES[3])

        val clamped = defaults.merge(
            JSONObject(
                """{"brightness":999,"aod":9,"timeout":1,"goal":999999,"face":99,"accent":-4,"compL":-1,"compR":50,"faces":[2,2,99,-1,0],"styles":[5,-2,1]}""",
            ),
        )
        assertEquals(100, clamped.brightness)
        assertEquals(2, clamped.alwaysOn)
        assertEquals(5, clamped.timeoutSeconds)
        assertEquals(60000, clamped.stepGoal)
        assertEquals(WatchConfig.FACES.lastIndex, clamped.face)
        assertEquals(0, clamped.accent)
        assertEquals(0, clamped.compLeft)
        assertEquals(WatchConfig.COMPLICATIONS.lastIndex, clamped.compRight)
        assertEquals(listOf(2, 0), clamped.faces)
        assertEquals(listOf(2, 0, 1, 0, 0, 0), clamped.styles)
    }

    @Test
    fun `non-finite coordinates and temperatures never crash`() {
        assertEquals(0.0, Messages.coarse(Double.NaN), 1e-9)
        assertEquals(0.0, Messages.coarse(Double.POSITIVE_INFINITY), 1e-9)
        val place = Messages.place(Double.NaN, Double.NEGATIVE_INFINITY)
        assertEquals(0.0, place.getDouble("lat"), 1e-9)
        assertEquals(0.0, place.getDouble("lon"), 1e-9)

        val report = WeatherReport(Double.NaN, Double.POSITIVE_INFINITY, Double.NEGATIVE_INFINITY, 0)
        assertEquals("Clear", report.summary)
        val weatherMsg = Messages.weather(report)
        assertEquals(273.15, weatherMsg.getDouble("temp"), 0.01)
    }

    @Test
    fun `multi-byte utf8 agenda and replies stay within watch byte limits`() {
        val emojiTitle = "🎉".repeat(20) // 80 UTF-8 bytes
        val cjkLoc = "東京渋谷".repeat(10) // 120 UTF-8 bytes
        val line = Messages.agenda(listOf(AgendaEvent(100, 200, emojiTitle, cjkLoc, false)))[0]
        assertTrue(line.getString("title").toByteArray(Charsets.UTF_8).size <= 40)
        assertTrue(line.getString("loc").toByteArray(Charsets.UTF_8).size <= 30)

        val replies = Messages.replies(listOf("👍".repeat(10))).getJSONArray("list")
        assertTrue(replies.getString(0).toByteArray(Charsets.UTF_8).size <= 24)
    }

    @Test
    fun `calendar handles dst spring-forward and fall-back transitions cleanly`() {
        val zone = java.time.ZoneId.of("America/New_York")
        // 2026-03-08 is US spring-forward; 2026-11-01 is US fall-back.
        val rows = listOf(
            Agenda.Row(utc("2026-03-08T06:30:00Z"), utc("2026-03-08T08:30:00Z"), "Spring shift", "", false),
            Agenda.Row(utc("2026-11-01T05:30:00Z"), utc("2026-11-01T07:30:00Z"), "Fall shift", "", false),
            allDay("2026-03-08", "DST Sunday"),
        )
        assertEquals(listOf(8), Agenda.busyDays(rows, java.time.YearMonth.of(2026, 3), zone))
        assertEquals(listOf(1), Agenda.busyDays(rows, java.time.YearMonth.of(2026, 11), zone))
        assertEquals(
            listOf("DST Sunday", "Spring shift"),
            Agenda.onDate(rows, LocalDate.parse("2026-03-08"), zone).map { it.title },
        )
    }

    @Test
    fun `v2_1 notes, webhooks, custom faces and config settings encode cleanly`() {
        val cfg = WatchConfig().merge(JSONObject("""{"flick":false,"night":false,"grid":true}"""))
        assertFalse(cfg.wristFlick)
        assertFalse(cfg.nightstand)
        assertTrue(cfg.gridLauncher)

        val notes = Messages.notes(listOf(NoteItem("Buy milk", false), NoteItem("Charge watch", true)))
        assertEquals("notes", notes.getString("t"))
        assertEquals(2, notes.getJSONArray("list").length())
        assertTrue(notes.getJSONArray("list").getJSONObject(1).getBoolean("d"))

        val hooks = Messages.hooks(listOf(WebhookItem("Lights", "http://192.168.1.10:8123/api/webhook/lights", 0)))
        assertEquals("hooks", hooks.getString("t"))
        assertEquals("Lights", hooks.getJSONArray("list").getJSONObject(0).getString("l"))

        val cf = Messages.customFaces(List(6) { CustomFaceItem("LongFaceName$it", style = 8, accent = 2, bgHex = "#123456") })
        assertEquals("cfaces", cf.getString("t"))
        assertEquals(6, cf.getJSONArray("list").length())
        assertEquals(3, cf.getJSONArray("list").getJSONObject(0).getInt("s"))
        assertTrue(Link.line(cf).size <= Link.MAX_LINE)

        val studioFace = CustomFaceItem(
            name = "Cyber Neon",
            style = 5,
            accent = 0,
            bgHex = "#06020a",
            fx = 3,
            showSec = true,
            rimBind = 5,
            rimText = "ORBIT STUDIO",
            clockX = 12,
            clockY = -18,
            dateX = -4,
            dateY = 20,
            compY = 10,
            clockScale = 115,
            accentHex = "#00ff88",
        )
        val slotMsg = Messages.customFaceSlot(slot = 1, total = 3, face = studioFace, live = true, use = true)
        assertEquals("cface", slotMsg.getString("t"))
        assertEquals(1, slotMsg.getInt("i"))
        assertEquals(3, slotMsg.getInt("tot"))
        assertTrue(slotMsg.getBoolean("live"))
        assertTrue(slotMsg.getBoolean("use"))
        assertTrue(Link.line(slotMsg).size <= Link.MAX_LINE)

        val roundTrip = CustomFaceItem.fromWireJson(slotMsg)
        assertEquals("Cyber Neon", roundTrip.name)
        assertEquals(5, roundTrip.style)
        assertEquals(3, roundTrip.fx)
        assertEquals("#00FF88", roundTrip.accentHex)
        assertEquals("#06020A", roundTrip.bgHex)
        assertEquals(12, roundTrip.clockX)
        assertEquals(-18, roundTrip.clockY)
        assertEquals(115, roundTrip.clockScale)
        assertEquals("ORBIT STUDIO", roundTrip.rimText)

        val withNull = CustomFaceItem.fromWireJson(JSONObject("""{"n":null,"rt":null,"ah":null}"""))
        assertEquals("Custom", withNull.name)
        assertEquals("", withNull.rimText)
        assertEquals("", withNull.accentHex)
    }

    @Test
    fun `weather2 parses 12-hour forecast, barometer trend and fits BLE line limit`() {
        val rich = """
            {"current":{"time":"2026-12-13T14:00","temperature_2m":18.4,"apparent_temperature":17.1,
                        "relative_humidity_2m":62,"surface_pressure":1014.2,"wind_speed_10m":15.6,"weather_code":2},
             "daily":{"temperature_2m_max":[22.0],"temperature_2m_min":[11.0]},
             "hourly":{"time":[
                "2026-12-13T13:00","2026-12-13T14:00","2026-12-13T15:00","2026-12-13T16:00",
                "2026-12-13T17:00","2026-12-13T18:00","2026-12-13T19:00","2026-12-13T20:00",
                "2026-12-13T21:00","2026-12-13T22:00","2026-12-13T23:00","2026-12-14T00:00",
                "2026-12-14T01:00","2026-12-14T02:00"],
                "temperature_2m":[17,18,19,20,21,20,19,18,17,16,15,14,13,12],
                "precipitation_probability":[0,5,10,20,40,55,30,10,0,0,0,5,10,15],
                "surface_pressure":[1014.0,1014.2,1015.0,1015.8,1016.5,1017.0,1017.2,1017.1,1017.0,1016.9,1016.8,1016.7,1016.6,1016.5]}}
        """.trimIndent()
        val rep = Weather.parse(rich, "Tokyo, JP")!!
        assertEquals("Tokyo, JP", rep.city)
        assertEquals(17.1, rep.feelsLike, 0.01)
        assertEquals(62, rep.humidity)
        assertEquals(16, rep.windKmh)
        assertEquals(1014, rep.pressureHpa)
        assertEquals(1, rep.pressureTrend)
        assertEquals(14, rep.hourStart)
        assertEquals(12, rep.hourTemps.size)
        assertEquals(18, rep.hourTemps[0])
        assertEquals(13, rep.hourTemps[11])

        val msg = Messages.weather2(1, 2, rep)
        assertEquals("weather2", msg.getString("t"))
        assertEquals(1, msg.getInt("i"))
        assertEquals(2, msg.getInt("tot"))
        assertEquals(12, msg.getJSONArray("ht").length())
        assertTrue(Link.line(msg).size <= Link.MAX_LINE)

        // Null time, unknown code (-1 -> 255), unmatched hour prefix, multi-byte UTF-8 city clipping
        val edge = """
            {"current":{"time":null,"temperature_2m":10.0,"weather_code":-1},
             "daily":{"temperature_2m_max":[12.0],"temperature_2m_min":[6.0]},
             "hourly":{"time":["2026-12-13T00:00"],"temperature_2m":[10]}}
        """.trimIndent()
        val edgeRep = Weather.parse(edge, "東京渋谷区代々木神園町")!!
        assertTrue(edgeRep.city.toByteArray(Charsets.UTF_8).size <= 23)
        assertEquals(255, Messages.weather2(0, 1, edgeRep).getInt("code"))
        assertEquals(0, Messages.weatherClear().getInt("tot"))
    }

    @Test
    fun `start screen tiles match firmware defaults, deduplicate, clear, and preserve on partial cfg`() {
        val def = WatchConfig()
        assertEquals(listOf(1, 2, 3, 4, 5, 7), def.tiles)
        assertFalse(def.tilesReported)
        assertEquals(setOf(1, 3, 7), WatchConfig.WIDE_TILES)

        val merged = def.merge(JSONObject("""{"tiles":[3,1,3,99,0,7,2,4,5,6]}"""))
        assertEquals(listOf(3, 1, 7, 2, 4, 5), merged.tiles)
        assertTrue(merged.tilesReported)

        val partial = merged.merge(JSONObject("""{"dnd":true}"""))
        assertEquals(listOf(3, 1, 7, 2, 4, 5), partial.tiles)
        assertTrue(partial.tilesReported)

        val cleared = partial.merge(JSONObject("""{"tiles":[]}"""))
        assertEquals(emptyList<Int>(), cleared.tiles)

        val wire = Messages.configure("tiles", listOf(1, 3, 7))
        assertEquals("[1,3,7]", wire.getJSONObject("set").getJSONArray("tiles").toString())
        val wireEmpty = Messages.configure("tiles", emptyList<Int>())
        assertEquals("[]", wireEmpty.getJSONObject("set").getJSONArray("tiles").toString())
    }

    @Test
    fun `radio station slots validate urls, clip utf8, and stay well under ble max line`() {
        val longName = "東京クラシック音楽ラジオ放送局"
        val longGenre = "シンセウェーブ音楽"
        val st = RadioStation(longName, longGenre, "https://ice1.somafm.com/groovesalad-128-mp3")
        val msg = Messages.radioSlot(0, 4, st, save = true)
        assertEquals("radio", msg.getString("t"))
        assertEquals(0, msg.getInt("i"))
        assertEquals(4, msg.getInt("tot"))
        assertTrue(msg.getBoolean("save"))
        assertTrue(msg.getString("n").toByteArray(Charsets.UTF_8).size <= 23)
        assertTrue(msg.getString("g").toByteArray(Charsets.UTF_8).size <= 15)
        assertTrue(Link.line(msg).size <= Link.MAX_LINE)

        val roundTrip = RadioStation.fromWireJson(msg)!!
        assertEquals(st.url, roundTrip.url)

        // Reject invalid schemes, whitespace, control characters, oversized URLs, and JSONObject.NULL
        assertFalse(RadioStation.isValidUrl("ftp://example.com/stream.mp3"))
        assertFalse(RadioStation.isValidUrl("https://example.com/my stream.mp3"))
        assertFalse(RadioStation.isValidUrl("https://example.com/a\nb.mp3"))
        assertFalse(RadioStation.isValidUrl("https://example.com/" + "a".repeat(120)))
        assertTrue(RadioStation.isValidUrl("HTTPS://ice1.somafm.com/groovesalad-128-mp3"))
        assertNull(RadioStation.fromWireJson(JSONObject().put("n", "Bad").put("u", JSONObject.NULL)))

        // radioSlot must reject oversized/invalid URLs rather than silently truncating them
        var threw = false
        try {
            Messages.radioSlot(0, 1, RadioStation("TooLong", "Pop", "https://example.com/" + "x".repeat(120)), true)
        } catch (_: IllegalArgumentException) {
            threw = true
        }
        assertTrue(threw)

        // Radio Browser stream compatibility filters out HLS, playlists, and non-MP3/AAC codecs
        assertTrue(RadioStation.isCompatibleStream("https://ice1.somafm.com/groovesalad-128-mp3", "MP3", 0))
        assertTrue(RadioStation.isCompatibleStream("https://stream.example.com/live.aac", "AAC+", 0))
        assertFalse(RadioStation.isCompatibleStream("https://stream.example.com/live.aac", "AAC", 1))
        assertFalse(RadioStation.isCompatibleStream("https://stream.example.com/live.m3u8", "AAC", 0))
        assertFalse(RadioStation.isCompatibleStream("https://stream.example.com/listen.pls?token=1", "MP3", 0))
        assertFalse(RadioStation.isCompatibleStream("https://stream.example.com/live.ogg", "OGG", 0))
        assertFalse(RadioStation.isCompatibleStream("https://stream.example.com/live", "", 0))

        val clear = Messages.radioClear()
        assertEquals("radio", clear.getString("t"))
        assertEquals(0, clear.getInt("tot"))
    }
}
