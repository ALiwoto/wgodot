// wgodot-changes::file
package org.godotengine.godot.io

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.util.Log

internal object PersistedDocumentAccess {
	fun retain(context: Context, result: Intent?, selected: List<String>) {
		if (result == null || result.flags and Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION == 0) {
			return
		}
		val access = result.flags and (Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION)
		if (access == 0) {
			return
		}
		for (path in selected) {
			try {
				context.contentResolver.takePersistableUriPermission(Uri.parse(path), access)
			} catch (error: SecurityException) {
				// A provider can revoke or decline persistence while allowing this session.
				Log.w("godot", "Document access could not be retained across app restarts.", error)
			}
		}
	}
}
