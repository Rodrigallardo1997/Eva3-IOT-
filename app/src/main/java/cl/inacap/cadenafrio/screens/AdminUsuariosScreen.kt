package cl.inacap.cadenafrio.screens

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.filled.LockOpen
import androidx.compose.material.icons.filled.PersonAdd
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import cl.inacap.cadenafrio.data.FirebaseRepository
import cl.inacap.cadenafrio.model.RolUsuario

// Panel de administracion de usuarios (solo accesible para rol ADMIN)
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun AdminUsuariosScreen(
    repo: FirebaseRepository,
    onVolver: () -> Unit
) {
    var cuentas by remember { mutableStateOf(repo.listarCuentas()) }
    var nuevoEmail by remember { mutableStateOf("") }
    var nuevaPass by remember { mutableStateOf("") }
    var confirmarPass by remember { mutableStateOf("") }
    var rolSeleccionado by remember { mutableStateOf(RolUsuario.OPERADOR) }
    var mensaje by remember { mutableStateOf<String?>(null) }
    var esError by remember { mutableStateOf(false) }

    Scaffold(
        topBar = {
            TopAppBar(
                title = { Text("Gestion de Usuarios (ADMIN)") },
                navigationIcon = {
                    IconButton(onClick = onVolver) {
                        Icon(Icons.AutoMirrored.Filled.ArrowBack, contentDescription = "Volver")
                    }
                }
            )
        }
    ) { padding ->
        LazyColumn(
            modifier = Modifier
                .fillMaxSize()
                .padding(padding)
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            item {
                Card(modifier = Modifier.fillMaxWidth()) {
                    Column(
                        modifier = Modifier.padding(16.dp),
                        verticalArrangement = Arrangement.spacedBy(10.dp)
                    ) {
                        Row(
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(8.dp)
                        ) {
                            Icon(Icons.Default.PersonAdd, contentDescription = null, tint = MaterialTheme.colorScheme.primary)
                            Text("Crear Nuevo Usuario", style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.Bold)
                        }

                        OutlinedTextField(
                            value = nuevoEmail,
                            onValueChange = { nuevoEmail = it; mensaje = null },
                            label = { Text("Correo institucional") },
                            placeholder = { Text("ej. nuevo@inacapmail.cl") },
                            singleLine = true,
                            modifier = Modifier.fillMaxWidth()
                        )
                        OutlinedTextField(
                            value = nuevaPass,
                            onValueChange = { nuevaPass = it; mensaje = null },
                            label = { Text("Contrasena (8+ chars, Mayus, Num)") },
                            visualTransformation = PasswordVisualTransformation(),
                            singleLine = true,
                            modifier = Modifier.fillMaxWidth()
                        )
                        OutlinedTextField(
                            value = confirmarPass,
                            onValueChange = { confirmarPass = it; mensaje = null },
                            label = { Text("Confirmar contrasena") },
                            visualTransformation = PasswordVisualTransformation(),
                            singleLine = true,
                            modifier = Modifier.fillMaxWidth()
                        )

                        Text("Asignar Rol:", style = MaterialTheme.typography.labelMedium, fontWeight = FontWeight.SemiBold)
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.spacedBy(6.dp)
                        ) {
                            RolUsuario.entries.forEach { rol ->
                                FilterChip(
                                    selected = rolSeleccionado == rol,
                                    onClick = { rolSeleccionado = rol },
                                    label = {
                                        Text(
                                            text = if (rol == RolUsuario.TECNICO_IOT) "TECNICO" else rol.etiqueta,
                                            style = MaterialTheme.typography.labelSmall
                                        )
                                    }
                                )
                            }
                        }

                        Button(
                            onClick = {
                                repo.crearUsuarioPorAdmin(
                                    email = nuevoEmail,
                                    password = nuevaPass,
                                    confirmarPassword = confirmarPass,
                                    rol = rolSeleccionado,
                                    onExito = { msg ->
                                        esError = false
                                        mensaje = msg
                                        nuevoEmail = ""
                                        nuevaPass = ""
                                        confirmarPass = ""
                                        cuentas = repo.listarCuentas()
                                    },
                                    onError = { err ->
                                        esError = true
                                        mensaje = err
                                    }
                                )
                            },
                            modifier = Modifier.fillMaxWidth()
                        ) {
                            Text("Crear Cuenta")
                        }

                        if (mensaje != null) {
                            Text(
                                text = mensaje!!,
                                color = if (esError) MaterialTheme.colorScheme.error else Color(0xFF1B7F3A),
                                style = MaterialTheme.typography.bodySmall,
                                fontWeight = FontWeight.Medium
                            )
                        }
                    }
                }
            }

            item {
                Text(
                    text = "Cuentas Registradas (${cuentas.size})",
                    style = MaterialTheme.typography.titleMedium,
                    fontWeight = FontWeight.SemiBold
                )
            }

            items(cuentas, key = { it.email }) { cta ->
                Card(
                    colors = CardDefaults.cardColors(
                        containerColor = if (cta.bloqueada) Color(0xFFFFEBEE) else MaterialTheme.colorScheme.surfaceVariant
                    ),
                    modifier = Modifier.fillMaxWidth()
                ) {
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(14.dp),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Column(modifier = Modifier.weight(1f)) {
                            Text(cta.email, fontWeight = FontWeight.Bold)
                            Text(
                                text = "Rol: ${cta.rol.etiqueta} | Estado: ${if (cta.bloqueada) "BLOQUEADA" else "ACTIVA"}",
                                style = MaterialTheme.typography.bodySmall,
                                color = if (cta.bloqueada) Color(0xFFA8123B) else Color(0xFF1B7F3A)
                            )
                        }
                        if (cta.bloqueada) {
                            Button(
                                onClick = {
                                    repo.desbloquearUsuarioPorAdmin(cta.email) { ok, msg ->
                                        esError = !ok
                                        mensaje = msg
                                        cuentas = repo.listarCuentas()
                                    }
                                },
                                colors = ButtonDefaults.buttonColors(containerColor = Color(0xFF1B7F3A))
                            ) {
                                Icon(Icons.Default.LockOpen, contentDescription = null, modifier = Modifier.size(16.dp))
                                Spacer(Modifier.width(4.dp))
                                Text("Desbloquear")
                            }
                        }
                    }
                }
            }
        }
    }
}
