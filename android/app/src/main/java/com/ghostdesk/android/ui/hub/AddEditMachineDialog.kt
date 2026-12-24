package com.ghostdesk.android.ui.hub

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
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.dialogHairline

@Composable
fun AddEditMachineDialog(
    initial: SavedMachine?,
    onDismiss: () -> Unit,
    onSave: (url: String, name: String, token: String) -> Unit
) {
    var url by remember(initial) { mutableStateOf(initial?.baseUrl ?: "") }
    var name by remember(initial) { mutableStateOf(initial?.name ?: "") }
    var token by remember(initial) { mutableStateOf(initial?.token ?: "") }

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
                    onValueChange = { url = it },
                    modifier = Modifier.fillMaxWidth(),
                    label = { Text("Host URL or IP:port") },
                    placeholder = { Text("http://192.168.1.50:7444") },
                    textStyle = CodeTextStyle.copy(color = MaterialTheme.colorScheme.onSurface),
                    singleLine = true,
                    shape = MaterialTheme.shapes.medium,
                    keyboardOptions = KeyboardOptions(
                        keyboardType = KeyboardType.Uri,
                        capitalization = KeyboardCapitalization.None
                    )
                )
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
                    placeholder = { Text("From QR code or Direct panel") },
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
