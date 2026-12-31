package app.keyra.android

import app.keyra.android.autofill.SaveDraft
import app.keyra.android.autofill.SaveSlot
import app.keyra.android.match.Target
import org.junit.Assert.*
import org.junit.Test

class SaveSlotTest {
    private var time = 0L
    private val slot = SaveSlot { time }
    private val sample = SaveDraft(Target(null, "example.app"), "sample", "test only")

    @Test fun foregroundAndSystemShareOneRequest() {
        val id = slot.offer(sample)
        assertEquals(id, slot.pending())
        assertSame(sample, slot.take(id))
        assertNull(slot.take(id))
        assertNull(slot.pending())
    }

    @Test fun delayedDeliveryNeverTakesAnotherDraft() {
        val old = slot.offer(sample)
        val current = slot.offer(sample)
        assertNull(slot.take(old))
        assertSame(sample, slot.take(current))
        val last = slot.offer(sample)
        slot.clear()
        assertNull(slot.take(last))
    }

    @Test fun absoluteDeadlineIsNotExtendedByPolling() {
        val id = slot.offer(sample)
        time = 59_999
        assertEquals(id, slot.pending())
        time++
        assertNull(slot.take(id))
        assertNull(slot.pending())
    }
}
