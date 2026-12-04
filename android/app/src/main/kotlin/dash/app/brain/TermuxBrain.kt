package dash.app.brain

import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import androidx.core.content.ContextCompat

/**
 * Starts and stops the phone's model in Termux with Termux's own RUN_COMMAND
 * service. The owner allows it twice: the app's "Run commands in Termux"
 * permission, and `allow-external-apps = true` in ~/.termux/termux.properties.
 * The script (docs/app/offline-brain.md) takes "start" or "stop".
 */
object TermuxBrain {
    const val PACKAGE = "com.termux"
    const val PERMISSION = "com.termux.permission.RUN_COMMAND"

    fun installed(ctx: Context): Boolean =
        runCatching { ctx.packageManager.getPackageInfo(PACKAGE, 0); true }.getOrDefault(false)

    fun allowed(ctx: Context): Boolean =
        ContextCompat.checkSelfPermission(ctx, PERMISSION) == PackageManager.PERMISSION_GRANTED

    /** Null when it was sent; otherwise what's missing, in words. */
    fun run(ctx: Context, script: String, arg: String): String? {
        if (!installed(ctx)) return "Termux isn't installed. Install it from F-Droid or its GitHub releases."
        if (!allowed(ctx)) return "Allow DASH to run commands in Termux (Settings, Offline truck brain)."
        val i = Intent("com.termux.RUN_COMMAND").apply {
            setClassName(PACKAGE, "com.termux.app.RunCommandService")
            putExtra("com.termux.RUN_COMMAND_PATH", script)
            putExtra("com.termux.RUN_COMMAND_ARGUMENTS", arrayOf(arg))
            putExtra("com.termux.RUN_COMMAND_WORKDIR", "/data/data/com.termux/files/home")
            putExtra("com.termux.RUN_COMMAND_BACKGROUND", true)
        }
        return try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) ctx.startForegroundService(i) else ctx.startService(i)
            null
        } catch (e: SecurityException) {
            "Termux refused: add allow-external-apps = true to ~/.termux/termux.properties, then try again."
        } catch (e: Exception) {
            "Termux didn't start the script: ${e.message ?: e.javaClass.simpleName}"
        }
    }
}
