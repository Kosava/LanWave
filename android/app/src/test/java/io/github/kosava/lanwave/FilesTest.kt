package io.github.kosava.lanwave

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class FilesTest {
    private fun bytes(vararg v: Int) = ByteArray(v.size) { v[it].toByte() }

    @Test fun namesCannotEscapeTheFolder() {
        assertEquals("passwd", safeFileName("../../etc/passwd"))
        assertEquals("x.txt", safeFileName("C:\\Windows\\x.txt"))
        assertEquals("fajl", safeFileName(".."))
        assertEquals("fajl", safeFileName("a/"))
        assertEquals("skriveno", safeFileName(".skriveno"))
        assertEquals("a_b_.txt", safeFileName("a:b\u0001.txt"))
        assertEquals(150, safeFileName("a".repeat(500)).length)
        assertEquals("Šljiva žuta.pdf", safeFileName("Šljiva žuta.pdf"))
    }

    @Test fun contentDecidesTheType() {
        assertEquals("png", imageType(bytes(0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A)))
        assertEquals("jpg", imageType(bytes(0xFF, 0xD8, 0xFF, 0xE0)))
        assertEquals("webp", imageType("RIFF1234WEBP".toByteArray()))
        assertNull(imageType("<svg xmlns".toByteArray()))
        assertNull(imageType(ByteArray(0)))
        assertTrue(isWave("RIFF1234WAVE".toByteArray()))
        assertFalse(isWave("RIFF1234WEBP".toByteArray()))
        assertFalse(isWave("RIFF".toByteArray()))
    }
}
