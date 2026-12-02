package dash.core

import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonNull
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.intOrNull
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * The Atlas add-on mods (Power, Lights, Cams, Mesh), mirroring the device's
 * firmware/lib/dash_core/src/atlas_more.cpp. Frames: docs/mods/atlas-protocol.md, "More mods".
 */
object AtlasPower {
    fun sourceWords(src: String?): String = when (src) {
        "house" -> "On the house battery"
        "truck" -> "On the truck battery (engine running)"
        "reserve" -> "On the reserve pack: shutting down soon"
        else -> "Source not known"
    }

    /** truckd leaves `hv` out (or sends 0) with nothing plugged in. */
    fun houseConnected(f: Frame): Boolean = (f.num("hv") ?: 0.0) > 1 || f.num("hsoc") != null

    /** One line for a card, and whether it needs a look. Null before any `power` frame. */
    fun summary(r: Reports): Pair<String, Boolean>? {
        val f = r.frame("atlas", "power") ?: return null
        val src = f.str("src")
        val look = (f.long("w") ?: 0) >= 2 || src == "reserve"
        val text = when {
            src == "reserve" -> f.num("rsoc")?.let { "Reserve pack ${it.roundToInt()}%: shutting down soon" }
                ?: "Reserve pack: shutting down soon"
            houseConnected(f) -> buildString {
                append(f.str("hn")?.takeIf { it.isNotEmpty() } ?: "House")
                f.num("hsoc")?.let { append(" ${it.roundToInt()}%") }
                f.num("hin")?.takeIf { it >= 1 }?.let { append(", solar ${it.roundToInt()} W") }
                f.num("hh")?.takeIf { it > 0 }?.let { append(", ${it.roundToInt()} h left") }
                if (src == "truck") append(" (on truck now)")
            }
            else -> sourceWords(src)
        }
        return text to look
    }

    /** The three supplies as facts: Truck, House (or its name), Reserve. */
    fun lines(r: Reports): List<Line> {
        val f = r.frame("atlas", "power") ?: return emptyList()
        val src = f.str("src")
        fun inUse(s: String) = if (src == s) "In use" else ""
        val truck = listOfNotNull(f.num("tv")?.let { Atlas.volts(it) }, if (f.long("run") == 1L) "engine running" else "engine off")
        val house = if (houseConnected(f)) {
            listOfNotNull(
                f.num("hsoc")?.let { "${it.roundToInt()}%" },
                f.num("hv")?.takeIf { it > 1 }?.let { Atlas.volts(it) },
                f.num("hin")?.let { "in ${it.roundToInt()} W" },
                f.num("hout")?.let { "out ${it.roundToInt()} W" },
                f.num("hh")?.takeIf { it > 0 }?.let { "${it.roundToInt()} h left" },
            )
        } else listOf("Not connected")
        val reserve = listOfNotNull(f.num("rsoc")?.let { "${it.roundToInt()}%" }, f.num("rv")?.let { Atlas.volts(it) })
        return listOf(
            Line("Truck", truck.joinToString(", "), inUse("truck")),
            Line(f.str("hn")?.takeIf { it.isNotEmpty() } ?: "House", house.joinToString(", "), inUse("house")),
            Line("Reserve", reserve.joinToString(", "), inUse("reserve")),
        )
    }
}

/** The `lights` frame. `level` is null for on/off-only channels. */
data class Lights(val names: List<String>, val on: List<Boolean>, val level: List<Int?>, val lock: String) {
    fun dimmable(ch: Int) = level.getOrNull(ch) != null

    companion object {
        const val MAX = 8

        fun from(f: Frame?): Lights? {
            if (f == null || f.t != "lights") return null
            val n = f.fields.arr("n") ?: return null
            val on = f.fields.arr("on")
            val lvl = f.fields.arr("lvl")
            val names = n.take(MAX).map { (it as? JsonPrimitive)?.content?.take(16) ?: "?" }
            return Lights(
                names = names,
                on = names.indices.map { (on?.getOrNull(it) as? JsonPrimitive)?.intOrNull?.let { v -> v != 0 } ?: false },
                level = names.indices.map { i ->
                    val p = lvl?.getOrNull(i)
                    if (p == null || p is JsonNull) null else (p as? JsonPrimitive)?.intOrNull?.coerceIn(0, 100)
                },
                lock = f.str("lock") ?: "",
            )
        }
    }
}

/** POST /api/lights body. `level` only for dimmable channels. */
fun lightBody(ch: Int, on: Boolean, level: Int?): String =
    if (level != null) """{"ch":$ch,"on":${if (on) 1 else 0},"lvl":${level.coerceIn(0, 100)}}"""
    else """{"ch":$ch,"on":${if (on) 1 else 0}}"""

/** The `cams` frame: id to name. Ids that aren't [a-z0-9_-] are skipped (they go in a URL). */
fun cams(f: Frame?): List<Pair<String, String>> {
    val c = f?.fields?.arr("c") ?: return emptyList()
    return c.mapNotNull { el ->
        val a = el as? JsonArray ?: return@mapNotNull null
        val id = (a.getOrNull(0) as? JsonPrimitive)?.content ?: return@mapNotNull null
        if (id.isEmpty() || id.length > 16 || !id.all { it in 'a'..'z' || it in '0'..'9' || it == '_' || it == '-' }) return@mapNotNull null
        id to ((a.getOrNull(1) as? JsonPrimitive)?.content?.take(16) ?: id)
    }.take(8)
}

/** One Meshtastic node's last position (`node` frame). `at` is unix seconds. */
data class MeshNode(
    val id: String,
    val name: String,
    val lat: Double,
    val lon: Double,
    val at: Long,
    val snr: Double?,
    val battery: Int?,
    val hops: Int?,
) {
    companion object {
        const val KEEP = 16

        fun from(f: Frame): MeshNode? {
            if (f.m != "atlas" || f.t != "node") return null
            val id = f.str("id")?.takeIf { it.isNotEmpty() }?.take(16) ?: return null
            val lat = f.num("lat") ?: return null
            val lon = f.num("lon") ?: return null
            if (lat == 0.0 && lon == 0.0) return null // no GPS fix
            if (lat !in -90.0..90.0 || lon !in -180.0..180.0) return null
            return MeshNode(
                id = id,
                name = f.str("n")?.takeIf { it.isNotEmpty() }?.take(24) ?: id,
                lat = lat,
                lon = lon,
                at = f.long("at") ?: f.ts ?: 0,
                snr = f.num("snr"),
                battery = f.long("bat")?.toInt(),
                hops = f.long("hops")?.toInt(),
            )
        }

        /** Adds `n`: an older position never replaces a newer one; keeps the [KEEP] newest. */
        fun put(nodes: Map<String, MeshNode>, n: MeshNode): Map<String, MeshNode> {
            val old = nodes[n.id]
            if (old != null && old.at > n.at) return nodes
            val all = nodes + (n.id to n)
            if (all.size <= KEEP) return all
            return all.values.sortedByDescending { it.at }.take(KEEP).associateBy { it.id }
        }
    }
}

object Mesh {
    private fun rad(d: Double) = d * Math.PI / 180

    fun distanceM(lat1: Double, lon1: Double, lat2: Double, lon2: Double): Double {
        val dlat = rad(lat2 - lat1)
        val dlon = rad(lon2 - lon1)
        val a = sin(dlat / 2) * sin(dlat / 2) + cos(rad(lat1)) * cos(rad(lat2)) * sin(dlon / 2) * sin(dlon / 2)
        return 6371000.0 * 2 * atan2(sqrt(a), sqrt(1 - a))
    }

    fun bearingDeg(lat1: Double, lon1: Double, lat2: Double, lon2: Double): Double {
        val y = sin(rad(lon2 - lon1)) * cos(rad(lat2))
        val x = cos(rad(lat1)) * sin(rad(lat2)) - sin(rad(lat1)) * cos(rad(lat2)) * cos(rad(lon2 - lon1))
        val b = Math.toDegrees(atan2(y, x))
        return if (b < 0) b + 360 else b
    }

    fun compass8(d: Double): String {
        val k = listOf("N", "NE", "E", "SE", "S", "SW", "W", "NW")
        return k[floor(((d + 22.5) % 360) / 45).toInt().coerceIn(0, 7)]
    }

    /** "2.8 km NW" or "1.7 mi NW" from the truck to the node. */
    fun where(fromLat: Double, fromLon: Double, n: MeshNode, u: Units): String {
        val d = distanceM(fromLat, fromLon, n.lat, n.lon)
        val dir = compass8(bearingDeg(fromLat, fromLon, n.lat, n.lon))
        return if (u == Units.US) {
            val mi = d / 1609.344
            when {
                mi < 0.1 -> "${(d * 3.28084).roundToInt()} ft $dir"
                mi < 10 -> "%.1f mi %s".format(mi, dir)
                else -> "%.0f mi %s".format(mi, dir)
            }
        } else when {
            d < 1000 -> "${d.roundToInt()} m $dir"
            d < 10000 -> "%.1f km %s".format(d / 1000, dir)
            else -> "%.0f km %s".format(d / 1000, dir)
        }
    }

    /** The truck's position from the newest `gps` frame. */
    fun truck(r: Reports): Pair<Double, Double>? {
        val g = r.frame("atlas", "gps") ?: return null
        val lat = g.num("lat") ?: return null
        val lon = g.num("lon") ?: return null
        return if (lat == 0.0 && lon == 0.0) null else lat to lon
    }

    /** For a map app: `geo:lat,lon?q=lat,lon(name)`. */
    fun geoUri(n: MeshNode): String {
        val label = n.name.filter { it.isLetterOrDigit() || it == ' ' || it == '-' }.ifEmpty { "Node" }
        return "geo:${n.lat},${n.lon}?q=${n.lat},${n.lon}(${label.replace(' ', '+')})"
    }

    /** Newest first. */
    fun sorted(r: Reports): List<MeshNode> = r.nodes.values.sortedByDescending { it.at }
}
