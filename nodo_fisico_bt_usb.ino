/*
 * NODO FISICO CADENA DE FRIO - UNIDAD 3 (ARDUINO UNO R3 + LM35 + BLUETOOTH HC-05 + USB)
 * Asignatura: Aplicaciones Moviles para IoT (TI3042)
 *
 * Conexiones fisicas:
 *   - LM35:          Izquierda -> 5V, Centro -> A0, Derecha -> GND (mirando cara plana)
 *   - Pulsador:      D2 (con resistencia pull-down 10 kOhm a GND, otro lado a 5V)
 *   - Buzzer activo: D4 (+) y GND (-)
 *   - LED Verde:     D5 (con resistencia 220 Ohm)
 *   - LED Rojo:      D6 (con resistencia 220 Ohm)
 *   - LCD 16x2 I2C:  SDA -> A4, SCL -> A5, VCC -> 5V, GND -> GND (0x27 fisico)
 *   - Bluetooth HC-05:
 *       VCC -> 5V, GND -> GND
 *       TXD -> D10 (RX del Arduino)
 *       RXD -> D11 (TX del Arduino pasando por divisor 1k/2k a 3.3V)
 *
 * Protocolo seguro Unidad 3 (compatible con BluetoothSppManager.kt y puente USB):
 *   - Salida con checksum XOR hex: "T:24.8,P:0*3A\n"
 *   - Comandos entrantes:
 *       CMD:SILENCIO -> Silencia el buzzer durante una alerta
 *       CMD:AUTO     -> Restaura el modo normal de alarma
 *       CMD:TEST     -> Prueba de actuadores (2 segundos)
 *       CMD:SYNC     -> Envia lecturas guardadas en el buffer offline del Arduino
 *       CMD:ECO      -> Alterna modo ahorro de energia (intervalo 6s + backlight inteligente)
 */

#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <SoftwareSerial.h>

// Si el LCD fisico no muestra texto, cambia 0x27 por 0x3F
#define LCD_DIRECCION 0x27

LiquidCrystal_I2C lcd(LCD_DIRECCION, 16, 2);

// Pines Bluetooth HC-05
const uint8_t PIN_BT_RX = 10;  // Conectar a TXD del HC-05
const uint8_t PIN_BT_TX = 11;  // Conectar a RXD del HC-05 (con divisor 1k/2k)
SoftwareSerial btSerial(PIN_BT_RX, PIN_BT_TX);

// Pines de sensores y actuadores
const uint8_t PIN_LM35       = A0;
const uint8_t PIN_PUERTA     = 2;
const uint8_t PIN_BUZZER     = 4;
const uint8_t PIN_LED_VERDE  = 5;
const uint8_t PIN_LED_ROJO   = 6;
const uint8_t PIN_VENTILADOR = 7;  // Control de Rele 5V (o transistor) para ventilador 12V

// Placa negra KY-019 activa con HIGH (0). Cambia a 1 si tu rele activa con LOW
#define RELE_ACTIVO_BAJO 0

// Rango cadena de frio: 2.0 C a 8.0 C
const float T_MIN_SEGURA      = 2.0;
const float T_MAX_SEGURA      = 8.0;
const float T_MIN_FISICA      = 0.0;
const float T_MAX_FISICA      = 150.0;

// Parametros LM35 (10 mV/C)
const uint8_t MUESTRAS_ADC      = 10;
const float   VREF              = 5.0;
const float   V_MIN_VALIDO      = 0.005;
const float   V_MAX_VALIDO      = 1.50;
const float   T_SENTINELA_FALLA = 999.0;

// Tiempos de operacion y ahorro energetico
const unsigned long INTERVALO_NORMAL_MS = 2000UL;
const unsigned long INTERVALO_ECO_MS    = 6000UL;
const unsigned long ANTIRREBOTE_MS      = 50UL;
const unsigned long REFRESCO_LCD_MS     = 500UL;
const unsigned long DURACION_TEST_MS    = 2000UL;
const unsigned long INTERVALO_BUFFER_MS = 10000UL;
const uint8_t MAX_TRAMA = 32;

// Buffer circular temporal en RAM para contingencia (ultimas 12 lecturas)
const uint8_t CAPACIDAD_BUFFER = 12;
struct RegistroOffline {
  float temp;
  uint8_t puerta;
};
RegistroOffline bufferOffline[CAPACIDAD_BUFFER];
uint8_t bufCabeza = 0;
uint8_t bufCantidad = 0;

enum Estado : uint8_t {
  ESTADO_NORMAL,
  ESTADO_PUERTA,
  ESTADO_CONGELAMIENTO,
  ESTADO_SOBRETEMP,
  ESTADO_FALLA_SENSOR,
  ESTADO_TEST
};

struct BufferCanal {
  char datos[MAX_TRAMA + 1];
  uint8_t idx = 0;
  bool desbordado = false;
};

BufferCanal bufUsb;
BufferCanal bufBt;

unsigned long tUltimoEnvio   = 0;
unsigned long tUltimoCambio  = 0;
unsigned long tUltimoLcd     = 0;
unsigned long tFinTest       = 0;
unsigned long tUltimoGuardado = 0;

bool   lecturaPrevia     = false;
bool   puertaEstable     = false;
bool   buzzerSilenciado  = false;
bool   modoEco           = false;
bool   backlightActivo   = true;
float  temperaturaActual = 5.0;
int8_t estadoMostrado    = -1;

// Calcula checksum XOR de 8 bits en 2 digitos hexadecimales
String calcularChecksumHex(const String &cuerpo) {
  uint8_t xorVal = 0;
  for (unsigned int i = 0; i < cuerpo.length(); i++) {
    xorVal ^= (uint8_t)cuerpo.charAt(i);
  }
  String hex = String(xorVal, HEX);
  hex.toUpperCase();
  if (hex.length() < 2) hex = "0" + hex;
  return hex;
}

// Guarda lectura en buffer circular local del microcontrolador
void guardarEnBufferLocal(float temp, bool puerta) {
  bufferOffline[bufCabeza].temp = temp;
  bufferOffline[bufCabeza].puerta = puerta ? 1 : 0;
  bufCabeza = (bufCabeza + 1) % CAPACIDAD_BUFFER;
  if (bufCantidad < CAPACIDAD_BUFFER) {
    bufCantidad++;
  }
}

// Lee el sensor LM35 (10 mV/C) promediando 10 muestras
float leerTemperaturaC() {
  unsigned long suma = 0;
  for (uint8_t i = 0; i < MUESTRAS_ADC; i++) {
    suma += analogRead(PIN_LM35);
  }
  float voltaje = (suma / (float)MUESTRAS_ADC) * VREF / 1023.0;
  if (voltaje < V_MIN_VALIDO || voltaje > V_MAX_VALIDO) {
    return T_SENTINELA_FALLA;
  }
  return voltaje * 100.0;
}

Estado evaluarEstado(float temp, bool puerta) {
  unsigned long ahora = millis();
  if (tFinTest > ahora)                           return ESTADO_TEST;
  if (temp < T_MIN_FISICA || temp > T_MAX_FISICA) return ESTADO_FALLA_SENSOR;
  if (temp >= T_MAX_SEGURA)                       return ESTADO_SOBRETEMP;
  if (temp < T_MIN_SEGURA)                        return ESTADO_CONGELAMIENTO;
  if (puerta)                                     return ESTADO_PUERTA;
  return ESTADO_NORMAL;
}

String rellenar16(String s) {
  while (s.length() < 16) s += ' ';
  return s.substring(0, 16);
}

void aplicarSalidas(Estado e, float temp, bool puerta) {
  bool verde = false;
  bool rojo = false;
  bool buzzer = false;
  bool ventilador = false;
  String linea1;

  switch (e) {
    case ESTADO_NORMAL:
      verde = true;
      buzzerSilenciado = false;
      linea1 = modoEco ? "NORMAL [ECO]" : "Estado: NORMAL";
      break;
    case ESTADO_PUERTA:
      rojo = true;
      linea1 = "Puerta: ABIERTA";
      break;
    case ESTADO_CONGELAMIENTO:
      rojo = true;
      buzzer = !buzzerSilenciado;
      linea1 = "ALERTA: FRIO!";
      break;
    case ESTADO_SOBRETEMP:
      rojo = true;
      buzzer = !buzzerSilenciado;
      ventilador = true;  // Enfriamiento forzado en lazo cerrado (T >= 8.0 C)
      linea1 = "!ALERTA CRITICA!";
      break;
    case ESTADO_FALLA_SENSOR:
      rojo = true;
      buzzer = !buzzerSilenciado;
      linea1 = "FALLA SENSOR";
      break;
    case ESTADO_TEST:
      rojo = true;
      buzzer = true;
      ventilador = true;  // Prueba remota del ventilador desde la APK (CMD:TEST)
      linea1 = "PRUEBA ACTUADOR";
      break;
  }

  // En modo ahorro de energia apaga backlight del LCD si todo esta normal
  bool debePrenderLuz = !(modoEco && e == ESTADO_NORMAL);
  if (debePrenderLuz != backlightActivo) {
    backlightActivo = debePrenderLuz;
    if (backlightActivo) lcd.backlight(); else lcd.noBacklight();
  }

  digitalWrite(PIN_LED_VERDE, verde ? HIGH : LOW);
  digitalWrite(PIN_LED_ROJO,  rojo  ? HIGH : LOW);
#if RELE_ACTIVO_BAJO == 1
  digitalWrite(PIN_VENTILADOR, ventilador ? LOW : HIGH);
#else
  digitalWrite(PIN_VENTILADOR, ventilador ? HIGH : LOW);
#endif
  if (!buzzer) {
    noTone(PIN_BUZZER);
  } else {
    // Pitido intermitente (400 ms ON / 1600 ms OFF) para no interferir con SoftwareSerial
    unsigned long fase = millis() % 2000UL;
    if (fase < 400UL) {
      tone(PIN_BUZZER, 2000);
    } else {
      noTone(PIN_BUZZER);
    }
  }

  unsigned long ahora = millis();
  if ((int8_t)e != estadoMostrado || (ahora - tUltimoLcd) >= REFRESCO_LCD_MS) {
    estadoMostrado = (int8_t)e;
    tUltimoLcd = ahora;

    String linea2;
    if (e == ESTADO_FALLA_SENSOR) {
      linea2 = "Revisar LM35";
    } else if (e == ESTADO_TEST) {
      linea2 = "Verificando...";
    } else {
      linea2 = "T:" + String(temp, 1) + (char)223 + "C Pta:" + String(puerta ? 1 : 0);
    }

    lcd.setCursor(0, 0);
    lcd.print(rellenar16(linea1));
    lcd.setCursor(0, 1);
    lcd.print(rellenar16(linea2));
  }
}

// Envia trama con checksum XOR (*XX) por USB y Bluetooth HC-05
void enviarTelemetria(float temp, bool puerta) {
  noTone(PIN_BUZZER);  // Evita interrupciones de Timer2 durante la transmision SoftwareSerial
  String cuerpo = "T:" + String(temp, 1) + ",P:" + String(puerta ? 1 : 0);
  String trama = cuerpo + "*" + calcularChecksumHex(cuerpo);
  Serial.println(trama);
  btSerial.println(trama);
}

// Vacia todas las lecturas almacenadas en el buffer circular local
void enviarBufferOffline() {
  if (bufCantidad == 0) {
    enviarTelemetria(temperaturaActual, puertaEstable);
    return;
  }
  uint8_t inicio = (bufCabeza + CAPACIDAD_BUFFER - bufCantidad) % CAPACIDAD_BUFFER;
  for (uint8_t i = 0; i < bufCantidad; i++) {
    uint8_t idx = (inicio + i) % CAPACIDAD_BUFFER;
    enviarTelemetria(bufferOffline[idx].temp, bufferOffline[idx].puerta == 1);
    delay(40);
  }
  bufCantidad = 0;
  bufCabeza = 0;
}

void procesarComando(String cmd) {
  cmd.trim();
  if (cmd == "CMD:SILENCIO") {
    buzzerSilenciado = true;
  } else if (cmd == "CMD:AUTO") {
    buzzerSilenciado = false;
    modoEco = false;
  } else if (cmd == "CMD:TEST") {
    tFinTest = millis() + DURACION_TEST_MS;
  } else if (cmd == "CMD:ECO") {
    modoEco = !modoEco;
  } else if (cmd == "CMD:SYNC") {
    enviarBufferOffline();
  }
}

void leerCanal(Stream &canal, BufferCanal &buf) {
  while (canal.available() > 0) {
    char c = (char)canal.read();
    if (c == '\n') {
      if (!buf.desbordado) {
        buf.datos[buf.idx] = '\0';
        procesarComando(String(buf.datos));
      }
      buf.idx = 0;
      buf.desbordado = false;
    } else if (c != '\r') {
      if (buf.idx < MAX_TRAMA) {
        buf.datos[buf.idx++] = c;
      } else {
        buf.desbordado = true;
      }
    }
  }
}

void setup() {
  Serial.begin(9600);
  btSerial.begin(38400);  // AT+ORGL deja el HC-05 (H-C-2010-06-01) en 38400 baudios

  pinMode(PIN_PUERTA,     INPUT);
  pinMode(PIN_BUZZER,     OUTPUT);
  pinMode(PIN_LED_VERDE,  OUTPUT);
  pinMode(PIN_LED_ROJO,   OUTPUT);
  pinMode(PIN_VENTILADOR, OUTPUT);

  digitalWrite(PIN_BUZZER,    LOW);
  digitalWrite(PIN_LED_VERDE, LOW);
  digitalWrite(PIN_LED_ROJO,  LOW);
#if RELE_ACTIVO_BAJO == 1
  digitalWrite(PIN_VENTILADOR, HIGH);
#else
  digitalWrite(PIN_VENTILADOR, LOW);
#endif

  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("Cadena de Frio  ");
  lcd.setCursor(0, 1);
  lcd.print("LM35 + BT Listo ");

  lecturaPrevia = digitalRead(PIN_PUERTA);
  puertaEstable = lecturaPrevia;
}

void loop() {
  unsigned long ahora = millis();
  bool enviarAhora = false;

  leerCanal(Serial, bufUsb);
  leerCanal(btSerial, bufBt);

  bool lectura = digitalRead(PIN_PUERTA);
  if (lectura != lecturaPrevia) {
    tUltimoCambio = ahora;
    lecturaPrevia = lectura;
  }
  if ((ahora - tUltimoCambio) >= ANTIRREBOTE_MS && lectura != puertaEstable) {
    puertaEstable = lectura;
    enviarAhora = true;
  }

  temperaturaActual = leerTemperaturaC();
  Estado estadoActual = evaluarEstado(temperaturaActual, puertaEstable);
  aplicarSalidas(estadoActual, temperaturaActual, puertaEstable);

  // Guardar copia periodica en buffer circular local (para contingencia offline)
  if ((ahora - tUltimoGuardado) >= INTERVALO_BUFFER_MS || enviarAhora) {
    tUltimoGuardado = ahora;
    guardarEnBufferLocal(temperaturaActual, puertaEstable);
  }

  // En modo ECO y estado normal reduce frecuencia de transmision para ahorrar energia
  unsigned long intervalo = (modoEco && estadoActual == ESTADO_NORMAL)
      ? INTERVALO_ECO_MS
      : INTERVALO_NORMAL_MS;

  if ((ahora - tUltimoEnvio) >= intervalo || enviarAhora) {
    tUltimoEnvio = ahora;
    enviarTelemetria(temperaturaActual, puertaEstable);
  }
}
