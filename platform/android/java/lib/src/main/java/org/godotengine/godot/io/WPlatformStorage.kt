// wgodot-changes::file
package org.godotengine.godot.io

import android.content.ContentValues
import android.content.Context
import android.net.Uri
import android.os.Environment
import android.provider.MediaStore
import android.provider.OpenableColumns
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import androidx.annotation.Keep
import java.security.KeyStore
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

@Keep
internal object WPlatformStorage {
	@Synchronized
	private fun key(name: String): SecretKey {
		val alias = "wgodot-$name"
		val store = KeyStore.getInstance("AndroidKeyStore").apply { load(null) }
		val existing = store.getKey(alias, null) as? SecretKey
		if (existing != null) {
			return existing
		}
		return KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore").apply {
			init(KeyGenParameterSpec.Builder(alias, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
				.setBlockModes(KeyProperties.BLOCK_MODE_GCM)
				.setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
				.build())
		}.generateKey()
	}

	@JvmStatic
	fun protect(context: Context, name: String, data: ByteArray): ByteArray {
		val cipher = Cipher.getInstance("AES/GCM/NoPadding")
		cipher.init(Cipher.ENCRYPT_MODE, key(name))
		return cipher.iv + cipher.doFinal(data)
	}

	@JvmStatic
	fun unprotect(context: Context, name: String, data: ByteArray): ByteArray {
		require(data.size >= 28) { "Saved settings are incomplete." }
		val cipher = Cipher.getInstance("AES/GCM/NoPadding")
		cipher.init(Cipher.DECRYPT_MODE, key(name), GCMParameterSpec(128, data.copyOfRange(0, 12)))
		return cipher.doFinal(data.copyOfRange(12, data.size))
	}

	@JvmStatic
	fun savePicture(context: Context, filename: String, data: ByteArray): String {
		val resolver = context.contentResolver
		val collection = MediaStore.Images.Media.getContentUri(MediaStore.VOLUME_EXTERNAL_PRIMARY)
		val values = ContentValues().apply {
			put(MediaStore.MediaColumns.DISPLAY_NAME, filename)
			put(MediaStore.MediaColumns.MIME_TYPE, if (filename.endsWith(".png")) "image/png" else "image/jpeg")
			put(MediaStore.MediaColumns.RELATIVE_PATH, "${Environment.DIRECTORY_PICTURES}/VRLibrary")
			put(MediaStore.MediaColumns.IS_PENDING, 1)
		}
		val uri = checkNotNull(resolver.insert(collection, values)) { "Cannot create a picture in Local Storage." }
		try {
			checkNotNull(resolver.openOutputStream(uri, "wt")) { "Cannot open the picture destination." }.use { it.write(data) }
			resolver.update(uri, ContentValues().apply { put(MediaStore.MediaColumns.IS_PENDING, 0) }, null, null)
			return uri.toString()
		} catch (error: Exception) {
			try {
				resolver.delete(uri, null, null)
			} catch (_: Exception) {
				// Preserve the original error.
			}
			throw error
		}
	}

	@JvmStatic
	fun documentName(context: Context, path: String): String {
		context.contentResolver.query(Uri.parse(path), arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { cursor ->
			if (cursor.moveToFirst()) {
				return cursor.getString(0).orEmpty()
			}
		}
		return ""
	}
}
