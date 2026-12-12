package com.harman.usbcam

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.drawable.Drawable
import android.os.Bundle
import android.os.SystemClock
import android.util.AttributeSet
import android.view.MotionEvent
import android.view.View
import android.view.accessibility.AccessibilityNodeInfo
import androidx.core.graphics.ColorUtils
import com.google.android.material.color.MaterialColors
import kotlin.math.abs
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/*
 * Phone port of the desktop "machined key" look (usbcam_gui.inc: KeyGfx / KeyRidges / SwitchGfx / BitrateSlider).
 * Same geometry (dp = desktop dp), same gradients/alphas, same exponential easing (value += (goal - value) * min(1, dt * speed)).
 * Colours come from the theme, so the light/dark palettes (and the always-dark camera screen) follow automatically.
 */

class KeyPal(c: Context) {
    val lt: Boolean
    val pri: Int
    val outl: Int
    val high: Int
    val card: Int
    val onSurf: Int
    val onPri: Int
    val stage: Int
    init {
        val surf = MaterialColors.getColor(c, com.google.android.material.R.attr.colorSurface, Color.BLACK)
        lt = ColorUtils.calculateLuminance(surf) > 0.5
        pri = MaterialColors.getColor(c, com.google.android.material.R.attr.colorPrimary, 0xFFC24A00.toInt())
        outl = MaterialColors.getColor(c, com.google.android.material.R.attr.colorOutline, 0xFF707070.toInt())
        onPri = MaterialColors.getColor(c, com.google.android.material.R.attr.colorOnPrimary, Color.WHITE)
        onSurf = MaterialColors.getColor(c, com.google.android.material.R.attr.colorOnSurface, if (lt) 0xFF161616.toInt() else 0xFFEDEDED.toInt())
        high = MaterialColors.getColor(c, com.google.android.material.R.attr.colorSurfaceContainerHigh, if (lt) 0xFFE8E8E8.toInt() else 0xFF2C2C2C.toInt())
        card = MaterialColors.getColor(c, com.google.android.material.R.attr.colorSurfaceContainer, if (lt) Color.WHITE else 0xFF1D1D1D.toInt())
        stage = if (lt) 0xFFE2E2E2.toInt() else 0xFF0A0A0A.toInt()
    }
}

internal fun animTo(cur: Float, goal: Float, speed: Float, dt: Float): Float {
    val n = cur + (goal - cur) * min(1f, dt * speed)
    return if (abs(goal - n) < 0.002f) goal else n
}

internal object KeyDraw {
    private val p = Paint(Paint.ANTI_ALIAS_FLAG)
    private val r = RectF()
    fun a(c: Int, al: Float): Int = ColorUtils.setAlphaComponent(c, (al.coerceIn(0f, 1f) * 255f).roundToInt())
    fun mix(x: Int, y: Int, t: Float): Int = ColorUtils.blendARGB(x, y, t.coerceIn(0f, 1f))

    fun rr(cv: Canvas, x0: Float, y0: Float, x1: Float, y1: Float, rad: Float, color: Int) {
        p.shader = null; p.style = Paint.Style.FILL; p.color = color
        val q = max(0f, min(rad, min(x1 - x0, y1 - y0) / 2f)); r.set(x0, y0, x1, y1); cv.drawRoundRect(r, q, q, p)
    }
    fun rrGrad(cv: Canvas, x0: Float, y0: Float, x1: Float, y1: Float, rad: Float, c0: Int, c1: Int) {
        p.style = Paint.Style.FILL; p.color = Color.BLACK
        p.shader = LinearGradient(0f, y0, 0f, y1, c0, c1, Shader.TileMode.CLAMP)
        val q = max(0f, min(rad, min(x1 - x0, y1 - y0) / 2f)); r.set(x0, y0, x1, y1); cv.drawRoundRect(r, q, q, p)
        p.shader = null
    }
    fun ring(cv: Canvas, x0: Float, y0: Float, x1: Float, y1: Float, rad: Float, w: Float, c0: Int, c1: Int) {
        p.style = Paint.Style.STROKE; p.strokeWidth = w; p.color = Color.BLACK
        p.shader = LinearGradient(0f, y0, 0f, y1, c0, c1, Shader.TileMode.CLAMP)
        r.set(x0 + w / 2f, y0 + w / 2f, x1 - w / 2f, y1 - w / 2f); val q = max(0f, rad - w / 2f); cv.drawRoundRect(r, q, q, p)
        p.shader = null; p.style = Paint.Style.FILL
    }
    fun outline(cv: Canvas, x0: Float, y0: Float, x1: Float, y1: Float, rad: Float, w: Float, color: Int) {
        p.shader = null; p.style = Paint.Style.STROKE; p.strokeWidth = w; p.color = color
        r.set(x0 + w / 2f, y0 + w / 2f, x1 - w / 2f, y1 - w / 2f); val q = max(0f, rad - w / 2f); cv.drawRoundRect(r, q, q, p)
        p.style = Paint.Style.FILL
    }
    fun circle(cv: Canvas, cx: Float, cy: Float, rad: Float, color: Int, stroke: Float = 0f) {
        p.shader = null; p.color = color
        if (stroke > 0f) { p.style = Paint.Style.STROKE; p.strokeWidth = stroke } else p.style = Paint.Style.FILL
        cv.drawCircle(cx, cy, rad, p); p.style = Paint.Style.FILL
    }

    /** Raised machined key: soft shadow, metal gradient, gloss, light bounce, lit rim. hv 0..1 = hover/press brightness, lit 0..1 = LED-on (rim + glow in the brand colour). */
    fun key(cv: Canvas, pal: KeyPal, dp: Float, x: Float, y: Float, w: Float, h: Float, kr: Float, hv: Float, lit: Float = 0f, tintTop: Int = 0, tintBot: Int = 0) {
        val lt = pal.lt; val x1 = x + w; val y1 = y + h; val so = 1.6f * dp
        val shA = if (lt) 0.16f else 0.34f
        for (i in 3 downTo 1) { val e = i * 1.2f * dp; rr(cv, x - e, y + so - e, x1 + e, y1 + so + e, kr + e, a(Color.BLACK, shA * 0.22f)) }
        if (lit > 0.01f) for (i in 3 downTo 1) { val e = i * 1.5f * dp; rr(cv, x - e, y - e, x1 + e, y1 + e, kr + e, a(pal.pri, 0.10f * lit)) }
        rr(cv, x, y + so, x1, y1 + so, kr, a(Color.BLACK, shA))
        val top = if (lt) mix(Color.WHITE, 0xFFEDEDED.toInt(), 0.5f * hv) else mix(pal.outl, Color.WHITE, 0.46f + 0.14f * hv)
        val bot = if (lt) 0xFFC4C4C4.toInt() else mix(pal.outl, Color.BLACK, 0.46f - 0.08f * hv)
        rrGrad(cv, x, y, x1, y1, kr, if (tintTop != 0) tintTop else top, if (tintBot != 0) tintBot else bot)
        rrGrad(cv, x + 1.3f * dp, y + 1.3f * dp, x1 - 1.3f * dp, y + h * 0.52f, kr - 1.3f * dp, a(Color.WHITE, (if (lt) 0.60f else 0.34f) + 0.02f), a(Color.WHITE, 0.02f))
        rrGrad(cv, x + 1.6f * dp, y + h * 0.64f, x1 - 1.6f * dp, y1 - 1.3f * dp, kr - 1.6f * dp, a(Color.WHITE, 0f), a(Color.WHITE, 0.12f))
        val litRim = mix(pal.pri, Color.WHITE, 0.25f)
        val c0 = mix(a(Color.WHITE, if (lt) 0.95f else 0.55f), litRim, lit)
        val c1 = mix(a(Color.BLACK, if (lt) 0.34f else 0.55f), a(pal.pri, 0.9f), lit * 0.6f)
        ring(cv, x, y, x1, y1, kr, max(1.2f * dp, 1.5f), c0, c1)
    }

    /** Three machined grip ridges (dark groove with a light lip). */
    fun ridges(cv: Canvas, pal: KeyPal, dp: Float, tx: Float, ty: Float, tw: Float, th: Float) {
        val lt = pal.lt; val gy0 = ty + th * 0.28f; val gy1 = ty + th * 0.72f; val gw = 2f * dp
        val d = if (lt) 0.30f else 0.52f
        for (k in -1..1) {
            val gx = tx + tw * 0.5f + k * 4f * dp - gw * 0.5f
            rrGrad(cv, gx, gy0, gx + gw, gy1, gw * 0.5f, a(Color.BLACK, d * 0.85f), a(Color.BLACK, d))
            rr(cv, gx + gw * 0.75f, gy0 + dp, gx + gw * 0.75f + 1.2f * dp, gy1 + dp, 0.6f * dp, a(Color.WHITE, if (lt) 0.85f else 0.30f))
        }
    }
}

/** Shared frame timing: dt clamped to 1/30 s like the desktop Anim(). */
abstract class KeyBase(ctx: Context, attrs: AttributeSet?) : View(ctx, attrs) {
    protected val dp = resources.displayMetrics.density
    protected val pal by lazy(LazyThreadSafetyMode.NONE) { KeyPal(context) }
    private var lastNs = 0L
    protected fun frameDt(): Float {
        val now = SystemClock.elapsedRealtimeNanos()
        val dt = if (lastNs == 0L) 1f / 60f else min((now - lastNs) / 1e9f, 1f / 30f)
        lastNs = now; return dt
    }
    protected fun idle() { lastNs = 0L }
}

/** Rocker switch (52x30dp): recessed track with inner shadow, brand-colour fill when on, raised key with ridges, I / O mark. Drop-in for MaterialSwitch. */
class KeySwitch @JvmOverloads constructor(ctx: Context, attrs: AttributeSet? = null) : KeyBase(ctx, attrs) {
    fun interface OnCheckedChangeListener { fun onCheckedChanged(v: KeySwitch, isChecked: Boolean) }
    private var listener: OnCheckedChangeListener? = null
    fun setOnCheckedChangeListener(l: OnCheckedChangeListener?) { listener = l }
    private var t = 0f
    private var hv = 0f
    private var down = false
    var isChecked: Boolean = false
        set(v) {
            if (field == v) return
            field = v
            if (!isLaidOut) t = if (v) 1f else 0f
            invalidate(); listener?.onCheckedChanged(this, v)
        }

    init { isClickable = true; isFocusable = true }

    override fun setEnabled(enabled: Boolean) { super.setEnabled(enabled); alpha = if (enabled) 1f else 0.38f }
    override fun onMeasure(wSpec: Int, hSpec: Int) = setMeasuredDimension(resolveSize((52 * dp).toInt(), wSpec), resolveSize((30 * dp).toInt(), hSpec))
    override fun performClick(): Boolean { isChecked = !isChecked; return super.performClick() }
    override fun onTouchEvent(e: MotionEvent): Boolean {
        if (!isEnabled) return false
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> { down = true; invalidate() }
            MotionEvent.ACTION_UP -> { val inside = e.x in 0f..width.toFloat() && e.y in 0f..height.toFloat(); down = false; if (inside) performClick(); invalidate() }
            MotionEvent.ACTION_CANCEL -> { down = false; invalidate() }
        }
        return true
    }
    override fun onInitializeAccessibilityNodeInfo(info: AccessibilityNodeInfo) {
        super.onInitializeAccessibilityNodeInfo(info)
        info.className = "android.widget.Switch"; info.isCheckable = true; info.isChecked = isChecked
    }

    override fun onDraw(cv: Canvas) {
        val dt = frameDt()
        val goal = if (isChecked) 1f else 0f
        t = animTo(t, goal, 16f, dt); hv = animTo(hv, if (down) 1f else 0f, 14f, dt)
        val w = 52f * dp; val h = 30f * dp; val rr = 9f * dp
        val ox = (width - w) / 2f; val oy = (height - h) / 2f
        val lt = pal.lt
        cv.save(); cv.translate(ox, oy)
        val offc = if (lt) KeyDraw.mix(pal.stage, pal.outl, 0.12f) else KeyDraw.mix(pal.stage, pal.high, 0.25f + 0.12f * hv)
        val onc = KeyDraw.mix(pal.pri, Color.BLACK, if (lt) 0f else 0.25f)
        KeyDraw.rr(cv, 0f, 0f, w, h, rr, KeyDraw.mix(offc, onc, t))
        val sh = if (lt) 0.26f else 0.58f
        KeyDraw.rrGrad(cv, 0f, 0f, w, h, rr, KeyDraw.a(Color.BLACK, sh), KeyDraw.a(Color.BLACK, 0f))   // inner shadow
        KeyDraw.outline(cv, 0f, 0f, w, h, rr, 1.5f * dp, KeyDraw.mix(pal.outl, KeyDraw.mix(pal.pri, Color.WHITE, 0.25f), t))
        // I / O mark on the free side
        if (t > 0.02f) { val x = 12f * dp; KeyDraw.rr(cv, x, h / 2f - 5f * dp, x + 2f * dp, h / 2f + 5f * dp, dp, KeyDraw.a(KeyDraw.mix(pal.pri, Color.WHITE, 0.85f), t)) }
        if (t < 0.98f) KeyDraw.circle(cv, w - 12f * dp, h / 2f, 3.6f * dp, KeyDraw.a(pal.outl, 1f - t), 1.6f * dp)
        val tw = 24f * dp; val th = 22f * dp
        val tx = floor(4f * dp + (w - 8f * dp - tw) * t + 0.5f); val ty = floor((h - th) / 2f + 0.5f)
        KeyDraw.key(cv, pal, dp, tx, ty, tw, th, 6f * dp, hv)
        KeyDraw.ridges(cv, pal, dp, tx, ty, tw, th)
        cv.restore()
        if (t != goal || hv != (if (down) 1f else 0f)) postInvalidateOnAnimation() else idle()
    }
}

/** Slider with the machined key thumb: recessed track, brand-colour fill, key with ridges (brightens while pressed). Integer steps like the old Slider (stepSize 1). */
class KeySlider @JvmOverloads constructor(ctx: Context, attrs: AttributeSet? = null) : KeyBase(ctx, attrs) {
    var valueFrom = 0f
    var valueTo = 100f
        set(v) { field = v; if (value > v) value = v; invalidate() }
    var value = 0f
        set(v) { field = v.coerceIn(valueFrom, valueTo); invalidate() }
    var onChange: ((Float, Boolean) -> Unit)? = null
    var onTracking: ((Boolean) -> Unit)? = null
    private var hv = 0f
    private var down = false

    init { isClickable = true; isFocusable = true }

    override fun setEnabled(enabled: Boolean) { super.setEnabled(enabled); alpha = if (enabled) 1f else 0.38f }
    override fun onMeasure(wSpec: Int, hSpec: Int) = setMeasuredDimension(resolveSize((200 * dp).toInt(), wSpec), resolveSize((40 * dp).toInt(), hSpec))

    private fun setFromX(x: Float) {
        val x0 = 12f * dp; val x1 = width - 12f * dp
        if (x1 <= x0) return
        val t = ((x - x0) / (x1 - x0)).coerceIn(0f, 1f)
        val nv = valueFrom + (t * (valueTo - valueFrom)).roundToInt()
        if (nv != value) { value = nv; onChange?.invoke(nv, true) }
    }
    override fun onTouchEvent(e: MotionEvent): Boolean {
        if (!isEnabled) return false
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> { parent?.requestDisallowInterceptTouchEvent(true); down = true; onTracking?.invoke(true); setFromX(e.x); invalidate() }
            MotionEvent.ACTION_MOVE -> setFromX(e.x)
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> { down = false; onTracking?.invoke(false); invalidate() }
        }
        return true
    }
    override fun performAccessibilityAction(action: Int, args: Bundle?): Boolean {
        val d = when (action) { AccessibilityNodeInfo.ACTION_SCROLL_FORWARD -> 1f; AccessibilityNodeInfo.ACTION_SCROLL_BACKWARD -> -1f; else -> return super.performAccessibilityAction(action, args) }
        val nv = (value + d).coerceIn(valueFrom, valueTo); if (nv != value) { value = nv; onChange?.invoke(nv, true) }; return true
    }
    override fun onInitializeAccessibilityNodeInfo(info: AccessibilityNodeInfo) {
        super.onInitializeAccessibilityNodeInfo(info)
        info.className = "android.widget.SeekBar"
        info.addAction(AccessibilityNodeInfo.ACTION_SCROLL_FORWARD); info.addAction(AccessibilityNodeInfo.ACTION_SCROLL_BACKWARD)
    }

    override fun onDraw(cv: Canvas) {
        val dt = frameDt()
        val goal = if (down) 1f else 0f
        hv = animTo(hv, goal, 16f, dt)
        val w = width.toFloat(); val cy = height / 2f; val lt = pal.lt
        val trk = 6f * dp; val t0 = cy - trk / 2f; val t1 = cy + trk / 2f
        val x0 = 12f * dp; val x1 = w - 12f * dp
        val span = valueTo - valueFrom
        val kx = x0 + (x1 - x0) * (if (span > 0f) (value - valueFrom) / span else 0f)
        KeyDraw.rr(cv, 0f, t0, w, t1, trk / 2f, KeyDraw.mix(pal.card, pal.outl, 0.55f))
        if (kx > trk) KeyDraw.rr(cv, 0f, t0, kx, t1, trk / 2f, pal.pri)
        KeyDraw.rrGrad(cv, 0f, t0, w, t1, trk / 2f, KeyDraw.a(Color.BLACK, if (lt) 0.26f else 0.55f), KeyDraw.a(Color.BLACK, 0f))
        KeyDraw.outline(cv, 0f, t0, w, t1, trk / 2f, dp, pal.outl)
        val kw = 22f * dp; val kh = 26f * dp
        val kx0 = floor(kx - kw / 2f + 0.5f); val ky0 = floor(cy - kh / 2f + 0.5f)
        KeyDraw.key(cv, pal, dp, kx0, ky0, kw, kh, 7f * dp, hv)
        KeyDraw.ridges(cv, pal, dp, kx0, ky0, kw, kh)
        if (hv != goal) postInvalidateOnAnimation() else idle()
    }
}

/** Icon button as a raised key (replaces the round tonal Material icon buttons). Checkable ones light up (brand rim + glow + tinted icon) when checked. */
class KeyIconButton @JvmOverloads constructor(ctx: Context, attrs: AttributeSet? = null) : KeyBase(ctx, attrs) {
    private var icon: Drawable? = null
    var isCheckable = false
    private var lit = 0f
    private var hv = 0f
    private var down = false
    var isChecked: Boolean = false
        set(v) { if (field == v) return; field = v; if (!isLaidOut) lit = if (v) 1f else 0f; invalidate() }

    init {
        val a = ctx.obtainStyledAttributes(attrs, intArrayOf(android.R.attr.src, android.R.attr.checkable))
        icon = a.getDrawable(0)?.mutate(); isCheckable = a.getBoolean(1, false); a.recycle()
        isClickable = true; isFocusable = true
    }

    override fun performClick(): Boolean { if (isCheckable) isChecked = !isChecked; return super.performClick() }
    override fun onTouchEvent(e: MotionEvent): Boolean {
        if (!isEnabled) return false
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> { down = true; invalidate() }
            MotionEvent.ACTION_UP -> { val inside = e.x in 0f..width.toFloat() && e.y in 0f..height.toFloat(); down = false; if (inside) performClick(); invalidate() }
            MotionEvent.ACTION_CANCEL -> { down = false; invalidate() }
        }
        return true
    }
    override fun onInitializeAccessibilityNodeInfo(info: AccessibilityNodeInfo) {
        super.onInitializeAccessibilityNodeInfo(info)
        info.className = "android.widget.Button"; if (isCheckable) { info.isCheckable = true; info.isChecked = isChecked }
    }

    override fun onDraw(cv: Canvas) {
        val dt = frameDt()
        val lg = if (isChecked) 1f else 0f; val hg = if (down) 1f else 0f
        lit = animTo(lit, lg, 16f, dt); hv = animTo(hv, hg, 14f, dt)
        val side = min(width, height) - 8f * dp
        val x = (width - side) / 2f; val y = (height - side) / 2f
        // Not grey (grey reads as "disabled"): resting = dark glass key with a white icon, checked = brand-orange key with a dark-on-orange icon
        val dkTop = KeyDraw.mix(0xFF3C3C40.toInt(), Color.WHITE, 0.10f * hv); val dkBot = KeyDraw.mix(0xFF18181A.toInt(), Color.WHITE, 0.06f * hv)
        val orTop = KeyDraw.mix(pal.pri, Color.WHITE, 0.30f + 0.10f * hv); val orBot = KeyDraw.mix(pal.pri, Color.BLACK, 0.30f - 0.06f * hv)
        KeyDraw.key(cv, pal, dp, x, y, side, side, 0.30f * side, hv, lit, KeyDraw.mix(dkTop, orTop, lit), KeyDraw.mix(dkBot, orBot, lit))
        icon?.let { d ->
            val s = min(28f * dp, side * 0.58f); val cx = width / 2f; val cy = height / 2f
            d.setTint(KeyDraw.mix(0xFFF4F4F4.toInt(), pal.onPri, lit))
            d.setBounds((cx - s / 2f).roundToInt(), (cy - s / 2f).roundToInt(), (cx + s / 2f).roundToInt(), (cy + s / 2f).roundToInt())
            d.draw(cv)
        }
        if (lit != lg || hv != hg) postInvalidateOnAnimation() else idle()
    }
}
