package com.maska12271.bib

import android.app.Application
import android.content.Context

/** The language chosen in the app (lib/lang.dart), for what the Android side says itself: en, et or ru. */
object BibLang {
    @Volatile var code = "en"
        private set

    fun load(ctx: Context) { code = BibLink.prefs(ctx).getString("lang", null) ?: "en" }

    fun set(ctx: Context, lang: String) {
        BibLink.prefs(ctx).edit().putString("lang", lang).apply()
        code = lang
    }
}

fun tr(en: String, et: String, ru: String) = when (BibLang.code) { "et" -> et; "ru" -> ru; else -> en }

/** Every way into the process (the screen, the service, the notification listener) starts here. */
class BibApplication : Application() {
    override fun onCreate() {
        super.onCreate()
        BibLang.load(this)
    }
}
