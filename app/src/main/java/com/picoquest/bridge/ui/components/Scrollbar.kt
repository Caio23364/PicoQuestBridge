package com.picoquest.bridge.ui.components

import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.tween
import androidx.compose.foundation.lazy.LazyListState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.State
import androidx.compose.runtime.remember
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.distinctUntilChanged

/**
 * Animates scrollbar alpha based on active scroll state without triggering
 * recomposition during scroll frames when read inside [lazyVerticalScrollbar].
 */
@Composable
fun rememberLazyScrollbarAlpha(state: LazyListState): State<Float> {
    val alphaAnim = remember { Animatable(0.45f) }
    LaunchedEffect(state) {
        snapshotFlow { state.isScrollInProgress }
            .distinctUntilChanged()
            .collectLatest { scrolling ->
                alphaAnim.animateTo(
                    targetValue = if (scrolling) 1f else 0.45f,
                    animationSpec = tween(durationMillis = if (scrolling) 120 else 600)
                )
            }
    }
    return alphaAnim.asState()
}

/**
 * Draws a smooth vertical scrollbar in the draw phase (deferred read of [LazyListState.layoutInfo]
 * and [alphaProvider] so scrolling never causes composition invalidations).
 */
fun Modifier.lazyVerticalScrollbar(
    state: LazyListState,
    width: Dp = 5.dp,
    trackColor: Color = Color(0x33FFFFFF),
    thumbColor: Color = Color(0xCC4CC2FF),
    alphaProvider: () -> Float = { 1f }
): Modifier = drawWithContent {
    drawContent()

    val layoutInfo = state.layoutInfo
    val totalItems = layoutInfo.totalItemsCount
    val visibleItems = layoutInfo.visibleItemsInfo
    if (totalItems <= 0 || visibleItems.isEmpty()) return@drawWithContent
    if (visibleItems.size >= totalItems && !state.canScrollForward && !state.canScrollBackward) {
        return@drawWithContent
    }

    val alpha = alphaProvider().coerceIn(0f, 1f)
    if (alpha <= 0.01f) return@drawWithContent

    val barWidthPx = width.toPx()
    val rightPadding = 2.dp.toPx()
    val x = size.width - barWidthPx - rightPadding
    val trackHeight = size.height

    drawRoundRect(
        color = trackColor.copy(alpha = trackColor.alpha * alpha),
        topLeft = Offset(x, 0f),
        size = Size(barWidthPx, trackHeight),
        cornerRadius = CornerRadius(barWidthPx / 2f, barWidthPx / 2f)
    )

    val firstItem = visibleItems.first()
    val avgItemSize = visibleItems.sumOf { it.size }.toFloat() / visibleItems.size.toFloat()
    val estimatedTotalSize = (avgItemSize * totalItems).coerceAtLeast(trackHeight)
    val viewportHeight = (layoutInfo.viewportEndOffset - layoutInfo.viewportStartOffset).toFloat()
    val visibleFraction = (viewportHeight / estimatedTotalSize).coerceIn(0.08f, 1f)
    val thumbHeight = (trackHeight * visibleFraction).coerceAtLeast(28.dp.toPx())

    val firstItemSize = firstItem.size.coerceAtLeast(1).toFloat()
    val fractionalIndex = state.firstVisibleItemIndex.toFloat() +
        (state.firstVisibleItemScrollOffset.toFloat() / firstItemSize)
    val maxScrollableItems = (totalItems.toFloat() - (viewportHeight / avgItemSize)).coerceAtLeast(1f)
    val progress = (fractionalIndex / maxScrollableItems).coerceIn(0f, 1f)
    val thumbOffsetY = (trackHeight - thumbHeight) * progress

    drawRoundRect(
        color = thumbColor.copy(alpha = thumbColor.alpha * alpha),
        topLeft = Offset(x, thumbOffsetY),
        size = Size(barWidthPx, thumbHeight),
        cornerRadius = CornerRadius(barWidthPx / 2f, barWidthPx / 2f)
    )
}
