package com.anari.orbit

import android.net.Uri
import android.os.SystemClock
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.RectangleShape
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun FirmwareUpdate(watch: WatchState) {
    val context = LocalContext.current
    val appContext = context.applicationContext
    val scope = rememberCoroutineScope()
    val otaState by Hub.otaProgress.collectAsStateWithLifecycle()
    var otaExpired by remember(watch.ota) { mutableStateOf(false) }
    LaunchedEffect(watch.ota) {
        val ready = watch.ota ?: return@LaunchedEffect
        val remaining = ready.expiresAtMs - SystemClock.elapsedRealtime()
        if (remaining <= 0L) {
            otaExpired = true
        } else {
            delay(remaining)
            otaExpired = true
        }
    }
    val ota = watch.ota?.takeIf { !otaExpired && SystemClock.elapsedRealtime() < it.expiresAtMs }

    var host by remember { mutableStateOf("orbit.local") }
    var pin by remember { mutableStateOf("") }
    var manual by remember { mutableStateOf(false) }
    var pickedUri by remember { mutableStateOf<Uri?>(null) }
    var pickedName by remember { mutableStateOf("") }

    LaunchedEffect(ota) {
        if (ota != null) {
            if (ota.ip.isNotBlank()) host = ota.ip
            if (ota.pin.isNotBlank()) pin = ota.pin
        }
    }

    val picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            pickedUri = uri
            Hub.otaProgress.value = OtaProgress()
            scope.launch { pickedName = withContext(Dispatchers.IO) { OtaUpdater.fileName(appContext, uri) } }
        }
    }

    val canBleOta = watch.connected && watch.orbitLink && "ota" in watch.caps

    Column(Modifier.padding(horizontal = 16.dp, vertical = 10.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        if (watch.firmware.isNotEmpty()) {
            Text("Current: ${watch.firmware}", style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        if (ota != null) {
            val where = ota.ip.ifBlank { if (canBleOta) "Bluetooth ready" else "connecting to Wi-Fi…" }
            Text(
                "Watch ready for update ($where · PIN ${ota.pin})",
                style = MaterialTheme.typography.bodyMedium,
                color = Brand.Good,
            )
        } else {
            Text(
                if (canBleOta) {
                    "On the watch, tap Settings > System > Allow update, then choose orbit.bin to install directly over Bluetooth (or Wi-Fi)."
                } else {
                    "On the watch, open Settings > System > Allow update, then choose orbit.bin below."
                },
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
        if (watch.connected && watch.orbitLink && !canBleOta) {
            Text(
                "This watch firmware updates over Wi-Fi first; after updating, future updates work directly over Bluetooth.",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }

        Row(horizontalArrangement = Arrangement.spacedBy(10.dp), verticalAlignment = Alignment.CenterVertically) {
            MetroButton(
                text = if (pickedName.isEmpty()) "Choose .bin file" else pickedName.take(22),
                primary = false,
                enabled = otaState.progress == null,
                onClick = { picker.launch(arrayOf("*/*")) },
            )
            TextButton(onClick = { manual = !manual }) {
                Text(if (manual) "Hide Wi-Fi IP/PIN" else "Wi-Fi IP & PIN")
            }
        }

        if (manual) {
            OutlinedTextField(
                value = host,
                onValueChange = { host = it },
                modifier = Modifier.fillMaxWidth(),
                shape = RectangleShape,
                label = { Text("Watch IP or hostname") },
                placeholder = { Text("orbit.local or 192.168.4.1") },
                singleLine = true,
            )
            OutlinedTextField(
                value = pin,
                onValueChange = { pin = it.filter(Char::isDigit).take(6) },
                modifier = Modifier.fillMaxWidth(),
                shape = RectangleShape,
                label = { Text("6-digit PIN") },
                singleLine = true,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number, imeAction = ImeAction.Done),
            )
        }

        otaState.progress?.let { p ->
            LinearProgressIndicator(
                progress = { p },
                modifier = Modifier.fillMaxWidth().height(4.dp),
                strokeCap = StrokeCap.Butt,
                drawStopIndicator = {},
            )
        }

        if (otaState.status.isNotEmpty()) {
            Text(
                otaState.status,
                color = if (otaState.isError) MaterialTheme.colorScheme.error else Brand.Good,
                style = MaterialTheme.typography.bodyMedium,
            )
        }

        val canWifiInstall = pickedUri != null && otaState.progress == null && OtaUpdater.isLocalHost(host) && pin.length == 6
        FlowRow(
            horizontalArrangement = Arrangement.spacedBy(10.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            if (canBleOta) {
                MetroButton(
                    text = if (otaState.progress != null && otaState.viaBle) "Installing…" else "Install over Bluetooth",
                    primary = true,
                    enabled = pickedUri != null && otaState.progress == null,
                    onClick = {
                        val uri = pickedUri ?: return@MetroButton
                        Hub.service?.startBleOta(uri)
                    },
                )
            }
            if (otaState.progress != null && otaState.viaBle) {
                MetroButton(
                    text = "Cancel",
                    primary = false,
                    onClick = { Hub.service?.cancelBleOta() },
                )
            } else if (!canBleOta || manual || ota?.ip?.isNotBlank() == true) {
                MetroButton(
                    text = if (otaState.progress != null && !otaState.viaBle) "Installing…" else "Install over Wi-Fi",
                    primary = !canBleOta,
                    enabled = canWifiInstall,
                    onClick = {
                        val uri = pickedUri ?: return@MetroButton
                        val targetHost = host
                        val targetPin = pin
                        Hub.otaProgress.value = OtaProgress(progress = 0f, status = "Uploading over Wi-Fi…", isError = false, viaBle = false)
                        Hub.appScope.launch {
                            val result = OtaUpdater.upload(appContext, uri, targetHost, targetPin) { p ->
                                Hub.otaProgress.value = OtaProgress(progress = p, status = "Uploading over Wi-Fi…", isError = false, viaBle = false)
                            }
                            result.onSuccess {
                                Hub.otaProgress.value = OtaProgress(progress = null, status = "Installed! The watch is restarting.", isError = false)
                            }.onFailure { err ->
                                Hub.otaProgress.value = OtaProgress(
                                    progress = null,
                                    status = "Update failed: ${err.message ?: "unknown error"}",
                                    isError = true,
                                )
                            }
                        }
                    },
                )
            }
        }
    }
}
