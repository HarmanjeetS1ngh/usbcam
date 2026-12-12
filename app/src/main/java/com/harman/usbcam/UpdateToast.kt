package com.harman.usbcam

import android.content.Context
import android.graphics.BlurMaskFilter
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.util.TypedValue
import android.view.View
import androidx.core.view.ViewCompat
import com.google.android.material.color.MaterialColors
import kotlin.math.max
import kotlin.math.min
import kotlin.math.pow

/**
 * Pill toast that slides up from the bottom (ease-out quint), blur-reveals new text letter by letter left to right,
 * swaps text in place (old text blurs out first) and slides back down. Same motion as the desktop app.
 * Add it once as a full-size, non-clickable overlay; call show()/hide().
 */
class UpdateToast(ctx: Context, private val anchor: View?) : View(ctx) {
    private val dp = resources.displayMetrics.density
    private val bg = Paint(Paint.ANTI_ALIAS_FLAG)
    private val tp = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        textSize = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, 14f, resources.displayMetrics)
    }
    private val blurCache = arrayOfNulls<BlurMaskFilter>(13)
    private var cur = ""; private var old = ""
    private var tIn = 0.0; private var tTxt = 0.0; private var tOut = -1.0; private var autoHide = 0.0
    private var open = false
    private var latchClash: Boolean? = null   // decided once when the toast opens, so a longer second message can never make it jump

    init {
        setLayerType(LAYER_TYPE_SOFTWARE, null)   // BlurMaskFilter on text is reliable here
        isClickable = false; isFocusable = false
        ViewCompat.setElevation(this, 12f * dp)
        visibility = GONE
    }

    private fun now() = System.nanoTime() / 1e9
    private fun cl(v: Double) = min(1.0, max(0.0, v)).toFloat()
    private fun ioc(t: Float) = if (t < 0.5f) 4 * t * t * t else 1 - (-2 * t + 2).pow(3) / 2

    /** hold = stay until the next show()/hide() (used for "Checking…"); otherwise it hides itself after a moment. */
    fun show(msg: String, hold: Boolean) {
        val n = now()
        if (!open || tOut >= 0) { old = ""; cur = msg; tIn = n; tTxt = n + 0.2; tOut = -1.0; open = true; latchClash = null; visibility = VISIBLE }
        else if (msg != cur) { old = cur; cur = msg; tTxt = n }
        autoHide = if (hold) 0.0 else tTxt + (if (old.isEmpty()) 0.0 else 0.25) + 0.4 + msg.length * 0.03 + 2.2
        postInvalidateOnAnimation()
    }

    fun hide() { if (open && tOut < 0) { tOut = now(); postInvalidateOnAnimation() } }

    private fun blur(r: Float): BlurMaskFilter? {
        if (r < 0.4f * dp) return null
        val i = min(12, (r / dp * 2f).toInt())
        return blurCache[i] ?: BlurMaskFilter(max(0.5f, i / 2f) * dp, BlurMaskFilter.Blur.NORMAL).also { blurCache[i] = it }
    }

    private fun text(c: Canvas, s: String, cx: Float, base: Float, color: Int, n: Double, t0: Double, stg: Double, dur: Double, out: Boolean) {
        var x = cx - tp.measureText(s) / 2f
        var i = 0
        while (i < s.length) {
            val len = Character.charCount(s.codePointAt(i))
            val p = cl((n - t0 - i * stg) / dur)
            val vis = if (out) 1f - p else p
            val e = if (out) p else 1f - (1f - p).pow(3)
            val r = (if (out) e * 3f else (1f - e) * 6f) * dp
            val ch = s.substring(i, i + len)
            if (vis > 0.002f && ch != " ") {
                tp.maskFilter = blur(r)
                tp.color = color; tp.alpha = (Color255(color) * vis).toInt()
                c.drawText(ch, x, base, tp)
                tp.maskFilter = null
            }
            x += tp.measureText(s, i, i + len)
            i += len
        }
    }
    private fun Color255(c: Int) = (c ushr 24) and 0xFF

    override fun onDraw(c: Canvas) {
        if (!open) return
        val n = now()
        if (autoHide > 0 && n > autoHide && tOut < 0) tOut = n
        val to = if (tOut >= 0) cl((n - tOut) / 0.55) else 0f
        if (tOut >= 0 && to >= 1f) { open = false; visibility = GONE; return }
        val ti = cl((n - tIn) / 0.65); val ein = 1f - (1f - ti).pow(5); val eout = if (tOut >= 0) ioc(to) else 0f
        val wn = tp.measureText(cur); val wo = if (old.isEmpty()) wn else tp.measureText(old)
        val k = if (old.isEmpty()) 1f else ioc(cl((n - tTxt) / 0.5))
        val fm = tp.fontMetrics
        val h = (fm.descent - fm.ascent) + 24 * dp; val w = wo + (wn - wo) * k + 44 * dp; val d = h + 60 * dp
        val cx = width / 2f
        // only sit above the anchor (the FAB) when the pill would really overlap it sideways; decided once per toast so the position never changes between messages
        val an = anchor?.takeIf { it.height > 0 && it.visibility == VISIBLE }
        val clash = latchClash ?: (an != null && an.left < cx + w / 2 + 12 * dp && an.right > cx - w / 2 - 12 * dp).also { latchClash = it }
        // keep clear of the system navigation bar: its inset (only the part that really overlaps this view) + a comfortable gap
        var nav = 0f
        ViewCompat.getRootWindowInsets(this)?.getInsets(androidx.core.view.WindowInsetsCompat.Type.systemBars())?.let { ins ->
            val loc = IntArray(2); getLocationInWindow(loc)
            nav = max(0, ins.bottom - (rootView.height - (loc[1] + height))).toFloat()
        }
        val restBottom = if (clash && an != null) an.top.toFloat() - 12 * dp else height - nav - 28 * dp
        val top = restBottom - h + (1f - ein) * d + eout * d
        val a = min(1f, ti * 2.5f) * (1f - cl(((to - 0.35f) * 1.6f).toDouble()))
        val onS = MaterialColors.getColor(this, com.google.android.material.R.attr.colorOnSurface)
        val sf = MaterialColors.getColor(this, com.google.android.material.R.attr.colorSurface)
        bg.color = (onS and 0xFFFFFF) or ((a * 255).toInt() shl 24)
        c.drawRoundRect(RectF(cx - w / 2, top, cx + w / 2, top + h), h / 2, h / 2, bg)
        val fg = (sf and 0xFFFFFF) or ((a * 255).toInt() shl 24)
        val base = top + 12 * dp - fm.ascent
        if (old.isNotEmpty() && n < tTxt + 0.6) text(c, old, cx, base, fg, n, tTxt, 0.012, 0.22, true)
        text(c, cur, cx, base, fg, n, tTxt + (if (old.isEmpty()) 0.0 else 0.25), 0.03, 0.4, false)
        postInvalidateOnAnimation()
    }
}

/** One toast style for the whole app: shows [msg] in the shared pill toast, added once per activity. */
fun android.app.Activity.toast(msg: Int, anchor: View? = null) {
    val root = findViewById<android.view.ViewGroup>(android.R.id.content)
    var t: UpdateToast? = null
    for (i in 0 until root.childCount) (root.getChildAt(i) as? UpdateToast)?.let { t = it }
    val toast = t ?: UpdateToast(this, anchor).also { root.addView(it, android.view.ViewGroup.LayoutParams(-1, -1)) }
    toast.show(getString(msg), false)
}
