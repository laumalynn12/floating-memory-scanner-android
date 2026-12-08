package com.example.floatingmemorytest

import android.app.Service
import android.content.Context
import android.content.Intent
import android.graphics.PixelFormat
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.view.Gravity
import android.view.LayoutInflater
import android.view.MotionEvent
import android.view.View
import android.view.ViewConfiguration
import android.view.ViewGroup
import android.view.WindowManager
import android.widget.AdapterView
import android.widget.ArrayAdapter
import android.widget.BaseAdapter
import android.widget.Button
import android.widget.EditText
import android.widget.ListView
import android.widget.ProgressBar
import android.widget.Spinner
import android.widget.TextView
import android.widget.Toast
import java.util.Locale
import kotlin.math.abs
import kotlin.math.roundToInt

class FloatingService : Service(), NativeBridge.ProgressListener {

    private lateinit var windowManager: WindowManager

    private var bubbleView: View? = null
    private var bubbleParams: WindowManager.LayoutParams? = null
    private var bubbleAttached = false

    private var panelView: View? = null
    private var panelParams: WindowManager.LayoutParams? = null
    private var panelAttached = false

    // Panel views, wired up once when the panel is first created.
    private var liveValuesView: TextView? = null
    private var progressBarView: ProgressBar? = null
    private var progressTextView: TextView? = null
    private var resultCountView: TextView? = null
    private var statsTextView: TextView? = null
    private var freezeInfoView: TextView? = null
    private var selectedView: TextView? = null
    private var resultListView: ListView? = null

    private var rows: List<ResultRow> = emptyList()
    private var selectedAddress: Long? = null
    private var rowSelectHandler: ((ResultRow) -> Unit)? = null

    // Type of the current result list. MemorySearch() refines existing hits
    // instead of rescanning, so refining under a different type would
    // (silently) intersect the old list with an unrelated byte pattern.
    private var lastSearchTypeOrdinal: Int = -1

    private val handler = Handler(Looper.getMainLooper())
    private var polling = false
    private var wasBusy = false
    private var callbackRegistered = false

    // Called on the engine worker thread by the native callback.
    override fun onProgress(progress: Float, busy: Boolean) {
        handler.post {
            progressBarView?.visibility = if (busy) View.VISIBLE else View.GONE
            progressBarView?.progress =
                (progress * 100).roundToInt().coerceIn(0, 100)
            if (busy) {
                wasBusy = true
                progressTextView?.text =
                    "Working… ${(progress * 100).roundToInt().coerceIn(0, 100)}%"
            } else {
                polling = false
                if (wasBusy) {
                    wasBusy = false
                    refreshResults()
                    refreshLiveValues()
                } else {
                    progressTextView?.text = "Ready"
                }
            }
        }
    }

    private val pollRunnable = object : Runnable {
        override fun run() {
            val busy = try {
                NativeBridge.nativeIsBusy()
            } catch (_: UnsatisfiedLinkError) {
                false
            }
            val progress = try {
                NativeBridge.nativeProgress()
            } catch (_: UnsatisfiedLinkError) {
                1f
            }

            progressBarView?.visibility = if (busy) View.VISIBLE else View.GONE
            progressBarView?.progress = (progress * 100).roundToInt().coerceIn(0, 100)
            if (busy) {
                progressTextView?.text =
                    "Working… ${(progress * 100).roundToInt().coerceIn(0, 100)}%"
                handler.postDelayed(this, 120)
            } else {
                polling = false
                if (wasBusy) {
                    wasBusy = false
                    refreshResults()
                    refreshLiveValues()
                } else {
                    progressTextView?.text = "Ready"
                }
            }
        }
    }

    override fun onCreate() {
        super.onCreate()
        isRunning = true
        windowManager = getSystemService(Context.WINDOW_SERVICE) as WindowManager
        try {
            NativeBridge.nativeInitTest()
        } catch (_: UnsatisfiedLinkError) {
            // The panel will surface this when used; keep the bubble alive.
        }
        try {
            NativeBridge.nativeSetProgressCallback(this)
            callbackRegistered = true
        } catch (_: UnsatisfiedLinkError) {
            callbackRegistered = false
        }
        showBubble()
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (bubbleView == null && panelView == null) showBubble()
        return START_NOT_STICKY
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onDestroy() {
        try {
            NativeBridge.nativeSetProgressCallback(null)
        } catch (_: UnsatisfiedLinkError) {
        }
        callbackRegistered = false
        handler.removeCallbacks(pollRunnable)
        polling = false
        try {
            NativeBridge.nativeCancel()
        } catch (_: UnsatisfiedLinkError) {
        }
        removePanel()
        removeBubble()
        isRunning = false
        super.onDestroy()
    }

    // ---------------------------------------------------------------- bubble

    private fun showBubble() {
        if (bubbleAttached) return
        val view = LayoutInflater.from(this).inflate(R.layout.floating_bubble, null)
        val params = WindowManager.LayoutParams(
            dp(68),
            dp(68),
            WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
            WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE,
            PixelFormat.TRANSLUCENT
        ).apply {
            gravity = Gravity.TOP or Gravity.START
            x = dp(20)
            y = dp(220)
        }
        bubbleView = view
        bubbleParams = params
        view.isClickable = true
        attachDrag(view, view, params) { showPanel() }
        try {
            windowManager.addView(view, params)
            bubbleAttached = true
        } catch (error: Exception) {
            toast("Cannot show overlay: ${error.message}")
        }
    }

    private fun removeBubble() {
        val view = bubbleView ?: return
        if (bubbleAttached) {
            try {
                windowManager.removeView(view)
            } catch (_: Exception) {
            }
            bubbleAttached = false
        }
    }

    // ----------------------------------------------------------------- panel

    private fun showPanel() {
        removeBubble()
        if (panelAttached) return

        if (panelView == null) {
            val view = LayoutInflater.from(this).inflate(R.layout.floating_panel, null)
            val width = minOf(
                (resources.displayMetrics.widthPixels * 0.84f).toInt(),
                dp(320)
            )
            val params = WindowManager.LayoutParams(
                width,
                WindowManager.LayoutParams.WRAP_CONTENT,
                WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
                // SOFT_INPUT_ADJUST_RESIZE is 0x10 — as a *flag* that is
                // FLAG_NOT_TOUCHABLE, which made every touch fall through
                // the panel to the activity underneath. Flags must be 0;
                // the soft-input mode belongs in softInputMode below.
                0,
                PixelFormat.TRANSLUCENT
            ).apply {
                gravity = Gravity.TOP or Gravity.START
                x = dp(12)
                y = dp(56)
                softInputMode = WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE
            }
            panelView = view
            panelParams = params
            setupPanel(view)
        }

        val view = panelView ?: return
        val params = panelParams ?: return
        attachDrag(view.findViewById<View>(R.id.panelHeader), view, params)
        try {
            windowManager.addView(view, params)
            panelAttached = true
        } catch (error: Exception) {
            toast("Cannot show panel: ${error.message}")
            showBubble()
            return
        }
        refreshLiveValues()
        refreshResults()
    }

    private fun removePanel() {
        val view = panelView ?: return
        if (panelAttached) {
            try {
                windowManager.removeView(view)
            } catch (_: Exception) {
            }
            panelAttached = false
        }
    }

    private fun hidePanelToBubble() {
        removePanel()
        showBubble()
    }

    private fun setupPanel(panel: View) {
        val inputValue = panel.findViewById<EditText>(R.id.inputValue)
        val inputOffset = panel.findViewById<EditText>(R.id.inputOffset)
        val typeSpinner = panel.findViewById<Spinner>(R.id.spinnerType)
        val rangeSpinner = panel.findViewById<Spinner>(R.id.spinnerRange)
        val compareSpinner = panel.findViewById<Spinner>(R.id.spinnerCompare)
        val inputMax = panel.findViewById<EditText>(R.id.inputMax)
        val resultList = panel.findViewById<ListView>(R.id.resultList)

        liveValuesView = panel.findViewById(R.id.panelValues)
        progressBarView = panel.findViewById(R.id.progressBar)
        progressTextView = panel.findViewById(R.id.progressText)
        resultCountView = panel.findViewById(R.id.resultCount)
        statsTextView = panel.findViewById(R.id.statsText)
        freezeInfoView = panel.findViewById(R.id.freezeInfo)
        selectedView = panel.findViewById(R.id.selectedAddress)
        resultListView = resultList

        typeSpinner.adapter = ArrayAdapter(
            this,
            android.R.layout.simple_spinner_item,
            ScanFormats.TYPE_LABELS
        ).apply {
            setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item)
        }
        rangeSpinner.adapter = ArrayAdapter(
            this,
            android.R.layout.simple_spinner_item,
            ScanFormats.REGION_LABELS
        ).apply {
            setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item)
        }
        compareSpinner.adapter = ArrayAdapter(
            this,
            android.R.layout.simple_spinner_item,
            ScanFormats.COMPARE_LABELS
        ).apply {
            setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item)
        }

        typeSpinner.onItemSelectedListener =
            object : AdapterView.OnItemSelectedListener {
                override fun onItemSelected(
                    parent: AdapterView<*>?,
                    view: View?,
                    position: Int,
                    id: Long
                ) {
                    if (lastSearchTypeOrdinal != -1 && position != lastSearchTypeOrdinal) {
                        progressTextView?.text =
                            "Type changed — tap New Search. Refine only works with " +
                                ScanFormats.typeLabel(lastSearchTypeOrdinal) + "."
                    }
                }

                override fun onNothingSelected(parent: AdapterView<*>?) {
                }
            }

        fun typedValue(): String? {
            val value = inputValue.text.toString().trim()
            if (value.isEmpty()) {
                toast("Enter a value first")
                return null
            }
            return value
        }

        fun parsedOffset(): Long? {
            val text = inputOffset.text.toString().trim()
            if (text.isEmpty()) return 0L
            val parsed = text.toLongOrNull()
            if (parsed == null) toast("Offset must be a whole number")
            return parsed
        }

        fun updateFreezeInfo() {
            val count = try {
                NativeBridge.nativeFrozenCount()
            } catch (_: UnsatisfiedLinkError) {
                0
            }
            freezeInfoView?.text = "Frozen: $count"
        }
        updateFreezeInfo()

        panel.findViewById<Button>(R.id.btnMinimize).setOnClickListener { hidePanelToBubble() }
        panel.findViewById<Button>(R.id.btnClosePanel).setOnClickListener { stopSelf() }
        panel.findViewById<Button>(R.id.btnRefreshValues).setOnClickListener {
            refreshLiveValues()
            refreshResults()
        }

        // Fresh scan: MemorySearch() refines when results already exist, so
        // clear first to make this button independent of any previous search
        // (including searches under a different type).
        panel.findViewById<Button>(R.id.btnSearch).setOnClickListener {
            val value = typedValue() ?: return@setOnClickListener
            try {
                if (NativeBridge.nativeIsBusy()) {
                    toast("Wait for the current job to finish")
                    return@setOnClickListener
                }
                NativeBridge.nativeSetRange(rangeSpinner.selectedItemPosition)
                NativeBridge.nativeClear()
                rows = emptyList()
                selectedAddress = null
                lastSearchTypeOrdinal = typeSpinner.selectedItemPosition
                updateSelectedLabel()
                resultList.adapter = ResultAdapter(rows)
                resultCountView?.text = "Results: 0"
                NativeBridge.nativeSearch(value, lastSearchTypeOrdinal)
                progressTextView?.text = "New search…"
                startPolling()
            } catch (error: UnsatisfiedLinkError) {
                toast("Native library unavailable")
            }
        }

        // Narrow the current list. Only meaningful with the same type as the
        // search that produced the list (and a changed value, e.g. after
        // adjusting a test value in the main UI).
        panel.findViewById<Button>(R.id.btnRefine).setOnClickListener {
            val value = typedValue() ?: return@setOnClickListener
            try {
                if (NativeBridge.nativeIsBusy()) {
                    toast("Wait for the current job to finish")
                    return@setOnClickListener
                }
                if (NativeBridge.nativeResultCount() == 0) {
                    toast("Nothing to refine yet — tap New Search first")
                    return@setOnClickListener
                }
                val type = typeSpinner.selectedItemPosition
                if (lastSearchTypeOrdinal != -1 && type != lastSearchTypeOrdinal) {
                    toast(
                        "Type changed: Refine would filter the " +
                            "${ScanFormats.typeLabel(lastSearchTypeOrdinal)} list. " +
                            "Tap New Search for ${ScanFormats.typeLabel(type)}."
                    )
                    return@setOnClickListener
                }
                NativeBridge.nativeSearch(value, type)
                progressTextView?.text = "Refining…"
                startPolling()
            } catch (error: UnsatisfiedLinkError) {
                toast("Native library unavailable")
            }
        }

        panel.findViewById<Button>(R.id.btnCompare).setOnClickListener {
            try {
                if (NativeBridge.nativeIsBusy()) {
                    toast("Wait for the current job to finish")
                    return@setOnClickListener
                }
                val type = typeSpinner.selectedItemPosition
                val mode = compareSpinner.selectedItemPosition
                val hasResults = NativeBridge.nativeResultCount() > 0
                val typeMismatch =
                    hasResults && lastSearchTypeOrdinal != -1 &&
                        type != lastSearchTypeOrdinal

                if (mode <= 2) {
                    val minValue = typedValue() ?: return@setOnClickListener
                    val maxText = inputMax.text.toString().trim()
                    if (mode == 0 && maxText.isEmpty()) {
                        toast("Enter Max for Between")
                        return@setOnClickListener
                    }
                    if (typeMismatch) {
                        toast(
                            "Type changed: tap New Search for " +
                                ScanFormats.typeLabel(type)
                        )
                        return@setOnClickListener
                    }
                    if (!hasResults) {
                        NativeBridge.nativeSetRange(rangeSpinner.selectedItemPosition)
                        lastSearchTypeOrdinal = type
                        progressTextView?.text = "Range search…"
                    } else {
                        progressTextView?.text = "Range filter…"
                    }
                    NativeBridge.nativeSearchRange(
                        minValue,
                        maxText.ifEmpty { "0" },
                        type,
                        mode
                    )
                } else {
                    if (!hasResults) {
                        toast("Nothing to compare yet — New Search first")
                        return@setOnClickListener
                    }
                    if (typeMismatch) {
                        toast(
                            "Type changed: compare uses the " +
                                ScanFormats.typeLabel(lastSearchTypeOrdinal) +
                                " list. Tap New Search for " +
                                ScanFormats.typeLabel(type) + "."
                        )
                        return@setOnClickListener
                    }
                    var delta = "0"
                    if (mode >= 7) {
                        delta = typedValue() ?: return@setOnClickListener
                    }
                    NativeBridge.nativeCompare(mode - 3, delta, type)
                    progressTextView?.text = "Comparing…"
                }
                startPolling()
            } catch (error: UnsatisfiedLinkError) {
                toast("Native library unavailable")
            }
        }

        panel.findViewById<Button>(R.id.btnClear).setOnClickListener {
            try {
                NativeBridge.nativeCancel()
                NativeBridge.nativeClear()
            } catch (_: UnsatisfiedLinkError) {
            }
            rows = emptyList()
            selectedAddress = null
            updateSelectedLabel()
            resultList.adapter = ResultAdapter(rows)
            resultCountView?.text = "Results: 0"
            lastSearchTypeOrdinal = -1
            progressTextView?.text = "Cleared"
            refreshLiveValues()
        }

        panel.findViewById<Button>(R.id.btnWriteSelected).setOnClickListener {
            val address = selectedAddress
            if (address == null) {
                toast("Tap a result first")
                return@setOnClickListener
            }
            val value = typedValue() ?: return@setOnClickListener
            try {
                val result = NativeBridge.nativeWriteAt(
                    address,
                    value,
                    typeSpinner.selectedItemPosition
                )
                if (result.isNullOrEmpty()) {
                    toast("Invalid value for this type")
                } else {
                    toast("Wrote $result @ ${ScanFormats.formatAddress(address)}")
                    refreshLiveValues()
                    refreshResults()
                }
            } catch (_: UnsatisfiedLinkError) {
                toast("Native library unavailable")
            }
        }

        panel.findViewById<Button>(R.id.btnFreezeSelected).setOnClickListener {
            val address = selectedAddress
            if (address == null) {
                toast("Tap a result first")
                return@setOnClickListener
            }
            val value = typedValue() ?: return@setOnClickListener
            try {
                NativeBridge.nativeFreeze(
                    address,
                    value,
                    typeSpinner.selectedItemPosition
                )
                updateFreezeInfo()
                toast("Frozen $value @ ${ScanFormats.formatAddress(address)}")
            } catch (_: UnsatisfiedLinkError) {
                toast("Native library unavailable")
            }
        }

        panel.findViewById<Button>(R.id.btnUnfreezeSelected).setOnClickListener {
            val address = selectedAddress
            if (address == null) {
                toast("Tap a result first")
                return@setOnClickListener
            }
            try {
                NativeBridge.nativeUnfreeze(address)
                updateFreezeInfo()
                toast("Unfroze ${ScanFormats.formatAddress(address)}")
            } catch (_: UnsatisfiedLinkError) {
                toast("Native library unavailable")
            }
        }

        panel.findViewById<Button>(R.id.btnClearFreeze).setOnClickListener {
            try {
                NativeBridge.nativeClearFreeze()
                updateFreezeInfo()
                toast("All frozen values cleared")
            } catch (_: UnsatisfiedLinkError) {
                toast("Native library unavailable")
            }
        }

        panel.findViewById<Button>(R.id.btnOffsetFilter).setOnClickListener {
            val value = typedValue() ?: return@setOnClickListener
            val offset = parsedOffset() ?: return@setOnClickListener
            try {
                NativeBridge.nativeOffset(value, offset, typeSpinner.selectedItemPosition)
                progressTextView?.text = "Filtering @ offset $offset…"
                startPolling()
            } catch (_: UnsatisfiedLinkError) {
                toast("Native library unavailable")
            }
        }

        panel.findViewById<Button>(R.id.btnWriteAll).setOnClickListener {
            val value = typedValue() ?: return@setOnClickListener
            val offset = parsedOffset() ?: return@setOnClickListener
            try {
                NativeBridge.nativeWrite(value, offset, typeSpinner.selectedItemPosition)
                progressTextView?.text = "Writing @ offset $offset…"
                startPolling()
            } catch (_: UnsatisfiedLinkError) {
                toast("Native library unavailable")
            }
        }

        // Row roots are clickable and report through this handler (see
        // ResultAdapter); the ListView item-click below is a fallback.
        rowSelectHandler = { row ->
            selectedAddress = row.address
            inputValue.setText(row.value)
            inputValue.setSelection(inputValue.text.length)
            typeSpinner.setSelection(row.typeOrdinal, false)
            updateSelectedLabel()
        }

        resultList.onItemClickListener =
            AdapterView.OnItemClickListener { _, _, position, _ ->
                val row = rows.getOrNull(position) ?: return@OnItemClickListener
                rowSelectHandler?.invoke(row)
            }
    }

    // ------------------------------------------------------------ engine calls

    private fun startPolling() {
        wasBusy = try {
            NativeBridge.nativeIsBusy()
        } catch (_: UnsatisfiedLinkError) {
            false
        }
        progressBarView?.visibility = View.VISIBLE
        progressBarView?.progress = 0
        // With the native callback registered, onProgress() drives the UI;
        // polling remains only as a fallback if registration failed.
        if (!callbackRegistered && !polling) {
            polling = true
            handler.post(pollRunnable)
        }
    }

    private fun refreshLiveValues() {
        val view = liveValuesView ?: return
        try {
            NativeBridge.nativeInitTest()
            val blockAddress = NativeBridge.nativeGetTestAddress()
            view.text =
                "Coins  ${NativeBridge.nativeGetCoins()}\n" +
                    "Health ${"%.4g".format(Locale.US, NativeBridge.nativeGetHealth())}\n" +
                    "Score  ${NativeBridge.nativeGetScore()}\n" +
                    "Ratio  ${"%.10g".format(Locale.US, NativeBridge.nativeGetRatio())}\n" +
                    "Block  ${ScanFormats.formatAddress(blockAddress)} · " +
                    ScanFormats.regionLabel(NativeBridge.nativeRegionOf(blockAddress))
        } catch (_: UnsatisfiedLinkError) {
            view.text = "Native library unavailable"
        }
    }

    private fun refreshResults() {
        val listView = resultListView ?: return
        try {
            val count = NativeBridge.nativeResultCount()
            val lines = NativeBridge.nativeResultSnapshotLines()

            rows = lines.mapNotNull { line ->
                val parts = line.split("|")
                val address = parts.getOrNull(0)?.toLongOrNull()
                if (parts.size < 5 || address == null) {
                    null
                } else {
                    ResultRow(
                        address = address,
                        typeOrdinal = parts.getOrNull(2)?.toIntOrNull() ?: 0,
                        value = parts.getOrNull(4) ?: "",
                        regionOrdinal = parts.getOrNull(3)?.toIntOrNull() ?: 0
                    )
                }
            }
            listView.adapter = ResultAdapter(rows)
            resultCountView?.text =
                if (count > MAX_DISPLAYED) {
                    "Results: $count (showing first $MAX_DISPLAYED)"
                } else {
                    "Results: $count"
                }
            statsTextView?.text = NativeBridge.nativeStatsLine() ?: ""
            val busyNow = try {
                NativeBridge.nativeIsBusy()
            } catch (_: UnsatisfiedLinkError) {
                false
            }
            if (!busyNow) {
                progressTextView?.text =
                    if (count == 0) "Ready" else "Done — $count result(s)"
            }
        } catch (_: UnsatisfiedLinkError) {
            resultCountView?.text = "Results unavailable"
        }
    }

    private fun updateSelectedLabel() {
        val address = selectedAddress
        selectedView?.text =
            if (address == null) {
                "Tap a result to edit it. Nothing selected."
            } else {
                "Selected: ${ScanFormats.formatAddress(address)} — edit Value, then Write Selected."
            }
    }

    // ---------------------------------------------------------------- helpers

    private fun attachDrag(
        touchView: View,
        targetView: View,
        params: WindowManager.LayoutParams,
        onTap: (() -> Unit)? = null
    ) {
        var downRawX = 0f
        var downRawY = 0f
        var downParamX = 0
        var downParamY = 0
        var moved = false
        // 8 raw px was far below the platform touch slop, so ordinary taps
        // registered as drags and ACTION_UP never fired the tap action.
        val touchSlop = ViewConfiguration.get(touchView.context).scaledTouchSlop

        touchView.setOnTouchListener { _, event ->
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    downRawX = event.rawX
                    downRawY = event.rawY
                    downParamX = params.x
                    downParamY = params.y
                    moved = false
                    true
                }
                MotionEvent.ACTION_MOVE -> {
                    val dx = event.rawX - downRawX
                    val dy = event.rawY - downRawY
                    if (!moved && (abs(dx) > touchSlop || abs(dy) > touchSlop)) moved = true
                    if (moved) {
                        params.x = downParamX + dx.roundToInt()
                        params.y = downParamY + dy.roundToInt()
                        try {
                            windowManager.updateViewLayout(targetView, params)
                        } catch (_: Exception) {
                        }
                    }
                    true
                }
                MotionEvent.ACTION_UP -> {
                    if (!moved) onTap?.invoke()
                    true
                }
                MotionEvent.ACTION_CANCEL -> {
                    moved = false
                    true
                }
                else -> false
            }
        }
    }

    private fun dp(value: Int): Int = (value * resources.displayMetrics.density).roundToInt()

    private fun toast(message: String) {
        Toast.makeText(applicationContext, message, Toast.LENGTH_SHORT).show()
    }

    private data class ResultRow(
        val address: Long,
        val typeOrdinal: Int,
        val value: String,
        val regionOrdinal: Int
    )

    private inner class ResultAdapter(
        private val items: List<ResultRow>
    ) : BaseAdapter() {
        override fun getCount(): Int = items.size

        override fun getItem(position: Int): ResultRow = items[position]

        override fun getItemId(position: Int): Long = items[position].address

        override fun getView(
            position: Int,
            convertView: View?,
            parent: ViewGroup
        ): View {
            val view = convertView ?: LayoutInflater.from(parent.context)
                .inflate(R.layout.result_item, parent, false)
            val row = items[position]
            view.findViewById<TextView>(R.id.resultAddress).text =
                ScanFormats.formatAddress(row.address)
            view.findViewById<TextView>(R.id.resultValue).text = row.value
            view.findViewById<TextView>(R.id.resultType).text =
                ScanFormats.typeLabel(row.typeOrdinal)
            view.findViewById<TextView>(R.id.resultRegion).text =
                "Region: ${ScanFormats.regionLabel(row.regionOrdinal)}"
            // The root handles the tap so selection does not depend on the
            // ListView's item-click (children used to swallow it).
            view.isClickable = true
            view.setOnClickListener { rowSelectHandler?.invoke(row) }
            return view
        }
    }

    companion object {
        private const val MAX_DISPLAYED = 200

        @Volatile
        var isRunning: Boolean = false
            private set
    }
}
