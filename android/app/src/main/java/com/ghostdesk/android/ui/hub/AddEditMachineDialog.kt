package com.ghostdesk.android.ui.hub

import android.content.ClipboardManager
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.ParsedHostUrl
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.data.UrlParser
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.dialogHairline

/** A pasted text is a link only if it is one word with a dot, colon or slash: the parser takes any word as a host. */
private fun pastedLink(text: String): ParsedHostUrl? {
    val word = text.trim()
    if (word.any { it.isWhitespace() } || word.none { it in ".:/" }) return null
    return UrlParser.parse(word)
}

@Composable
fun AddEditMachineDialog(
    initial: SavedMachine?,
    onDismiss: () -> Unit,
    onSave: (url: String, name: String, token: String) -> Unit
) {
    var url by remember(initial) { mutableStateOf(initial?.baseUrl ?: "") }
    var name by remember(initial) { mutableStateOf(initial?.name ?: "") }
    var token by remember(initial) { mutableStateOf(initial?.token ?: "") }
    var badLink by remember(initial) { mutableStateOf(false) }
    val context = LocalContext.current

    // The clipboard is read only on this tap. A token never stays beside another link's address.
    fun pasteLink() {
        val item = context.getSystemService(ClipboardManager::class.java)?.primaryClip?.getItemAt(0)
        val link = pastedLink((item?.text ?: item?.uri?.toString())?.toString().orEmpty())
        badLink = link == null
        if (link != null) {
            url = link.baseUrl
            token = link.token
        }
    }

    AlertDialog(
        modifier = Modifier.dialogHairline(),
        containerColor = MaterialTheme.colorScheme.surfaceContainer,
        tonalElevation = 0.dp,
        shape = MaterialTheme.shapes.extraLarge,
        onDismissRequest = onDismiss,
        title = {
            Text(
                text = if (initial == null) "Add computer" else "Edit computer",
                style = MaterialTheme.typography.titleLarge
            )
        },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                OutlinedTextField(
                    value = url,
                    onValueChange = {
                        url = it
                        badLink = false
                    },
                    modifier = Modifier.fillMaxWidth(),
                    label = { Text("Host URL or IP:port") },
                    placeholder = { Text("http://192.168.1.50:7444") },
                    isError = badLink,
                    supportingText = if (badLink) {
                        { Text("This is not a GhostDesk link.") }
                    } else null,
                    textStyle = CodeTextStyle.copy(color = MaterialTheme.colorScheme.onSurface),
                    singleLine = true,
                    shape = MaterialTheme.shapes.medium,
                    keyboardOptions = KeyboardOptions(
                        keyboardType = KeyboardType.Uri,
                        capitalization = KeyboardCapitalization.None
                    )
                )
                TextButton(onClick = ::pasteLink, shape = MaterialTheme.shapes.small) {
                    Text("Paste link")
                }
                OutlinedTextField(
                    value = name,
                    onValueChange = { name = it },
                    modifier = Modifier.fillMaxWidth(),
                    label = { Text("Display name (optional)") },
                    placeholder = { Text("Workstation") },
                    singleLine = true,
                    shape = MaterialTheme.shapes.medium,
                    keyboardOptions = KeyboardOptions(capitalization = KeyboardCapitalization.Words)
                )
                OutlinedTextField(
                    value = token,
                    onValueChange = { token = it },
                    modifier = Modifier.fillMaxWidth(),
                    label = { Text("Access token (optional)") },
                    placeholder = { Text("From the link or Direct panel") },
                    textStyle = CodeTextStyle.copy(color = MaterialTheme.colorScheme.onSurface),
                    singleLine = true,
                    shape = MaterialTheme.shapes.medium,
                    keyboardOptions = KeyboardOptions(
                        keyboardType = KeyboardType.Ascii,
                        capitalization = KeyboardCapitalization.None
                    )
                )
            }
        },
        confirmButton = {
            Button(
                onClick = { onSave(url, name, token) },
                enabled = url.isNotBlank(),
                shape = MaterialTheme.shapes.small
            ) {
                Text(if (initial == null) "Save & connect" else "Save")
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss, shape = MaterialTheme.shapes.small) {
                Text("Cancel")
            }
        }
    )
}
