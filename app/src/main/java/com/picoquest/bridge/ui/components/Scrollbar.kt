package com.picoquest.bridge.ui.components

import androidx.compose.foundation.lazy.LazyListState
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp

fun Modifier.lazyVerticalScrollbar(
    state: LazyListState,
    width: Dp = 5.dp,
    trackColor: Color = Color(0x33FFFFFF),
    thumbColor: Color = Color(0xCC4CC2FF)
): Modifier = drawWithContent {
    drawContent()

    val layoutInfo = state.layoutInfo
    val totalItems = layoutInfo.totalItemsCount
    val visibleItems = layoutInfo.visibleItemsInfo
    if (totalItems <= 0 || visibleItems.isEmpty()) return@drawWithContent
    if (visibleItems.size >= totalItems && !state.canScrollForward && !state.canScrollBackward) {
        return@drawWithContent
    }

    val barWidthPx = width.toPx()
    val rightPadding = 2.dp.toPx()
    val x = size.width - barWidthPx - rightPadding
    val trackHeight = size.height

    // Draw subtle track
    drawRoundRect(
        color = trackColor,
        topLeft = Offset(x, 0f),
        size = Size(barWidthPx, trackHeight),
        cornerRadius = CornerRadius(barWidthPx / 2f, barWidthPx / 2f)
    )

    val visibleFraction = (visibleItems.size.toFloat() / totalItems.toFloat()).coerceIn(0.08f, 1f)
    val thumbHeight = (trackHeight * visibleFraction).coerceAtLeast(28.dp.toPx())
    val maxFirstIndex = (totalItems - visibleItems.size).coerceAtLeast(1)
    val progress = (state.firstVisibleItemIndex.toFloat() / maxFirstIndex.toFloat()).coerceIn(0f, 1f)
    val thumbOffsetY = (trackHeight - thumbHeight) * progress

    drawRoundRect(
        color = thumbColor,
        topLeft = Offset(x, thumbOffsetY),
        size = Size(barWidthPx, thumbHeight),
        cornerRadius = CornerRadius(barWidthPx / 2f, barWidthPx / 2f)
    )
}
