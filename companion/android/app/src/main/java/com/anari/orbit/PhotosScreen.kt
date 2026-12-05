package com.anari.orbit

import android.graphics.BitmapFactory
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.PickVisualMediaRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.RectangleShape
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

@Composable
fun PhotosTab(watch: WatchState) {
    val context = LocalContext.current
    val appContext = context.applicationContext
    val store = remember { PhotoStore.get(appContext) }
    val photos by store.items.collectAsStateWithLifecycle()
    var busy by remember { mutableStateOf(false) }
    var failed by remember { mutableStateOf(0) }
    var removing by remember { mutableStateOf<PhotoStore.Item?>(null) }

    val picker = rememberLauncherForActivityResult(ActivityResultContracts.PickMultipleVisualMedia(12)) { chosen ->
        if (chosen.isEmpty()) return@rememberLauncherForActivityResult
        busy = true
        Hub.appScope.launch {
            val bad = chosen.count { !store.add(appContext, it) }
            Hub.service?.photosChanged()
            withContext(Dispatchers.Main) {
                failed = bad
                busy = false
            }
        }
    }

    val waiting = photos.count { it.waiting }
    val onWatch = photos.count { it.sent }
    Heading(
        when {
            photos.isEmpty() -> "Put your pictures on the watch face"
            waiting == 0 -> "$onWatch on your watch"
            else -> "$onWatch on your watch, $waiting waiting"
        },
    )
    Column(Modifier.padding(horizontal = 8.dp)) {
        Note("Each photo is centre-cropped for the watch's round bezel, then sent over Bluetooth.")
        if (watch.connected && "photos" !in watch.caps) Note("Photos wait here for now. $OLD_SOFTWARE")
        if (failed > 0) Note(if (failed == 1) "One picture could not be read." else "$failed pictures could not be read.")
        when (watch.photoProblem) {
            "" -> {}
            "full" -> Note("The watch's photo library is full; it holds 60. Remove some to make room.")
            "space" -> Note("The watch is out of storage. Remove some photos to make room.")
            "lost", "busy" -> Note("A photo did not arrive whole. It will be sent again when the watch next connects.")
            else -> Note("The watch could not save a photo just now. It will be tried again when the watch next connects.")
        }
    }
    MetroButton(
        text = if (busy) "Preparing…" else "Add photos",
        primary = true,
        enabled = !busy,
        modifier = Modifier.padding(horizontal = 24.dp, vertical = 12.dp),
        onClick = { picker.launch(PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageOnly)) },
    )

    // Sharp 0 dp Metro square photo tile mosaic (3-across, 6 dp gutters, 24 dp outer margins)
    Column(Modifier.padding(horizontal = 24.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        for (row in photos.chunked(3)) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                for (photo in row) {
                    Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                        Box(
                            Modifier
                                .fillMaxWidth()
                                .aspectRatio(1f)
                                .background(MaterialTheme.colorScheme.surfaceContainer, RectangleShape)
                                .clickable { removing = photo },
                        ) {
                            Thumbnail(photo, Modifier.fillMaxSize())
                            // Subtle dashed circle indicating the round watch bezel crop
                            Canvas(Modifier.fillMaxSize().padding(4.dp)) {
                                drawCircle(
                                    color = Color.White.copy(alpha = 0.35f),
                                    style = Stroke(width = 1.5f, pathEffect = PathEffect.dashPathEffect(floatArrayOf(6f, 6f))),
                                )
                            }
                        }
                        Text(
                            if (photo.sent) "ON WATCH" else if (photo.waiting) "WAITING" else "NOT ACCEPTED",
                            style = MaterialTheme.typography.labelSmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                }
                repeat(3 - row.size) { Spacer(Modifier.weight(1f)) }
            }
        }
    }

    removing?.let { photo ->
        AlertDialog(
            onDismissRequest = { removing = null },
            shape = RectangleShape,
            title = { Text("remove photo?", style = MaterialTheme.typography.headlineSmall) },
            text = { Text(if (photo.sent) "It will be taken off the watch too." else "It has not been sent to the watch yet.") },
            confirmButton = {
                MetroButton("Remove", primary = true, onClick = {
                    store.remove(photo.key)
                    Hub.service?.photosChanged()
                    removing = null
                })
            },
            dismissButton = { TextButton(onClick = { removing = null }) { Text("Keep") } },
        )
    }
}

@Composable
private fun Thumbnail(photo: PhotoStore.Item, modifier: Modifier) {
    val picture by produceState<ImageBitmap?>(null, photo.key) {
        value = withContext(Dispatchers.IO) {
            BitmapFactory.decodeFile(photo.file.path, BitmapFactory.Options().apply { inSampleSize = 2 })?.asImageBitmap()
        }
    }
    val shown = picture
    if (shown != null) Image(shown, contentDescription = "Photo. Tap to remove.", modifier, contentScale = ContentScale.Crop)
    else Box(modifier.background(MaterialTheme.colorScheme.surfaceContainer))
}
