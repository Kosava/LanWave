package io.github.kosava.lanwave.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

private val dark = darkColorScheme(
    primary = Color(0xFF8AB4FF), onPrimary = Color(0xFF06224F), primaryContainer = Color(0xFF23477F), onPrimaryContainer = Color(0xFFE3ECFF),
    background = Color(0xFF141A24), onBackground = Color(0xFFE8EDF5), surface = Color(0xFF141A24), onSurface = Color(0xFFE8EDF5),
    surfaceVariant = Color(0xFF232C3B), onSurfaceVariant = Color(0xFFAAB6C8), surfaceContainer = Color(0xFF1B2330),
    surfaceContainerHigh = Color(0xFF232C3B), surfaceContainerHighest = Color(0xFF2B3546), outlineVariant = Color(0xFF2E394B),
)
private val light = lightColorScheme(
    primary = Color(0xFF2559B8), onPrimary = Color.White, primaryContainer = Color(0xFFD6E3FF), onPrimaryContainer = Color(0xFF0A2A5E),
    background = Color(0xFFF7F9FC), onBackground = Color(0xFF18202C), surface = Color(0xFFF7F9FC), onSurface = Color(0xFF18202C),
    surfaceVariant = Color(0xFFE6EBF3), onSurfaceVariant = Color(0xFF4E5B6E), surfaceContainer = Color(0xFFEDF1F7),
    surfaceContainerHigh = Color(0xFFE6EBF3), surfaceContainerHighest = Color(0xFFDDE4EE), outlineVariant = Color(0xFFD3DBE7),
)
val Online = Color(0xFF43A047)
val CallGreen = Color(0xFF2E8B45)
val CallRed = Color(0xFFC93A3A)

@Composable
fun LanWaveTheme(content: @Composable () -> Unit) = MaterialTheme(if (isSystemInDarkTheme()) dark else light, content = content)

@Composable
fun Symbol(id: Int, label: String?, tint: Color = LocalContentColor.current, size: Dp = 24.dp) =
    Icon(painterResource(id), label, Modifier.size(size), tint)

@Composable
fun SymbolButton(id: Int, label: String, enabled: Boolean = true, onClick: () -> Unit) =
    IconButton(onClick, enabled = enabled) { Symbol(id, label) }

private val avatarColors = listOf(0xFF3F6FB0, 0xFF2E7D6B, 0xFF9A5B2E, 0xFF7A4FA3, 0xFFA8446A, 0xFF4F7A2E).map { Color(it) }

/** Početno slovo na boji koja zavisi od ID-ja uređaja, sa oznakom da li je tu. */
@Composable
fun Avatar(name: String, id: String, online: Boolean?, size: Dp = 46.dp) = Box {
    Box(Modifier.size(size).clip(CircleShape).background(avatarColors[Math.floorMod(id.hashCode(), avatarColors.size)]), Alignment.Center) {
        Text(name.take(1).uppercase(), color = Color.White, fontSize = (size.value * 0.42f).sp, fontWeight = FontWeight.SemiBold)
    }
    if (online == true) Box(Modifier.align(Alignment.BottomEnd).size(14.dp).clip(CircleShape).background(MaterialTheme.colorScheme.background), Alignment.Center) {
        Box(Modifier.size(10.dp).clip(CircleShape).background(Online))
    }
}
