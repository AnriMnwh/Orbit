package com.anari.orbit

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class OtaUpdaterTest {

    @Test
    fun `accepts orbit local and private rfc1918 ipv4 hosts with optional valid ports`() {
        assertTrue(OtaUpdater.isLocalHost("orbit.local"))
        assertTrue(OtaUpdater.isLocalHost("ORBIT.LOCAL:80"))
        assertTrue(OtaUpdater.isLocalHost("orbit.local."))
        assertTrue(OtaUpdater.isLocalHost("http://orbit.local/"))
        assertTrue(OtaUpdater.isLocalHost("orbit"))
        assertTrue(OtaUpdater.isLocalHost("192.168.4.1"))
        assertTrue(OtaUpdater.isLocalHost("http://192.168.1.42:8080/"))
        assertTrue(OtaUpdater.isLocalHost("10.0.0.1"))
        assertTrue(OtaUpdater.isLocalHost("172.16.0.1"))
        assertTrue(OtaUpdater.isLocalHost("172.31.255.254:65535"))
        assertTrue(OtaUpdater.isLocalHost("169.254.1.2"))
    }

    @Test
    fun `rejects public hosts, lookalikes, userinfo, paths, and invalid ports`() {
        assertFalse(OtaUpdater.isLocalHost(""))
        assertFalse(OtaUpdater.isLocalHost("8.8.8.8"))
        assertFalse(OtaUpdater.isLocalHost("172.15.0.1"))
        assertFalse(OtaUpdater.isLocalHost("172.32.0.1"))
        assertFalse(OtaUpdater.isLocalHost("192.169.1.1"))
        assertFalse(OtaUpdater.isLocalHost("192.168.evil.com"))
        assertFalse(OtaUpdater.isLocalHost("10.0.0.1@evil.com"))
        assertFalse(OtaUpdater.isLocalHost("orbit.local/api/update"))
        assertFalse(OtaUpdater.isLocalHost("192.168.01.1"))
        assertFalse(OtaUpdater.isLocalHost("192.168.1.256"))
        assertFalse(OtaUpdater.isLocalHost("orbit.local:0"))
        assertFalse(OtaUpdater.isLocalHost("orbit.local:65536"))
        assertFalse(OtaUpdater.isLocalHost("127.0.0.1"))
    }
}
