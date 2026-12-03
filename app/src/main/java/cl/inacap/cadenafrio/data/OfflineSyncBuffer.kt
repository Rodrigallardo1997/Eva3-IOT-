package cl.inacap.cadenafrio.data

import android.content.Context
import cl.inacap.cadenafrio.model.EstadoCadenaFrio
import cl.inacap.cadenafrio.model.Telemetria
import cl.inacap.cadenafrio.security.SeguridadIso27400

// Cola local persistente para guardar lecturas cuando no hay internet y sincronizar despues
class OfflineSyncBuffer(context: Context) {

    private val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

    companion object {
        private const val PREFS_NAME = "cadenafrio_offline_buffer"
        private const val KEY_COLA = "lecturas_pendientes"
        private const val MAX_REGISTROS = 50
    }

    fun guardarPendiente(telemetria: Telemetria) {
        val actuales = obtenerLineas().toMutableList()
        val origenLimpio = telemetria.origen.replace("|", "-").replace("\n", " ")
        val linea = "${telemetria.temperatura}|${telemetria.puertaAbierta}|$origenLimpio|${telemetria.timestamp}"
        actuales.add(linea)
        val recortadas = if (actuales.size > MAX_REGISTROS) {
            actuales.takeLast(MAX_REGISTROS)
        } else {
            actuales
        }
        prefs.edit().putString(KEY_COLA, recortadas.joinToString("\n")).apply()
    }

    fun cantidadPendientes(): Int = obtenerLineas().size

    fun obtenerPendientes(): List<Telemetria> {
        val resultado = mutableListOf<Telemetria>()
        for (linea in obtenerLineas()) {
            val partes = linea.split("|")
            if (partes.size < 4) continue
            val temp = partes[0].toDoubleOrNull() ?: continue
            val puerta = partes[1] == "true"
            val origen = partes[2]
            val ts = partes[3].toLongOrNull() ?: System.currentTimeMillis()
            val estado = EstadoCadenaFrio.evaluar(temp, puerta).etiqueta
            val firma = SeguridadIso27400.generarFirmaIntegridad(temp, puerta, ts)
            resultado.add(
                Telemetria(
                    temperatura = temp,
                    puertaAbierta = puerta,
                    estado = estado,
                    origen = "$origen [Offline]",
                    timestamp = ts,
                    firmaIntegridad = firma
                )
            )
        }
        return resultado
    }

    fun limpiarPendientes() {
        prefs.edit().remove(KEY_COLA).apply()
    }

    // Sube automaticamente todas las lecturas guardadas cuando vuelve la red Wi-Fi o datos
    fun sincronizarSiHayRed(
        context: Context,
        repo: FirebaseRepository,
        onSincronizado: (Int) -> Unit
    ) {
        if (!SeguridadIso27400.hayConexionRed(context)) return
        val pendientes = obtenerPendientes()
        if (pendientes.isEmpty()) return

        var subidos = 0
        for (item in pendientes) {
            repo.publicarTelemetria(item.temperatura, item.puertaAbierta, item.origen) { ok ->
                if (ok) subidos++
            }
        }
        limpiarPendientes()
        onSincronizado(pendientes.size)
    }

    private fun obtenerLineas(): List<String> {
        val raw = prefs.getString(KEY_COLA, "") ?: ""
        if (raw.isBlank()) return emptyList()
        return raw.split("\n").filter { it.isNotBlank() }
    }
}
