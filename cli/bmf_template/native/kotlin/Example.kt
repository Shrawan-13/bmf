// Put this object in your app's package (the `id` in bmf.toml, dots -> /)
// and set BMF_KOTLIN_CLASS to "<your/package>/BmfKotlin" at build time.
/**
 * Kotlin code in a bmf project is compiled into the app binary. Rebuild the
 * app when Kotlin changes (Lua/RML/RCSS changes hot-reload instead).
 *
 * Lua calls this through `bmf.kotlin("example.greet", "{\"name\":\"Ada\"}")`.
 */
object BmfKotlin {
    @JvmStatic
    fun dispatch(name: String, args: String): String = when (name) {
        "example.greet" -> {
            val n = Regex("\"name\"\\s*:\\s*\"([^\"]*)\"").find(args)?.groupValues?.get(1) ?: "world"
            "{\"result\":\"Hello from Kotlin, $n!\"}"
        }
        "example.add" -> {
            val a = Regex("\"a\"\\s*:\\s*(\\d+)").find(args)?.groupValues?.get(1)?.toIntOrNull() ?: 0
            val b = Regex("\"b\"\\s*:\\s*(\\d+)").find(args)?.groupValues?.get(1)?.toIntOrNull() ?: 0
            "{\"result\":${a + b}}"
        }
        else -> "{\"error\":\"unknown Kotlin method: $name\"}"
    }
}
