package app.keyra.android.autofill

import app.keyra.android.match.Target
import java.util.UUID

// No serialized form or generated toString containing credentials.
internal class SaveDraft(val target: Target, val username: String, val password: String)

/** Single use across automatic delivery and foreground recovery. Time includes device sleep. */
internal class SaveSlot(private val now: () -> Long) {
    private var id: String? = null
    private var draft: SaveDraft? = null
    private var deadline = 0L

    @Synchronized fun offer(value: SaveDraft): String {
        val request = UUID.randomUUID().toString()
        id = request
        draft = value
        deadline = now() + LIFETIME_MS
        return request
    }

    @Synchronized fun pending(): String? {
        if (now() >= deadline) clear()
        return id
    }

    @Synchronized fun take(request: String): SaveDraft? {
        if (request != pending()) return null
        return draft.also { clear() }
    }

    @Synchronized fun clear() {
        id = null
        draft = null
    }

    companion object { const val LIFETIME_MS = 60_000L }
}
