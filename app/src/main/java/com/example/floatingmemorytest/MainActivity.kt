package com.example.floatingmemorytest

import android.app.Activity
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.provider.Settings
import android.widget.Button
import android.widget.TextView
import android.widget.Toast
import java.util.Locale

class MainActivity : Activity() {

    private lateinit var coinsText: TextView
    private lateinit var healthText: TextView
    private lateinit var scoreText: TextView
    private lateinit var ratioText: TextView
    private lateinit var addressText: TextView
    private lateinit var statusText: TextView

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_main)

        coinsText = findViewById(R.id.valueCoins)
        healthText = findViewById(R.id.valueHealth)
        scoreText = findViewById(R.id.valueScore)
        ratioText = findViewById(R.id.valueRatio)
        addressText = findViewById(R.id.testAddress)
        statusText = findViewById(R.id.serviceStatus)

        // Free +/- controls: adjusted by 1, deliberately unclamped so values
        // can go below zero or far above their starting point.
        findViewById<Button>(R.id.btnCoinsMinus).setOnClickListener {
            runNative { NativeBridge.nativeAddCoins(-1) }
            refreshValues()
        }
        findViewById<Button>(R.id.btnCoinsPlus).setOnClickListener {
            runNative { NativeBridge.nativeAddCoins(1) }
            refreshValues()
        }
        findViewById<Button>(R.id.btnHealthMinus).setOnClickListener {
            runNative { NativeBridge.nativeSetHealth(NativeBridge.nativeGetHealth() - 1f) }
            refreshValues()
        }
        findViewById<Button>(R.id.btnHealthPlus).setOnClickListener {
            runNative { NativeBridge.nativeSetHealth(NativeBridge.nativeGetHealth() + 1f) }
            refreshValues()
        }
        findViewById<Button>(R.id.btnScoreMinus).setOnClickListener {
            runNative { NativeBridge.nativeSetScore(NativeBridge.nativeGetScore() - 1L) }
            refreshValues()
        }
        findViewById<Button>(R.id.btnScorePlus).setOnClickListener {
            runNative { NativeBridge.nativeSetScore(NativeBridge.nativeGetScore() + 1L) }
            refreshValues()
        }
        findViewById<Button>(R.id.btnRatioMinus).setOnClickListener {
            runNative { NativeBridge.nativeSetRatio(NativeBridge.nativeGetRatio() - 1.0) }
            refreshValues()
        }
        findViewById<Button>(R.id.btnRatioPlus).setOnClickListener {
            runNative { NativeBridge.nativeSetRatio(NativeBridge.nativeGetRatio() + 1.0) }
            refreshValues()
        }
        findViewById<Button>(R.id.btnRefresh).setOnClickListener { refreshValues() }

        findViewById<Button>(R.id.btnStartFloating).setOnClickListener { startFloating() }
        findViewById<Button>(R.id.btnStopFloating).setOnClickListener {
            stopService(Intent(this, FloatingService::class.java))
            updateStatus()
            toast("Floating menu stopped")
        }

        refreshValues()
        updateStatus()
    }

    override fun onResume() {
        super.onResume()
        refreshValues()
        updateStatus()
    }

    private fun startFloating() {
        if (!Settings.canDrawOverlays(this)) {
            toast("Izinkan 'Display over other apps' dulu, lalu kembali ke sini.")
            startActivity(
                Intent(
                    Settings.ACTION_MANAGE_OVERLAY_PERMISSION,
                    Uri.parse("package:$packageName")
                )
            )
            return
        }
        startService(Intent(this, FloatingService::class.java))
        toast("Floating bubble is showing — tap SCAN")
        updateStatus()
    }

    private fun refreshValues() {
        try {
            NativeBridge.nativeInitTest()
            coinsText.text = NativeBridge.nativeGetCoins().toString()
            healthText.text = "%.4g".format(Locale.US, NativeBridge.nativeGetHealth())
            scoreText.text = NativeBridge.nativeGetScore().toString()
            ratioText.text = "%.10g".format(Locale.US, NativeBridge.nativeGetRatio())
            val blockAddress = NativeBridge.nativeGetTestAddress()
            addressText.text =
                "test block: ${ScanFormats.formatAddress(blockAddress)} · " +
                    ScanFormats.regionLabel(NativeBridge.nativeRegionOf(blockAddress))
        } catch (error: UnsatisfiedLinkError) {
            coinsText.text = "native lib unavailable"
            addressText.text = error.message ?: "UnsatisfiedLinkError"
        }
    }

    private fun updateStatus() {
        val overlay = if (Settings.canDrawOverlays(this)) "overlay: granted" else "overlay: not granted"
        val service = if (FloatingService.isRunning) "floating menu: running" else "floating menu: stopped"
        statusText.text = "$service • $overlay"
    }

    private fun runNative(block: () -> Unit) {
        try {
            block()
        } catch (error: UnsatisfiedLinkError) {
            toast("Native library unavailable: ${error.message}")
        }
    }

    private fun toast(message: String) {
        Toast.makeText(this, message, Toast.LENGTH_SHORT).show()
    }
}
