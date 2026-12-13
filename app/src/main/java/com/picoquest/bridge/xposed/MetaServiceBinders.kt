package com.picoquest.bridge.xposed

import android.os.Binder
import android.os.Bundle
import android.os.Handler
import android.os.HandlerThread
import android.os.IBinder
import android.os.Parcel
import android.util.Log
import java.util.Locale

/**
 * In-process Binder stubs speaking the exact AIDL wire protocols extracted from
 * Meta Quest 2 Horizon OS (build 52371960020200150):
 * - com.oculus.aidl.OVRServiceInterface (transactions 1..60)
 * - horizon.platform.service.aidl.IHzPlatformService (transactions 1..5, sync & async)
 * - Fallback binder for secondary Oculus/Meta services (Auth, OCMS, Guardian, etc.)
 */
object MetaServiceBinders {

    private const val TAG = "PicoQuestBridge"
    private const val OVR_SERVICE_DESCRIPTOR = "com.oculus.aidl.OVRServiceInterface"
    private const val HZ_PLATFORM_DESCRIPTOR = "horizon.platform.service.aidl.IHzPlatformService"
    private const val HZ_PLATFORM_CALLBACK_FALLBACK_DESCRIPTOR =
        "horizon.platform.service.aidl.IHzPlatformServiceCallback"

    private val asyncCallbackHandler: Handler by lazy {
        val thread = HandlerThread("pqb-metasvc-async").apply {
            isDaemon = true
            start()
        }
        Handler(thread.looper)
    }

    fun createBinderFor(
        gamePkg: String,
        targetPkg: String,
        serviceClass: String,
        cloudStorageDir: String
    ): IBinder {
        return when {
            serviceClass.endsWith("OVRService") || targetPkg == "com.oculus.horizon" && serviceClass.contains("OVR") ->
                SimulatedOVRServiceBinder(gamePkg, cloudStorageDir)
            targetPkg == "horizon.platform.service" || serviceClass.contains("HzPlatformService") ->
                SimulatedHzPlatformServiceBinder(gamePkg)
            else ->
                SimulatedGenericMetaBinder(gamePkg, targetPkg, serviceClass)
        }
    }

    /**
     * Implements com.oculus.aidl.OVRServiceInterface$Stub wire protocol (tx 1..60).
     */
    private class SimulatedOVRServiceBinder(
        private val gamePkg: String,
        private val cloudStorageDir: String
    ) : Binder() {

        init {
            attachInterface(null, OVR_SERVICE_DESCRIPTOR)
        }

        override fun getInterfaceDescriptor(): String = OVR_SERVICE_DESCRIPTOR

        private fun okBundle(block: Bundle.() -> Unit = {}): Bundle = Bundle().apply {
            putBoolean("is_ok", true)
            putInt("error_code", 0)
            block()
        }

        private fun writeBundleReply(reply: Parcel?, bundle: Bundle) {
            if (reply == null) return
            reply.writeNoException()
            reply.writeInt(1)
            bundle.writeToParcel(reply, 0)
        }

        private fun writeNullObjectReply(reply: Parcel?) {
            if (reply == null) return
            reply.writeNoException()
            reply.writeInt(0)
        }

        override fun onTransact(code: Int, data: Parcel, reply: Parcel?, flags: Int): Boolean {
            if (code == INTERFACE_TRANSACTION) {
                reply?.writeString(OVR_SERVICE_DESCRIPTOR)
                return true
            }
            if (code < FIRST_CALL_TRANSACTION || code > LAST_CALL_TRANSACTION) {
                return super.onTransact(code, data, reply, flags)
            }
            return try {
                data.enforceInterface(OVR_SERVICE_DESCRIPTOR)
                when (code) {
                    1 -> { // isAppEntitled()I -> RemoteConstants.EntitlementResult.ENTITLED (0)
                        Log.i(TAG, "[Xposed][MetaSvc] ($gamePkg) OVRService.isAppEntitled() -> 0 (ENTITLED)")
                        reply?.writeNoException()
                        reply?.writeInt(0)
                        true
                    }
                    2, 10 -> { // getIAPCheckoutFlowIntent, getInvitableUsersFlowIntent -> Intent
                        writeNullObjectReply(reply)
                        true
                    }
                    3, 4 -> { // loadPublicProfileForUser / savePublicProfileData -> Map
                        val map = hashMapOf(
                            "user_id" to MetaOsCatalog.VIRTUAL_USER_ID,
                            "user_name" to MetaOsCatalog.VIRTUAL_USER_NAME,
                            "alias" to MetaOsCatalog.VIRTUAL_USER_NAME,
                            "locale" to Locale.getDefault().toString()
                        )
                        reply?.writeNoException()
                        reply?.writeMap(map as Map<*, *>)
                        true
                    }
                    5 -> { // getAppScopedAccessToken(Bundle) -> Bundle
                        Log.i(TAG, "[Xposed][MetaSvc] ($gamePkg) OVRService.getAppScopedAccessToken()")
                        writeBundleReply(reply, okBundle {
                            putString("access_token", MetaOsCatalog.VIRTUAL_ACCESS_TOKEN)
                            putString("user_id", MetaOsCatalog.VIRTUAL_USER_ID)
                        })
                        true
                    }
                    6 -> { // getBaseURLEndpoint(Bundle) -> Bundle
                        writeBundleReply(reply, okBundle {
                            putString("base_url_endpoint", "https://graph.oculus.com")
                        })
                        true
                    }
                    7 -> { // getEntitlementCheckBundle(Bundle) -> Bundle
                        Log.i(TAG, "[Xposed][MetaSvc] ($gamePkg) OVRService.getEntitlementCheckBundle() -> ENTITLED")
                        writeBundleReply(reply, okBundle {
                            putBoolean("is_entitled", true)
                            putInt("entitlement_status", 0)
                            putInt("result", 0)
                            putString("user_id", MetaOsCatalog.VIRTUAL_USER_ID)
                            putString("user_name", MetaOsCatalog.VIRTUAL_USER_NAME)
                            putString("entitlement_hash", "pqb_entitled_$gamePkg")
                        })
                        true
                    }
                    9 -> { // getLatestAvailableAppInformation(Bundle) -> Bundle
                        writeBundleReply(reply, okBundle {
                            putBoolean("can_update", false)
                            putInt("latest_version_code", 1)
                            putString("latest_version_name", "1.0.0")
                        })
                        true
                    }
                    11 -> { // getInstalledVRApplications(Bundle) -> Bundle
                        writeBundleReply(reply, okBundle {
                            putStringArrayList("installed_packages", arrayListOf(gamePkg))
                        })
                        true
                    }
                    12, 24 -> { // setSystemVoipPassthrough / getSharedMicrophoneSocketFD -> ParcelFileDescriptor
                        writeNullObjectReply(reply)
                        true
                    }
                    15 -> { // getSystemVoipData(Bundle) -> Bundle
                        writeBundleReply(reply, okBundle {
                            putString("voip_status", "UNAVAILABLE")
                            putBoolean("is_muted", false)
                            putBoolean("is_passthrough", false)
                        })
                        true
                    }
                    16 -> { // getSystemVoipPassthrough(Bundle) -> Z
                        reply?.writeNoException()
                        reply?.writeInt(0)
                        true
                    }
                    17 -> { // getSystemVoipStatus(Bundle) -> String
                        reply?.writeNoException()
                        reply?.writeString("UNAVAILABLE")
                        true
                    }
                    18 -> { // getSystemVoipMicrophoneMuted(Bundle) -> String
                        reply?.writeNoException()
                        reply?.writeString("UNKNOWN")
                        true
                    }
                    26, 27 -> { // sharedMicrophoneDisable/EnableNoiseSuppressor -> void
                        reply?.writeNoException()
                        true
                    }
                    37 -> { // assetFileList() -> Bundle
                        writeBundleReply(reply, okBundle {
                            putParcelableArrayList("asset_files", arrayListOf())
                        })
                        true
                    }
                    38, 39 -> { // languagePackGetCurrent / SetCurrent -> Bundle
                        writeBundleReply(reply, okBundle {
                            putString("language_pack", Locale.getDefault().toString())
                        })
                        true
                    }
                    40 -> { // getCloudStorage2UserDirectoryPath(Bundle) -> Bundle
                        writeBundleReply(reply, okBundle {
                            putString("cloud_storage_user_directory_path", cloudStorageDir)
                            putString("path", cloudStorageDir)
                        })
                        true
                    }
                    44, 45 -> { // getViewerPurchases / getViewerPurchasesDurableCacheJSON -> Bundle
                        writeBundleReply(reply, okBundle {
                            putString("durable_cache_json", "[]")
                            putString("purchases_json", "[]")
                        })
                        true
                    }
                    49 -> { // getDeviceScopedAccessToken(Bundle) -> Bundle
                        writeBundleReply(reply, okBundle {
                            putString("access_token", MetaOsCatalog.VIRTUAL_DEVICE_TOKEN)
                            putString("device_scoped_access_token", MetaOsCatalog.VIRTUAL_DEVICE_TOKEN)
                        })
                        true
                    }
                    50 -> { // getMicrophoneAvailability(Bundle) -> Bundle
                        writeBundleReply(reply, okBundle {
                            putString("microphone_availability_state", "AVAILABLE")
                            putString("microphone_availability_state_json", "{\"state\":\"AVAILABLE\"}")
                        })
                        true
                    }
                    55 -> { // getPlatformIntegrityAttestationToken(Bundle) -> Bundle
                        writeBundleReply(reply, okBundle {
                            putString("attestation_token", MetaOsCatalog.VIRTUAL_ATTESTATION_TOKEN)
                        })
                        true
                    }
                    else -> {
                        Log.d(TAG, "[Xposed][MetaSvc] ($gamePkg) OVRService unhandled tx=$code")
                        super.onTransact(code, data, reply, flags)
                    }
                }
            } catch (t: Throwable) {
                Log.w(TAG, "[Xposed][MetaSvc] ($gamePkg) OVRService tx=$code error: ${t.message}")
                if (code in KNOWN_BUNDLE_TXS && reply != null && reply.dataPosition() == 0) {
                    writeBundleReply(reply, okBundle())
                    true
                } else {
                    false
                }
            }
        }

        private companion object {
            val KNOWN_BUNDLE_TXS = setOf(5, 6, 7, 9, 11, 15, 37, 38, 39, 40, 44, 45, 49, 50, 55)
        }
    }

    /**
     * Implements horizon.platform.service.aidl.IHzPlatformService$Stub wire protocol (tx 1..5)
     * with Stable AIDL size-prefixed Status and Response Parcelables.
     */
    private class SimulatedHzPlatformServiceBinder(
        private val gamePkg: String
    ) : Binder() {

        init {
            attachInterface(null, HZ_PLATFORM_DESCRIPTOR)
        }

        override fun getInterfaceDescriptor(): String = HZ_PLATFORM_DESCRIPTOR

        private fun writeStatusParcelable(parcel: Parcel, code: Int, message: String) {
            val start = parcel.dataPosition()
            parcel.writeInt(0)
            parcel.writeInt(code)
            parcel.writeString(message)
            val end = parcel.dataPosition()
            parcel.setDataPosition(start)
            parcel.writeInt(end - start)
            parcel.setDataPosition(end)
        }

        private fun writeResponseParcelable(parcel: Parcel, id: Long, jsonPayload: String) {
            val start = parcel.dataPosition()
            parcel.writeInt(0)
            parcel.writeLong(id)
            parcel.writeInt(1) // non-null Status
            writeStatusParcelable(parcel, 0, "")
            parcel.writeString(jsonPayload)
            val end = parcel.dataPosition()
            parcel.setDataPosition(start)
            parcel.writeInt(end - start)
            parcel.setDataPosition(end)
        }

        private fun readRequestHeader(data: Parcel): Triple<Long, String, String> {
            return try {
                val present = data.readInt()
                if (present == 0) return Triple(0L, "", "")
                val start = data.dataPosition()
                val size = data.readInt()
                val end = if (size >= 4) start + size else data.dataSize()
                // Request fields in Horizon OS: id (long), version (int), domain (String), name (String), data (String), correlationId (String)
                val id = if (data.dataPosition() < end) data.readLong() else 0L
                if (data.dataPosition() < end) data.readInt() // version
                val domain = if (data.dataPosition() < end) data.readString().orEmpty() else ""
                val name = if (data.dataPosition() < end) data.readString().orEmpty() else ""
                data.setDataPosition(end.coerceAtMost(data.dataSize()))
                Triple(id, domain, name)
            } catch (_: Throwable) {
                Triple(0L, "", "")
            }
        }

        private fun buildPayloadFor(domain: String, name: String): String {
            val key = "${domain.lowercase(Locale.US)}/${name.lowercase(Locale.US)}"
            return when {
                key.contains("entitlement") ->
                    "{\"is_entitled\":true,\"entitlement_status\":\"ENTITLED\"}"
                key.contains("user") || key.contains("profile") ->
                    "{\"id\":\"${MetaOsCatalog.VIRTUAL_USER_ID}\",\"alias\":\"${MetaOsCatalog.VIRTUAL_USER_NAME}\",\"display_name\":\"${MetaOsCatalog.VIRTUAL_USER_NAME}\"}"
                key.contains("iap") || key.contains("purchase") ->
                    "{\"purchases\":[],\"products\":[]}"
                key.contains("integrity") || key.contains("attest") ->
                    "{\"token\":\"${MetaOsCatalog.VIRTUAL_ATTESTATION_TOKEN}\"}"
                key.contains("application") ->
                    "{\"package_name\":\"$gamePkg\",\"version_code\":1}"
                else -> "{}"
            }
        }

        private fun dispatchAsyncCallback(callback: IBinder, id: Long, payload: String) {
            val descriptor = runCatching { callback.interfaceDescriptor }
                .getOrNull()
                ?.takeIf { it.isNotBlank() }
                ?: HZ_PLATFORM_CALLBACK_FALLBACK_DESCRIPTOR

            val cbData = Parcel.obtain()
            val cbReply = Parcel.obtain()
            try {
                cbData.writeInterfaceToken(descriptor)
                cbData.writeInt(1) // non-null Response
                writeResponseParcelable(cbData, id, payload)
                val delivered = callback.transact(FIRST_CALL_TRANSACTION, cbData, cbReply, FLAG_ONEWAY)
                if (!delivered) {
                    cbData.setDataPosition(0)
                    callback.transact(FIRST_CALL_TRANSACTION, cbData, cbReply, 0)
                }
            } catch (t: Throwable) {
                Log.w(TAG, "[Xposed][MetaSvc] ($gamePkg) HzPlatformService async callback err: ${t.message}")
            } finally {
                cbReply.recycle()
                cbData.recycle()
            }
        }

        override fun onTransact(code: Int, data: Parcel, reply: Parcel?, flags: Int): Boolean {
            if (code == INTERFACE_TRANSACTION) {
                reply?.writeString(HZ_PLATFORM_DESCRIPTOR)
                return true
            }
            if (code < FIRST_CALL_TRANSACTION || code > LAST_CALL_TRANSACTION) {
                return super.onTransact(code, data, reply, flags)
            }
            return try {
                data.enforceInterface(HZ_PLATFORM_DESCRIPTOR)
                when (code) {
                    1 -> { // setupAppSession(String, IBinder) -> Response
                        val appId = data.readString().orEmpty()
                        Log.i(TAG, "[Xposed][MetaSvc] ($gamePkg) HzPlatformService.setupAppSession(appId=$appId)")
                        reply?.writeNoException()
                        reply?.writeInt(1)
                        if (reply != null) {
                            writeResponseParcelable(reply, 1L, "{\"session_id\":\"pqb_session_1\",\"is_ok\":true}")
                        }
                        true
                    }
                    2, 3 -> { // makeRequest / makeSession -> Response
                        data.readStrongBinder()
                        val (id, domain, name) = readRequestHeader(data)
                        Log.i(TAG, "[Xposed][MetaSvc] ($gamePkg) HzPlatformService.makeRequest($domain/$name)")
                        reply?.writeNoException()
                        reply?.writeInt(1)
                        if (reply != null) {
                            writeResponseParcelable(reply, id, buildPayloadFor(domain, name))
                        }
                        true
                    }
                    4 -> { // tearDownAppSession(IBinder) -> Status
                        reply?.writeNoException()
                        reply?.writeInt(1)
                        if (reply != null) {
                            writeStatusParcelable(reply, 0, "")
                        }
                        true
                    }
                    5 -> { // makeRequestAsync(IBinder, Request, IBinder) -> void
                        data.readStrongBinder() // sessionToken
                        val (id, domain, name) = readRequestHeader(data)
                        val callback = if (data.dataAvail() > 0) data.readStrongBinder() else null
                        Log.i(TAG, "[Xposed][MetaSvc] ($gamePkg) HzPlatformService.makeRequestAsync($domain/$name, id=$id)")
                        reply?.writeNoException()
                        if (callback != null) {
                            val payload = buildPayloadFor(domain, name)
                            asyncCallbackHandler.post {
                                dispatchAsyncCallback(callback, id, payload)
                            }
                        }
                        true
                    }
                    else -> super.onTransact(code, data, reply, flags)
                }
            } catch (t: Throwable) {
                Log.w(TAG, "[Xposed][MetaSvc] ($gamePkg) HzPlatformService tx=$code fallback: ${t.message}")
                if (reply != null && reply.dataPosition() == 0) {
                    reply.writeNoException()
                    reply.writeInt(0)
                }
                true
            }
        }
    }

    /**
     * Clean fallback binder for secondary Quest 2 OS services (AuthService, OCMS,
     * UserServer2, Guardian, VrShell, BodyApiService, DeviceAuthServer, etc.).
     */
    private class SimulatedGenericMetaBinder(
        private val gamePkg: String,
        private val targetPkg: String,
        private val serviceClass: String
    ) : Binder() {

        override fun getInterfaceDescriptor(): String = serviceClass

        override fun onTransact(code: Int, data: Parcel, reply: Parcel?, flags: Int): Boolean {
            if (code == INTERFACE_TRANSACTION) {
                reply?.writeString(serviceClass)
                return true
            }
            if (code < FIRST_CALL_TRANSACTION || code > LAST_CALL_TRANSACTION) {
                return super.onTransact(code, data, reply, flags)
            }
            Log.i(TAG, "[Xposed][MetaSvc] ($gamePkg) GenericBinder $targetPkg/$serviceClass tx=$code")
            reply?.writeNoException()
            return true
        }
    }
}
