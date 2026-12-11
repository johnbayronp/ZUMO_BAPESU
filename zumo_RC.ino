// Zumo RC con mando PS4/PS5 por Bluetooth + página de configuración por WiFi
// Blubelab · Bapesu — design by John Perez - Jayden
// Placa: Herramientas > Placa > esp32_bluepad32 > ESP32 Dev Module
// Escrito para el paquete esp32_bluepad32 4.1.0 (Bluepad32_ESP32 3.7.0, core ESP32 2.x)
//
// CONFIGURACIÓN POR WIFI:
//   1. Conéctate a la red "Zumo_RC" con la clave "zumo1234"
//   2. Abre http://192.168.4.1 en el navegador
//   3. Cambia lo que necesites y pulsa "Guardar". Queda guardado aunque apagues el robot.

#include <Bluepad32.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include "logo_bapesu.h"

// --- WIFI (clave fija) ---
const char* WIFI_NOMBRE = "Zumo_RC";
const char* WIFI_CLAVE = "zumo1234";  // Mínimo 8 caracteres

// --- CONFIGURACIÓN DE PINES PARA MOTORES (driver TB6612FNG) ---
// STBY va fijo a alto (5V), así que el driver siempre está activo.
// Motor Izquierdo = canal A
const int PWMA = 32;
const int AIN1 = 25;
const int AIN2 = 33;
// Motor Derecho = canal B
const int PWMB = 12;
const int BIN1 = 27;
const int BIN2 = 14;

// LED azul integrado del ESP32 DevKit
const int LED_AZUL = 2;

// Configuración de PWM (Frecuencia y resolución)
const int FRECUENCIA = 5000;
const int RESOLUCION = 8;  // Valores de PWM de 0 a 255

// ---------------- BOTONES DEL MANDO ----------------
// Nombres como aparecen en un mando de PS5 (DualSense). En PS4 "Create" es "Share".
const int NUM_BOTONES = 18;
const char* NOMBRES_BOTONES[NUM_BOTONES] = {
  "Ninguno", "Cruz (X)", "Círculo", "Cuadrado", "Triángulo",
  "L1", "R1", "L2", "R2", "L3 (pulsar palanca izq.)", "R3 (pulsar palanca der.)",
  "Flecha arriba", "Flecha abajo", "Flecha izquierda", "Flecha derecha",
  "Create", "Options", "PS"
};

// ---------------- MODOS DE CONTROL (palancas) ----------------
enum ModoControl {
  MODO_PALANCA_IZQ = 0,  // Palanca izquierda: avance y giro
  MODO_PALANCA_DER,      // Palanca derecha: avance y giro
  MODO_DIVIDIDO,         // Palanca izquierda avanza, palanca derecha gira (estilo auto RC)
  MODO_TANQUE,           // Cada palanca mueve una rueda
  MODO_GATILLOS,         // R2 acelera, L2 reversa, palanca izquierda gira (estilo videojuego)
  NUM_MODOS
};
const char* NOMBRES_MODOS[NUM_MODOS] = {
  "1 palanca: izquierda",
  "1 palanca: derecha",
  "Dividido: izq. avanza, der. gira",
  "Tanque: cada palanca una rueda",
  "Gatillos: R2 acelera, L2 reversa, palanca izq. gira"
};

// ---------------- AJUSTES (se cambian desde la página web) ----------------
struct Ajustes {
  bool invertirIzq = false;     // El motor izquierdo gira al revés
  bool invertirDer = false;     // El motor derecho gira al revés
  bool intercambiar = false;    // Los motores A y B están cruzados (izq <-> der)
  bool invertirGiro = false;    // La palanca gira hacia el lado contrario
  int modoControl = MODO_PALANCA_IZQ;
  int velocidadMax = 100;       // % de la velocidad normal
  int velocidadTurbo = 100;     // % mientras se mantiene el botón de turbo
  int velocidadLento = 40;      // % mientras se mantiene el botón de modo lento
  int sensibilidadGiro = 100;   // % de la fuerza del giro
  int zonaMuerta = 20;          // Ignora movimientos pequeños de la palanca (0-200)
  int timeoutMs = 500;          // Si no llegan datos del mando en este tiempo, frena
  bool olvidarMandos = true;    // Borrar mandos emparejados al arrancar
  // Compensación por motor (%): baja la velocidad del motor más rápido para igualarlos
  int compIzqAdelante = 100;
  int compIzqAtras = 100;
  int compDerAdelante = 100;
  int compDerAtras = 100;
  // Botón asignado a cada función (índice en NOMBRES_BOTONES)
  int btnFreno = 3;        // Cuadrado
  int btnTurbo = 6;        // R1
  int btnLento = 5;        // L1
  int btnCelebrar = 4;     // Triángulo
};
Ajustes ajustes;

Preferences prefs;
WebServer server(80);
DNSServer dns;  // Portal cautivo: cualquier dirección lleva a la página del robot

ControllerPtr myControllers[BP32_MAX_GAMEPADS];
unsigned long ultimoDato = 0;

// Prueba de motores desde la web
unsigned long pruebaHasta = 0;
int pruebaIzq = 0;
int pruebaDer = 0;

// Celebración
const unsigned long DURACION_CELEBRACION = 3000;
unsigned long celebrarHasta = 0;
ControllerPtr mandoCelebrando = nullptr;

// Calibración del centro de las palancas: al conectarse el mando se mide dónde quedan
// en reposo y ese punto pasa a ser el cero (corrige el drift de palancas gastadas).
const unsigned long DURACION_CALIBRACION = 600;  // ms
const int MAX_DESVIO_CENTRO = 200;              // Si se mide más, se asume que tocaban la palanca
int centroLX = 0, centroLY = 0, centroRX = 0, centroRY = 0;
unsigned long calibrarHasta = 0;
long sumaLX = 0, sumaLY = 0, sumaRX = 0, sumaRY = 0;
int muestrasCalibracion = 0;

// Mando que maneja el robot (el primero autorizado que se conecta; los demás se ignoran)
ControllerPtr mandoActivo = nullptr;
bool celebrarAnterior = false;

// Mandos vinculados (por MAC). Si la lista está vacía, cualquier mando puede conectarse.
const int MAX_VINCULADOS = 4;
uint8_t vinculados[MAX_VINCULADOS][6];
int numVinculados = 0;
bool expulsar[BP32_MAX_GAMEPADS] = {false};  // Mandos no autorizados a desconectar en loop()
String ultimoRechazadoMac = "";
String ultimoRechazadoModelo = "";

// Color actual de la barra de luz del mando (para no reenviarlo en cada lectura)
enum ColorMando { COLOR_NINGUNO, COLOR_NORMAL, COLOR_TURBO, COLOR_LENTO, COLOR_FRENO };
ColorMando colorActual = COLOR_NINGUNO;

// ---------------- LECTURA DE BOTONES ----------------

bool botonPresionado(ControllerPtr ctl, int boton) {
  switch (boton) {
    case 1: return ctl->a();             // Cruz
    case 2: return ctl->b();             // Círculo
    case 3: return ctl->x();             // Cuadrado
    case 4: return ctl->y();             // Triángulo
    case 5: return ctl->l1();
    case 6: return ctl->r1();
    case 7: return ctl->l2();
    case 8: return ctl->r2();
    case 9: return ctl->thumbL();
    case 10: return ctl->thumbR();
    case 11: return ctl->dpad() & DPAD_UP;
    case 12: return ctl->dpad() & DPAD_DOWN;
    case 13: return ctl->dpad() & DPAD_LEFT;
    case 14: return ctl->dpad() & DPAD_RIGHT;
    case 15: return ctl->miscSelect();   // Create / Share
    case 16: return ctl->miscStart();    // Options
    case 17: return ctl->miscSystem();   // PS
    default: return false;               // Ninguno
  }
}

// ---------------- GUARDAR / CARGAR AJUSTES ----------------

void cargarAjustes() {
  prefs.begin("zumo", true);
  ajustes.invertirIzq = prefs.getBool("invIzq", false);
  ajustes.invertirDer = prefs.getBool("invDer", false);
  ajustes.intercambiar = prefs.getBool("swap", false);
  ajustes.invertirGiro = prefs.getBool("invGiro", false);
  ajustes.modoControl = prefs.getInt("modo", MODO_PALANCA_IZQ);
  ajustes.velocidadMax = prefs.getInt("velMax", 100);
  ajustes.velocidadTurbo = prefs.getInt("velTurbo", 100);
  ajustes.velocidadLento = prefs.getInt("velLento", 40);
  ajustes.sensibilidadGiro = prefs.getInt("sensGiro", 100);
  ajustes.zonaMuerta = prefs.getInt("zona", 20);
  ajustes.timeoutMs = prefs.getInt("timeout", 500);
  ajustes.olvidarMandos = prefs.getBool("olvidar", true);
  ajustes.compIzqAdelante = prefs.getInt("cIzqAd", 100);
  ajustes.compIzqAtras = prefs.getInt("cIzqAt", 100);
  ajustes.compDerAdelante = prefs.getInt("cDerAd", 100);
  ajustes.compDerAtras = prefs.getInt("cDerAt", 100);
  ajustes.btnFreno = prefs.getInt("bFreno", 3);
  ajustes.btnTurbo = prefs.getInt("bTurbo", 6);
  ajustes.btnLento = prefs.getInt("bLento", 5);
  ajustes.btnCelebrar = prefs.getInt("bCelebrar", 4);
  prefs.end();

  if (ajustes.modoControl < 0 || ajustes.modoControl >= NUM_MODOS) ajustes.modoControl = MODO_PALANCA_IZQ;
}

void guardarAjustes() {
  prefs.begin("zumo", false);
  prefs.putBool("invIzq", ajustes.invertirIzq);
  prefs.putBool("invDer", ajustes.invertirDer);
  prefs.putBool("swap", ajustes.intercambiar);
  prefs.putBool("invGiro", ajustes.invertirGiro);
  prefs.putInt("modo", ajustes.modoControl);
  prefs.putInt("velMax", ajustes.velocidadMax);
  prefs.putInt("velTurbo", ajustes.velocidadTurbo);
  prefs.putInt("velLento", ajustes.velocidadLento);
  prefs.putInt("sensGiro", ajustes.sensibilidadGiro);
  prefs.putInt("zona", ajustes.zonaMuerta);
  prefs.putInt("timeout", ajustes.timeoutMs);
  prefs.putBool("olvidar", ajustes.olvidarMandos);
  prefs.putInt("cIzqAd", ajustes.compIzqAdelante);
  prefs.putInt("cIzqAt", ajustes.compIzqAtras);
  prefs.putInt("cDerAd", ajustes.compDerAdelante);
  prefs.putInt("cDerAt", ajustes.compDerAtras);
  prefs.putInt("bFreno", ajustes.btnFreno);
  prefs.putInt("bTurbo", ajustes.btnTurbo);
  prefs.putInt("bLento", ajustes.btnLento);
  prefs.putInt("bCelebrar", ajustes.btnCelebrar);
  prefs.end();
}

// ---------------- PWM (compatible con core ESP32 2.x y 3.x) ----------------
// El paquete esp32_bluepad32 4.1.0 usa el core 2.x (ledcSetup + canales);
// el core 3.x cambió a ledcAttach y ledcWrite por pin.
#if ESP_ARDUINO_VERSION_MAJOR >= 3
void configurarPWM(int pin, int canal) {
  ledcAttach(pin, FRECUENCIA, RESOLUCION);
}
void escribirPWM(int pin, int canal, int valor) {
  ledcWrite(pin, valor);
}
#else
void configurarPWM(int pin, int canal) {
  ledcSetup(canal, FRECUENCIA, RESOLUCION);
  ledcAttachPin(pin, canal);
}
void escribirPWM(int pin, int canal, int valor) {
  ledcWrite(canal, valor);
}
#endif

const int CANAL_A = 0;
const int CANAL_B = 1;

// ---------------- MOTORES ----------------

// Mueve un motor del TB6612: IN1/IN2 dan la dirección, PWM la velocidad (-255 a 255)
void moverMotor(int pinIn1, int pinIn2, int pinPwm, int canal, int velocidad) {
  if (velocidad > 0) {
    digitalWrite(pinIn1, HIGH);
    digitalWrite(pinIn2, LOW);
  } else if (velocidad < 0) {
    digitalWrite(pinIn1, LOW);
    digitalWrite(pinIn2, HIGH);
  } else {
    // Ambos en bajo = el motor queda libre (se detiene por inercia)
    digitalWrite(pinIn1, LOW);
    digitalWrite(pinIn2, LOW);
  }
  escribirPWM(pinPwm, canal, abs(velocidad));
}

// Aplica la compensación (%) según el sentido en que va a girar el lado del robot
int compensar(int velocidad, int compAdelante, int compAtras) {
  if (velocidad > 0) return velocidad * compAdelante / 100;
  if (velocidad < 0) return velocidad * compAtras / 100;
  return 0;
}

// Recibe la velocidad del lado izquierdo y derecho del robot y aplica los ajustes
void controlarMotores(int velocidadIzq, int velocidadDer) {
  velocidadIzq = compensar(velocidadIzq, ajustes.compIzqAdelante, ajustes.compIzqAtras);
  velocidadDer = compensar(velocidadDer, ajustes.compDerAdelante, ajustes.compDerAtras);

  if (ajustes.invertirIzq) velocidadIzq = -velocidadIzq;
  if (ajustes.invertirDer) velocidadDer = -velocidadDer;

  if (ajustes.intercambiar) {
    moverMotor(AIN1, AIN2, PWMA, CANAL_A, velocidadDer);
    moverMotor(BIN1, BIN2, PWMB, CANAL_B, velocidadIzq);
  } else {
    moverMotor(AIN1, AIN2, PWMA, CANAL_A, velocidadIzq);
    moverMotor(BIN1, BIN2, PWMB, CANAL_B, velocidadDer);
  }
}

// Detiene los motores dejándolos libres (frenan por inercia)
void frenar() {
  controlarMotores(0, 0);
}

// Freno activo del TB6612: IN1 = IN2 = alto pone el motor en corto y lo detiene en seco
void frenoActivo() {
  digitalWrite(AIN1, HIGH);
  digitalWrite(AIN2, HIGH);
  digitalWrite(BIN1, HIGH);
  digitalWrite(BIN2, HIGH);
  escribirPWM(PWMA, CANAL_A, 255);
  escribirPWM(PWMB, CANAL_B, 255);
}

// ---------------- LUZ DEL MANDO Y CELEBRACIÓN ----------------

void ponerColorMando(ControllerPtr ctl, ColorMando color) {
  if (color == colorActual) return;
  colorActual = color;
  switch (color) {
    case COLOR_TURBO: ctl->setColorLED(255, 0, 0); break;    // Rojo
    case COLOR_LENTO: ctl->setColorLED(0, 0, 255); break;    // Azul
    case COLOR_FRENO: ctl->setColorLED(255, 120, 0); break;  // Naranja
    default: ctl->setColorLED(0, 255, 0); break;             // Verde
  }
}

void empezarCelebracion(ControllerPtr ctl) {
  celebrarHasta = millis() + DURACION_CELEBRACION;
  mandoCelebrando = ctl;
  if (ctl) ctl->playDualRumble(0, 400, 0xC0, 0x80);
  Serial.println("¡Celebración!");
}

// Se llama en cada vuelta de loop(): parpadea el LED azul y cambia colores en el mando
void actualizarCelebracion() {
  if (celebrarHasta == 0) return;

  unsigned long ahora = millis();
  if ((long)(ahora - celebrarHasta) >= 0) {
    celebrarHasta = 0;
    digitalWrite(LED_AZUL, LOW);
    colorActual = COLOR_NINGUNO;  // Para que se vuelva a poner el color normal
    return;
  }

  // LED azul: parpadeo rápido
  digitalWrite(LED_AZUL, (ahora / 100) % 2 ? HIGH : LOW);

  // Barra de luz del mando: arcoíris (cambia cada 150 ms)
  static unsigned long ultimoCambio = 0;
  static int paso = 0;
  if (mandoCelebrando && ahora - ultimoCambio > 150) {
    ultimoCambio = ahora;
    const uint8_t colores[6][3] = {
      {255, 0, 0}, {255, 160, 0}, {255, 255, 0}, {0, 255, 0}, {0, 120, 255}, {200, 0, 255}
    };
    paso = (paso + 1) % 6;
    mandoCelebrando->setColorLED(colores[paso][0], colores[paso][1], colores[paso][2]);
  }
}

// ---------------- MANDOS VINCULADOS (MAC) ----------------

String macATexto(const uint8_t* mac) {
  char s[18];
  snprintf(s, sizeof(s), "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return String(s);
}

String macDeMando(ControllerPtr ctl) {
  ControllerProperties props = ctl->getProperties();
  return macATexto(props.btaddr);
}

// Convierte "AA:BB:CC:DD:EE:FF" (también acepta '-' o minúsculas) a 6 bytes
bool textoAMac(String texto, uint8_t* mac) {
  texto.trim();
  texto.replace("-", ":");
  unsigned int v[6];
  if (sscanf(texto.c_str(), "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) return false;
  for (int i = 0; i < 6; i++) {
    if (v[i] > 255) return false;
    mac[i] = v[i];
  }
  return true;
}

int buscarVinculado(const uint8_t* mac) {
  for (int i = 0; i < numVinculados; i++) {
    if (memcmp(vinculados[i], mac, 6) == 0) return i;
  }
  return -1;
}

// Sin mandos vinculados, cualquiera puede manejar el robot
bool mandoPermitido(ControllerPtr ctl) {
  if (numVinculados == 0) return true;
  ControllerProperties props = ctl->getProperties();
  return buscarVinculado(props.btaddr) >= 0;
}

void cargarVinculados() {
  prefs.begin("zumo", true);
  numVinculados = constrain(prefs.getInt("nMacs", 0), 0, MAX_VINCULADOS);
  if (numVinculados > 0) prefs.getBytes("macs", vinculados, numVinculados * 6);
  prefs.end();
}

void guardarVinculados() {
  prefs.begin("zumo", false);
  prefs.putInt("nMacs", numVinculados);
  prefs.putBytes("macs", vinculados, numVinculados * 6);
  prefs.end();
}

// Elige qué mando maneja el robot y marca para desconectar los no autorizados.
// Se llama al conectar/desconectar mandos y al cambiar la lista de vinculados.
void revisarMandos() {
  // ¿El mando activo sigue siendo válido?
  if (mandoActivo && (!mandoActivo->isConnected() || !mandoPermitido(mandoActivo))) {
    mandoActivo = nullptr;
    frenar();
  }

  for (int i = 0; i < BP32_MAX_GAMEPADS; i++) {
    ControllerPtr c = myControllers[i];
    if (!c || !c->isConnected()) continue;

    if (!mandoPermitido(c)) {
      if (!expulsar[i]) {
        expulsar[i] = true;
        ultimoRechazadoMac = macDeMando(c);
        ultimoRechazadoModelo = c->getModelName();
        Serial.printf("Mando no vinculado (%s): se desconecta\n", ultimoRechazadoMac.c_str());
      }
    } else if (mandoActivo == nullptr) {
      mandoActivo = c;
      colorActual = COLOR_NINGUNO;
      ponerColorMando(c, COLOR_NORMAL);  // Luz verde = este mando maneja el robot
      Serial.printf("Mando %s controla el robot\n", macDeMando(c).c_str());
      empezarCalibracion();
    } else if (c != mandoActivo) {
      c->setColorLED(0, 0, 0);  // Permitido pero en espera: luz apagada
    }
  }
}

// Desconecta los mandos marcados (se hace en loop(), fuera de los callbacks)
void expulsarNoAutorizados() {
  for (int i = 0; i < BP32_MAX_GAMEPADS; i++) {
    if (expulsar[i]) {
      expulsar[i] = false;
      if (myControllers[i] && myControllers[i]->isConnected()) myControllers[i]->disconnect();
    }
  }
}

// ---------------- CALLBACKS BLUEPAD32 ----------------

// Se ejecuta cuando un mando se conecta por Bluetooth
void onConnectedController(ControllerPtr ctl) {
  for (int i = 0; i < BP32_MAX_GAMEPADS; i++) {
    if (myControllers[i] == nullptr) {
      ControllerProperties props = ctl->getProperties();
      Serial.printf("Mando conectado en el espacio %d: %s, MAC %s\n", i,
                    ctl->getModelName().c_str(), macATexto(props.btaddr).c_str());
      myControllers[i] = ctl;
      expulsar[i] = false;
      revisarMandos();
      return;
    }
  }
  Serial.println("Mando conectado, pero no hay espacio libre");
}

// Se ejecuta si el mando se desconecta
void onDisconnectedController(ControllerPtr ctl) {
  for (int i = 0; i < BP32_MAX_GAMEPADS; i++) {
    if (myControllers[i] == ctl) {
      Serial.printf("Mando desconectado del espacio %d\n", i);
      myControllers[i] = nullptr;
      expulsar[i] = false;
      if (mandoCelebrando == ctl) mandoCelebrando = nullptr;
      if (mandoActivo == ctl) {
        mandoActivo = nullptr;
        frenar();  // Frenado de seguridad inmediato si se pierde la señal
        revisarMandos();  // Si hay otro mando permitido esperando, toma el control
      }
      return;
    }
  }
}

// ---------------- CONTROL ----------------

// Pasa un eje del mando (-511 a 512) a velocidad (-255 a 255), con zona muerta
int ejeAVelocidad(int valor) {
  if (abs(valor) < ajustes.zonaMuerta) return 0;
  return map(valor, -511, 512, -255, 255);
}

// Pasa un gatillo (0 a 1023) a velocidad (0 a 255), con zona muerta
int gatilloAVelocidad(int valor) {
  if (valor < ajustes.zonaMuerta) return 0;
  return map(valor, 0, 1023, 0, 255);
}

// Mezcla avance y giro en velocidad izquierda/derecha (tracción diferencial)
void mezclar(int avance, int giro, int& izq, int& der) {
  giro = giro * ajustes.sensibilidadGiro / 100;
  if (ajustes.invertirGiro) giro = -giro;
  izq = avance + giro;
  der = avance - giro;
}

void empezarCalibracion() {
  calibrarHasta = millis() + DURACION_CALIBRACION;
  if (calibrarHasta == 0) calibrarHasta = 1;
  sumaLX = sumaLY = sumaRX = sumaRY = 0;
  muestrasCalibracion = 0;
  Serial.println("Calibrando el centro de las palancas: no las toques...");
}

// Junta lecturas mientras dura la calibración. Devuelve true si todavía está calibrando.
bool calibrando(ControllerPtr ctl) {
  if (calibrarHasta == 0) return false;

  sumaLX += ctl->axisX();
  sumaLY += ctl->axisY();
  sumaRX += ctl->axisRX();
  sumaRY += ctl->axisRY();
  muestrasCalibracion++;

  if ((long)(millis() - calibrarHasta) < 0) return true;

  calibrarHasta = 0;
  int lx = sumaLX / muestrasCalibracion, ly = sumaLY / muestrasCalibracion;
  int rx = sumaRX / muestrasCalibracion, ry = sumaRY / muestrasCalibracion;
  if (abs(lx) > MAX_DESVIO_CENTRO || abs(ly) > MAX_DESVIO_CENTRO ||
      abs(rx) > MAX_DESVIO_CENTRO || abs(ry) > MAX_DESVIO_CENTRO) {
    // Desvío demasiado grande: seguramente estaban moviendo la palanca. No se aplica.
    Serial.printf("Calibración descartada (palancas movidas): L %d/%d  R %d/%d\n", lx, ly, rx, ry);
    return false;
  }
  centroLX = lx; centroLY = ly; centroRX = rx; centroRY = ry;
  Serial.printf("Centro calibrado: L %d/%d  R %d/%d (%d lecturas)\n", lx, ly, rx, ry, muestrasCalibracion);
  return false;
}

// Convierte las palancas y botones del mando en movimiento
void procesarGamepad(ControllerPtr ctl) {
  // Mientras se calibra el centro, el robot queda quieto
  if (calibrando(ctl)) {
    frenar();
    return;
  }

  // --- Botones de función ---
  bool freno = botonPresionado(ctl, ajustes.btnFreno);
  bool turbo = botonPresionado(ctl, ajustes.btnTurbo);
  bool lento = botonPresionado(ctl, ajustes.btnLento);
  bool celebrar = botonPresionado(ctl, ajustes.btnCelebrar);

  // La celebración arranca al apretar (no se repite mientras se mantiene)
  if (celebrar && !celebrarAnterior) empezarCelebracion(ctl);
  celebrarAnterior = celebrar;

  // Color de la barra de luz según la función activa (salvo durante la celebración)
  if (celebrarHasta == 0) {
    if (freno) ponerColorMando(ctl, COLOR_FRENO);
    else if (lento) ponerColorMando(ctl, COLOR_LENTO);
    else if (turbo) ponerColorMando(ctl, COLOR_TURBO);
    else ponerColorMando(ctl, COLOR_NORMAL);
  }

  // El freno tiene prioridad sobre todo
  if (freno) {
    frenoActivo();
    return;
  }

  // --- Palancas según el modo elegido (ya corregidas con el centro calibrado) ---
  // (hacia adelante el eje Y es negativo, por eso el signo menos)
  int lx = ctl->axisX() - centroLX, ly = ctl->axisY() - centroLY;
  int rx = ctl->axisRX() - centroRX, ry = ctl->axisRY() - centroRY;
  int izq = 0, der = 0;
  switch (ajustes.modoControl) {
    case MODO_PALANCA_DER:
      mezclar(-ejeAVelocidad(ry), ejeAVelocidad(rx), izq, der);
      break;
    case MODO_DIVIDIDO:
      mezclar(-ejeAVelocidad(ly), ejeAVelocidad(rx), izq, der);
      break;
    case MODO_TANQUE:
      izq = -ejeAVelocidad(ly);
      der = -ejeAVelocidad(ry);
      break;
    case MODO_GATILLOS:
      mezclar(gatilloAVelocidad(ctl->throttle()) - gatilloAVelocidad(ctl->brake()),
              ejeAVelocidad(lx), izq, der);
      break;
    default:  // MODO_PALANCA_IZQ
      mezclar(-ejeAVelocidad(ly), ejeAVelocidad(lx), izq, der);
      break;
  }

  // --- Velocidad máxima: lento tiene prioridad sobre turbo ---
  int porcentaje = ajustes.velocidadMax;
  if (lento) porcentaje = ajustes.velocidadLento;
  else if (turbo) porcentaje = ajustes.velocidadTurbo;

  izq = constrain(izq, -255, 255) * porcentaje / 100;
  der = constrain(der, -255, 255) * porcentaje / 100;

  controlarMotores(izq, der);
}

// Solo el mando activo (el primero que se conectó) mueve el robot
void procesarMandos() {
  ControllerPtr ctl = mandoActivo;
  if (ctl && ctl->isConnected() && ctl->hasData() && ctl->isGamepad()) {
    procesarGamepad(ctl);
    ultimoDato = millis();
  }
}

bool hayMandoConectado() {
  return mandoActivo && mandoActivo->isConnected() && mandoActivo->isGamepad();
}

// ---------------- PÁGINA WEB ----------------
// La página es fija (se guarda en la flash) y pide los datos al robot en JSON:
//   /config  -> ajustes guardados        /estado -> mando en vivo y mandos conectados
// Así no se arma el HTML en RAM en cada visita.

const char PAGINA[] PROGMEM = R"rawliteral(<!DOCTYPE html><html lang="es"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover"><title>Zumo RC</title>
<style>
:root{--bg:#0f1115;--card:#181b22;--line:#262a33;--txt:#e8eaf0;--sub:#8b93a5;--acc:#3ddc97;--red:#ff5c5c;--blue:#4c8dff;--org:#ffa53d}
*{box-sizing:border-box}body{margin:0;font-family:system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;background:var(--bg);color:var(--txt);padding-bottom:150px}
header{position:sticky;top:0;background:rgba(15,17,21,.95);padding:12px 16px;display:flex;align-items:center;justify-content:space-between;border-bottom:1px solid var(--line);z-index:5}
header h1{font-size:1.05em;margin:0;line-height:1.1}.marca{display:flex;align-items:center;gap:10px}.logo{height:26px;width:auto}.marca small{color:var(--sub);font-size:.72em;letter-spacing:.08em;text-transform:uppercase}
footer{text-align:center;color:var(--sub);font-size:.78em;padding:18px 0 8px;line-height:1.7}footer img{height:22px;opacity:.85}footer b{color:var(--txt)}.pill{font-size:.8em;padding:4px 10px;border-radius:99px;background:var(--line)}
.pill.on{background:rgba(61,220,151,.15);color:var(--acc)}.pill.off{background:rgba(255,92,92,.12);color:var(--red)}
main{max-width:520px;margin:auto;padding:12px}.tab{display:none}.tab.act{display:block}
.card{background:var(--card);border:1px solid var(--line);border-radius:14px;padding:14px;margin-bottom:12px}
.card h2{font-size:.78em;text-transform:uppercase;letter-spacing:.07em;color:var(--sub);margin:0 0 8px}
.row,.dev{display:flex;align-items:center;justify-content:space-between;gap:10px;padding:10px 0}
.row+.row,.dev+.dev,.sl+.sl,.row+.sl,.sl+.row{border-top:1px solid var(--line)}
.hint{color:var(--sub);font-size:.82em;margin:2px 0 8px}.warn{color:var(--red);font-size:.85em}
select,input[type=text]{background:var(--bg);color:var(--txt);border:1px solid var(--line);border-radius:8px;padding:8px;font-size:.95em;max-width:60%}
input[type=text]{flex:1;max-width:none}
.sl{padding:10px 0}.sl .top{display:flex;justify-content:space-between;margin-bottom:6px}.sl b{color:var(--acc);font-variant-numeric:tabular-nums}
input[type=range]{width:100%;accent-color:var(--acc)}
.sw{appearance:none;-webkit-appearance:none;width:46px;height:26px;border-radius:99px;background:var(--line);position:relative;cursor:pointer;flex:none;transition:.2s;margin:0}
.sw::after{content:"";position:absolute;top:3px;left:3px;width:20px;height:20px;border-radius:50%;background:#fff;transition:.2s}
.sw:checked{background:var(--acc)}.sw:checked::after{left:23px}
.btn{border:0;border-radius:10px;padding:12px;font-size:.95em;font-weight:600;color:#fff;background:#2b303b;cursor:pointer;width:100%}
.btn:active{opacity:.7}.btn.pri{background:var(--acc);color:#06281a}.btn.red{background:var(--red)}.btn.blue{background:var(--blue)}
.btn.sm{width:auto;padding:7px 12px;font-size:.85em;flex:none}
.grid3{display:grid;grid-template-columns:repeat(3,1fr);gap:8px}.lbl{font-size:.8em;color:var(--sub);margin:12px 0 6px}
nav{position:fixed;bottom:0;left:0;right:0;background:var(--card);border-top:1px solid var(--line);display:flex;justify-content:space-around;padding:6px 0 calc(6px + env(safe-area-inset-bottom));z-index:5}
nav button{background:none;border:0;color:var(--sub);font-size:.72em;display:flex;flex-direction:column;align-items:center;gap:2px;padding:4px 12px;cursor:pointer}
nav button span{font-size:1.45em}nav button.act{color:var(--acc)}
#savebar{position:fixed;left:12px;right:12px;bottom:74px;max-width:496px;margin:auto;display:none;gap:8px;z-index:6}
#savebar.show{display:flex}#savebar .btn{box-shadow:0 4px 16px rgba(0,0,0,.5)}
#toast{position:fixed;top:60px;left:50%;transform:translateX(-50%);background:#2b303b;padding:10px 16px;border-radius:10px;font-size:.9em;opacity:0;transition:.3s;pointer-events:none;z-index:9;max-width:90%;text-align:center}
#toast.show{opacity:1}
.sticks{display:flex;justify-content:space-around}
.stick{width:116px;height:116px;border-radius:50%;background:var(--bg);border:1px solid var(--line);position:relative}
.dz{position:absolute;border-radius:50%;border:1px dashed #4a5163;left:50%;top:50%;transform:translate(-50%,-50%)}
.dot{position:absolute;width:16px;height:16px;border-radius:50%;background:var(--acc);left:50%;top:50%;transform:translate(-50%,-50%);transition:left .1s,top .1s}
.dot.bad{background:var(--red)}.cap{text-align:center;font-size:.78em;color:var(--sub);margin-top:6px}
.bar{height:8px;background:var(--bg);border-radius:99px;overflow:hidden;border:1px solid var(--line)}.bar i{display:block;height:100%;background:var(--blue);width:0;transition:width .1s}
.chips{display:flex;flex-wrap:wrap;gap:6px;min-height:26px}.chip{background:rgba(255,165,61,.15);color:var(--org);padding:4px 10px;border-radius:99px;font-size:.8em}
.mono{font-family:ui-monospace,Consolas,monospace;font-size:.88em;color:var(--sub)}
.tag{font-size:.7em;padding:2px 8px;border-radius:99px;background:var(--line);color:var(--sub);margin-left:6px;white-space:nowrap}.tag.g{background:rgba(61,220,151,.15);color:var(--acc)}
</style></head><body>
<header><div class="marca"><img src="/logo.png" alt="Bapesu" class="logo"><div><h1>Zumo RC</h1><small>Blubelab</small></div></div><span id="hdr" class="pill off">Conectando…</span></header>
<main>

<section class="tab act" id="t-inicio">
<div class="card"><h2>Estado</h2>
<div class="row"><span>Mando</span><span id="e-mando">—</span></div>
<div class="row"><span>Batería</span><span id="e-bat">—</span></div>
<div class="row"><span>Modo de control</span><span id="e-modo">—</span></div>
<div id="e-otros" class="warn"></div></div>
<div class="card"><h2>Mando en vivo</h2>
<p class="hint">Suelta todo: el punto debe quedar <b style="color:var(--acc)">verde</b> dentro del círculo punteado (zona muerta). Si queda <b style="color:var(--red)">rojo</b> sin tocarlo, pulsa <b>Recalibrar centro</b> (abajo) sin tocar las palancas; si sigue rojo, sube la zona muerta en Control.</p>
<div class="sticks">
<div><div class="stick"><div class="dz" id="dzL"></div><div class="dot" id="dL"></div></div><div class="cap">Izquierda <span id="cL" class="mono"></span></div></div>
<div><div class="stick"><div class="dz" id="dzR"></div><div class="dot" id="dR"></div></div><div class="cap">Derecha <span id="cR" class="mono"></span></div></div></div>
<div class="lbl">L2 <span id="vL2" class="mono"></span></div><div class="bar"><i id="bL2"></i></div>
<div class="lbl">R2 <span id="vR2" class="mono"></span></div><div class="bar"><i id="bR2"></i></div>
<div class="lbl">Botones apretados</div><div class="chips" id="chips"></div></div>
<div class="card"><h2>Acciones</h2><button class="btn" onclick="act('/calibrar')">🎯 Recalibrar centro de palancas</button><div style="height:8px"></div><button class="btn blue" onclick="act('/celebrar')">🎉 Probar celebración</button></div>
</section>

<section class="tab" id="t-control">
<div class="card"><h2>Palancas</h2><div id="c-pal"></div></div>
<div class="card"><h2>Velocidades</h2><div id="c-vel"></div></div>
<div class="card"><h2>Botones del mando</h2><p class="hint">Turbo y lento funcionan mientras mantienes el botón. En el modo Gatillos no uses L2 ni R2.</p><div id="c-btn"></div></div>
</section>

<section class="tab" id="t-motores">
<div class="card"><h2>Probar motores</h2><p class="hint">Mueve ese lado 1 s a media velocidad, ya con la compensación. Levanta el robot antes.</p>
<div class="lbl">Adelante</div><div class="grid3"><button class="btn" onclick="probar('izq')">Izq.</button><button class="btn" onclick="probar('ambos')">Ambos</button><button class="btn" onclick="probar('der')">Der.</button></div>
<div class="lbl">Atrás</div><div class="grid3"><button class="btn" onclick="probar('izq',1)">Izq.</button><button class="btn" onclick="probar('ambos',1)">Ambos</button><button class="btn" onclick="probar('der',1)">Der.</button></div></div>
<div class="card"><h2>Dirección de los motores</h2><div id="c-dir"></div></div>
<div class="card"><h2>Compensación de velocidad</h2><p class="hint">Deja en 100 el motor más lento y baja el más rápido hasta que vayan parejos.</p><div id="c-comp"></div></div>
</section>

<section class="tab" id="t-mandos">
<div class="card"><h2>Conectados ahora</h2><div id="m-con"></div></div>
<div class="card"><h2>Vinculados</h2><p class="hint" id="m-hint"></p><div id="m-vin"></div>
<div class="row"><input type="text" id="macman" placeholder="AA:BB:CC:DD:EE:FF" maxlength="17" class="mono"><button class="btn sm" onclick="vincular(document.getElementById('macman').value)">Vincular</button></div></div>
<div class="card" id="m-rechc" style="display:none"><h2>Último mando rechazado</h2><div id="m-rech"></div></div>
<div class="card"><h2>Conexión</h2><div id="c-con"></div></div>
<div class="card"><h2>Sistema</h2><button class="btn red" onclick="wifiOff()">Apagar WiFi hasta reiniciar</button></div>
</section>
<footer><img src="/logo.png" alt="Bapesu"><br><b>Blubelab</b> · Zumo RC<br>design by <b>John Perez - Jayden</b></footer>
</main>

<div id="savebar"><button class="btn" onclick="cargar()">Descartar</button><button class="btn pri" onclick="guardar()">Guardar cambios</button></div>
<div id="toast"></div>
<nav><button class="act" data-t="inicio"><span>🏠</span>Inicio</button><button data-t="control"><span>🎮</span>Control</button><button data-t="motores"><span>⚙️</span>Motores</button><button data-t="mandos"><span>🔗</span>Mandos</button></nav>

<script>
const $=id=>document.getElementById(id);
let cfg={},tab='inicio';
const sl=(id,t,u,mn,mx,st)=>`<div class="sl"><div class="top"><span>${t}</span><b id="v-${id}"></b></div><input type="range" id="${id}" min="${mn}" max="${mx}" step="${st}" data-u="${u}"></div>`;
const sw=(id,t)=>`<div class="row"><span>${t}</span><input type="checkbox" class="sw" id="${id}"></div>`;
const se=(id,t)=>`<div class="row"><span>${t}</span><select id="${id}"></select></div>`;
$('c-pal').innerHTML=se('modo','Modo de control')+sw('invGiro','Invertir giro')+sl('sensGiro','Fuerza del giro','%',10,100,5)+sl('zona','Zona muerta','',0,200,5);
$('c-vel').innerHTML=sl('velMax','Normal','%',10,100,5)+sl('velTurbo','Con turbo','%',10,100,5)+sl('velLento','Modo lento','%',10,100,5);
$('c-btn').innerHTML=se('bFreno','🛑 Freno en seco')+se('bTurbo','🚀 Turbo')+se('bLento','🐢 Modo lento')+se('bCelebrar','🎉 Celebración');
$('c-dir').innerHTML=sw('invIzq','Invertir motor izquierdo')+sw('invDer','Invertir motor derecho')+sw('swap','Intercambiar izquierdo y derecho');
$('c-comp').innerHTML=sl('cIzqAd','Izquierdo adelante','%',50,100,1)+sl('cIzqAt','Izquierdo atrás','%',50,100,1)+sl('cDerAd','Derecho adelante','%',50,100,1)+sl('cDerAt','Derecho atrás','%',50,100,1);
$('c-con').innerHTML=sw('olvidar','Olvidar mandos al arrancar')+sl('timeout','Frenar sin señal tras','ms',100,5000,100);
const CAMPOS=['modo','invGiro','sensGiro','zona','velMax','velTurbo','velLento','bFreno','bTurbo','bLento','bCelebrar','invIzq','invDer','swap','cIzqAd','cIzqAt','cDerAd','cDerAt','olvidar','timeout'];

function upd(e){if(e.type=='range')$('v-'+e.id).textContent=e.value+(e.dataset.u?' '+e.dataset.u:'');}
function sucio(v){$('savebar').classList.toggle('show',v);}
['input','change'].forEach(ev=>document.addEventListener(ev,e=>{if(CAMPOS.includes(e.target.id)){upd(e.target);sucio(true);}}));
function toast(m){if(!m)return;const t=$('toast');t.textContent=m;t.classList.add('show');clearTimeout(t.h);t.h=setTimeout(()=>t.classList.remove('show'),2600);}
async function act(u){try{const r=await(await fetch(u)).json();toast(r.msg);return r;}catch(e){toast('Sin conexión con el robot');}}

async function cargar(){
 try{const d=await(await fetch('/config')).json();
 if(!$('modo').options.length){d.modos.forEach((m,i)=>$('modo').add(new Option(m,i)));
  ['bFreno','bTurbo','bLento','bCelebrar'].forEach(k=>d.botones.forEach((b,i)=>$(k).add(new Option(b,i))));}
 CAMPOS.forEach(k=>{const e=$(k);if(e.type=='checkbox')e.checked=!!d[k];else e.value=d[k];upd(e);});
 cfg=d;sucio(false);}catch(e){setTimeout(cargar,1500);}
}
async function guardar(){
 const p=new URLSearchParams();
 CAMPOS.forEach(k=>{const e=$(k);if(e.type=='checkbox'){if(e.checked)p.append(k,'1');}else p.append(k,e.value);});
 const r=await act('/guardar?'+p);if(r&&r.ok)cargar();
}
function probar(m,atras){act('/probar?m='+m+(atras?'&d=atras':''));}
function vincular(mac){act('/vincular?mac='+encodeURIComponent(mac)).then(estado);}
function desvincular(mac){if(confirm('¿Desvincular '+mac+'?'))act('/desvincular?mac='+encodeURIComponent(mac)).then(estado);}
function wifiOff(){if(confirm('Se apaga el WiFi hasta reiniciar el robot. ¿Seguro?'))act('/wifi_off');}

document.querySelectorAll('nav button').forEach(b=>b.onclick=()=>{tab=b.dataset.t;
 document.querySelectorAll('nav button').forEach(x=>x.classList.toggle('act',x==b));
 document.querySelectorAll('.tab').forEach(s=>s.classList.toggle('act',s.id=='t-'+tab));window.scrollTo(0,0);});

function dev(nombre,mac,tags,boton){return `<div class="dev"><div>${nombre}${tags}<div class="mono">${mac}</div></div>${boton}</div>`;}
async function estado(){
 try{const d=await(await fetch('/estado')).json(),c=d.conectado;
 const h=$('hdr');h.className='pill '+(c?'on':'off');h.textContent=c?'🎮 Conectado':'Sin mando';
 $('e-mando').textContent=c?d.modelo+(d.calibrando?' · calibrando…':''):'Sin conectar';
 $('e-bat').textContent=c&&d.bateria?Math.round(d.bateria*100/255)+' %':'—';
 $('e-modo').textContent=cfg.modos?cfg.modos[cfg.modo]:'—';
 $('e-otros').textContent=d.otros?'Hay '+d.otros+' mando(s) más conectado(s): se ignoran.':'';
 const z=d.zona;
 [['L',d.lx,d.ly],['R',d.rx,d.ry]].forEach(([s,x,y])=>{x=c?x:0;y=c?y:0;const p=$('d'+s);
  p.style.left=(50+x/512*45)+'%';p.style.top=(50+y/512*45)+'%';p.classList.toggle('bad',Math.abs(x)>=z||Math.abs(y)>=z);
  $('c'+s).textContent=x+' / '+y;$('dz'+s).style.width=$('dz'+s).style.height=Math.max(3,z/512*90)+'%';});
 [['L2',d.l2],['R2',d.r2]].forEach(([k,v])=>{v=c?v:0;$('b'+k).style.width=(v/10.23)+'%';$('v'+k).textContent=v;});
 $('chips').innerHTML=(d.botones||[]).map(b=>`<span class="chip">${b}</span>`).join('')||'<span class="hint">ninguno</span>';
 $('m-con').innerHTML=d.mandos.length?d.mandos.map(m=>dev(m.modelo,m.mac,m.activo?'<span class="tag g">maneja</span>':'<span class="tag">en espera</span>',
  m.vinculado?'<span class="tag g">vinculado</span>':`<button class="btn sm" onclick="vincular('${m.mac}')">Vincular</button>`)).join('')
  :'<p class="hint">Ninguno. Empareja tu mando con Create + PS.</p>';
 $('m-hint').innerHTML=d.vinculados.length?'Solo estos mandos pueden conectarse; los demás se desconectan solos.':'No hay mandos vinculados: <b>cualquier mando</b> puede conectarse.';
 $('m-vin').innerHTML=d.vinculados.map(m=>`<div class="dev"><span class="mono">${m}</span><button class="btn sm red" onclick="desvincular('${m}')">Desvincular</button></div>`).join('');
 $('m-rechc').style.display=d.rechazado?'block':'none';
 if(d.rechazado)$('m-rech').innerHTML=dev(d.rechazado.modelo,d.rechazado.mac,'',`<button class="btn sm" onclick="vincular('${d.rechazado.mac}')">Vincular</button>`);
 }catch(e){$('hdr').className='pill off';$('hdr').textContent='Sin conexión';}
}
async function bucle(){await estado();setTimeout(bucle,tab=='inicio'?250:1500);}
cargar();bucle();
</script></body></html>)rawliteral";

void paginaInicio() {
  Serial.println("Web: alguien abrió la página");
  server.send_P(200, "text/html", PAGINA);
}

// Logo de Bapesu (el navegador lo guarda en caché un día)
void paginaLogo() {
  server.sendHeader("Cache-Control", "max-age=86400");
  server.send_P(200, "image/png", (const char*)LOGO_BAPESU, LOGO_BAPESU_LEN);
}

// Respuesta corta en JSON para las acciones de la página: {"ok":true,"msg":"..."}
void responder(bool ok, const String& mensaje) {
  server.send(200, "application/json",
              String("{\"ok\":") + (ok ? "true" : "false") + ",\"msg\":\"" + mensaje + "\"}");
}

// Lista de textos en JSON: ["a","b",...]
String listaJSON(const char* const textos[], int cantidad) {
  String s = "[";
  for (int i = 0; i < cantidad; i++) {
    if (i) s += ",";
    s += String("\"") + textos[i] + "\"";
  }
  return s + "]";
}

// Ajustes guardados (los usa la página para llenar los controles)
void paginaConfig() {
  String j = "{";
  j += "\"modo\":" + String(ajustes.modoControl);
  j += ",\"invGiro\":" + String(ajustes.invertirGiro);
  j += ",\"sensGiro\":" + String(ajustes.sensibilidadGiro);
  j += ",\"zona\":" + String(ajustes.zonaMuerta);
  j += ",\"velMax\":" + String(ajustes.velocidadMax);
  j += ",\"velTurbo\":" + String(ajustes.velocidadTurbo);
  j += ",\"velLento\":" + String(ajustes.velocidadLento);
  j += ",\"bFreno\":" + String(ajustes.btnFreno);
  j += ",\"bTurbo\":" + String(ajustes.btnTurbo);
  j += ",\"bLento\":" + String(ajustes.btnLento);
  j += ",\"bCelebrar\":" + String(ajustes.btnCelebrar);
  j += ",\"invIzq\":" + String(ajustes.invertirIzq);
  j += ",\"invDer\":" + String(ajustes.invertirDer);
  j += ",\"swap\":" + String(ajustes.intercambiar);
  j += ",\"cIzqAd\":" + String(ajustes.compIzqAdelante);
  j += ",\"cIzqAt\":" + String(ajustes.compIzqAtras);
  j += ",\"cDerAd\":" + String(ajustes.compDerAdelante);
  j += ",\"cDerAt\":" + String(ajustes.compDerAtras);
  j += ",\"olvidar\":" + String(ajustes.olvidarMandos);
  j += ",\"timeout\":" + String(ajustes.timeoutMs);
  j += ",\"modos\":" + listaJSON(NOMBRES_MODOS, NUM_MODOS);
  j += ",\"botones\":" + listaJSON(NOMBRES_BOTONES, NUM_BOTONES);
  j += "}";
  server.send(200, "application/json", j);
}

// Mando en vivo, mandos conectados y vinculados
void paginaEstado() {
  int otros = 0;
  String mandos = "[";
  for (auto c : myControllers) {
    if (!c || !c->isConnected()) continue;
    if (c != mandoActivo) otros++;
    ControllerProperties props = c->getProperties();
    if (mandos.length() > 1) mandos += ",";
    mandos += "{\"mac\":\"" + macATexto(props.btaddr) + "\",\"modelo\":\"" + c->getModelName() + "\"";
    mandos += String(",\"activo\":") + (c == mandoActivo ? "true" : "false");
    mandos += String(",\"vinculado\":") + (buscarVinculado(props.btaddr) >= 0 ? "true" : "false") + "}";
  }
  mandos += "]";

  String vin = "[";
  for (int i = 0; i < numVinculados; i++) {
    if (i) vin += ",";
    vin += "\"" + macATexto(vinculados[i]) + "\"";
  }
  vin += "]";

  String j = "{\"zona\":" + String(ajustes.zonaMuerta) + ",\"otros\":" + otros;
  j += ",\"mandos\":" + mandos + ",\"vinculados\":" + vin;
  if (ultimoRechazadoMac.length() > 0) {
    j += ",\"rechazado\":{\"mac\":\"" + ultimoRechazadoMac + "\",\"modelo\":\"" + ultimoRechazadoModelo + "\"}";
  }

  if (hayMandoConectado()) {
    ControllerPtr c = mandoActivo;
    j += ",\"conectado\":true,\"modelo\":\"" + c->getModelName() + "\"";
    j += ",\"bateria\":" + String(c->battery());
    j += ",\"lx\":" + String(c->axisX() - centroLX) + ",\"ly\":" + String(c->axisY() - centroLY);
    j += ",\"rx\":" + String(c->axisRX() - centroRX) + ",\"ry\":" + String(c->axisRY() - centroRY);
    j += String(",\"calibrando\":") + (calibrarHasta ? "true" : "false");
    j += ",\"l2\":" + String(c->brake()) + ",\"r2\":" + String(c->throttle());
    j += ",\"botones\":[";
    bool primero = true;
    for (int b = 1; b < NUM_BOTONES; b++) {
      if (botonPresionado(c, b)) {
        if (!primero) j += ",";
        j += String("\"") + NOMBRES_BOTONES[b] + "\"";
        primero = false;
      }
    }
    j += "]";
  } else {
    j += ",\"conectado\":false";
  }
  j += "}";
  server.send(200, "application/json", j);
}

int argEntero(const char* nombre, int actual, int minimo, int maximo) {
  if (!server.hasArg(nombre)) return actual;
  return constrain(server.arg(nombre).toInt(), minimo, maximo);
}

void paginaGuardar() {
  frenar();
  ajustes.invertirIzq = server.hasArg("invIzq");
  ajustes.invertirDer = server.hasArg("invDer");
  ajustes.intercambiar = server.hasArg("swap");
  ajustes.invertirGiro = server.hasArg("invGiro");
  ajustes.olvidarMandos = server.hasArg("olvidar");
  ajustes.modoControl = argEntero("modo", ajustes.modoControl, 0, NUM_MODOS - 1);
  ajustes.velocidadMax = argEntero("velMax", ajustes.velocidadMax, 10, 100);
  ajustes.velocidadTurbo = argEntero("velTurbo", ajustes.velocidadTurbo, 10, 100);
  ajustes.velocidadLento = argEntero("velLento", ajustes.velocidadLento, 10, 100);
  ajustes.sensibilidadGiro = argEntero("sensGiro", ajustes.sensibilidadGiro, 10, 100);
  ajustes.zonaMuerta = argEntero("zona", ajustes.zonaMuerta, 0, 200);
  ajustes.timeoutMs = argEntero("timeout", ajustes.timeoutMs, 100, 5000);
  ajustes.compIzqAdelante = argEntero("cIzqAd", ajustes.compIzqAdelante, 50, 100);
  ajustes.compIzqAtras = argEntero("cIzqAt", ajustes.compIzqAtras, 50, 100);
  ajustes.compDerAdelante = argEntero("cDerAd", ajustes.compDerAdelante, 50, 100);
  ajustes.compDerAtras = argEntero("cDerAt", ajustes.compDerAtras, 50, 100);
  ajustes.btnFreno = argEntero("bFreno", ajustes.btnFreno, 0, NUM_BOTONES - 1);
  ajustes.btnTurbo = argEntero("bTurbo", ajustes.btnTurbo, 0, NUM_BOTONES - 1);
  ajustes.btnLento = argEntero("bLento", ajustes.btnLento, 0, NUM_BOTONES - 1);
  ajustes.btnCelebrar = argEntero("bCelebrar", ajustes.btnCelebrar, 0, NUM_BOTONES - 1);
  guardarAjustes();
  Serial.println("Ajustes guardados desde la web");
  responder(true, "✅ Ajustes guardados");
}

void paginaProbar() {
  String m = server.arg("m");
  int vel = (server.arg("d") == "atras") ? -128 : 128;  // Media velocidad
  pruebaIzq = (m == "izq" || m == "ambos") ? vel : 0;
  pruebaDer = (m == "der" || m == "ambos") ? vel : 0;
  pruebaHasta = millis() + 1000;
  controlarMotores(pruebaIzq, pruebaDer);
  responder(true, "Probando motores…");
}

void paginaCalibrar() {
  if (!hayMandoConectado()) {
    responder(false, "No hay mando conectado");
    return;
  }
  empezarCalibracion();
  responder(true, "🎯 Calibrando: no toques las palancas");
}

void paginaCelebrar() {
  empezarCelebracion(hayMandoConectado() ? mandoActivo : nullptr);
  responder(true, "🎉 ¡Celebración!");
}

void paginaVincular() {
  uint8_t mac[6];
  if (!textoAMac(server.arg("mac"), mac)) {
    responder(false, "MAC no válida. Usa el formato AA:BB:CC:DD:EE:FF");
    return;
  }
  String texto = macATexto(mac);
  if (buscarVinculado(mac) >= 0) {
    responder(false, texto + " ya estaba vinculado");
    return;
  }
  if (numVinculados >= MAX_VINCULADOS) {
    responder(false, "Ya hay " + String(MAX_VINCULADOS) + " mandos vinculados. Desvincula uno primero");
    return;
  }
  memcpy(vinculados[numVinculados++], mac, 6);
  guardarVinculados();
  if (texto == ultimoRechazadoMac) ultimoRechazadoMac = "";
  revisarMandos();  // Desconecta los que ya no están autorizados
  Serial.printf("Mando vinculado: %s\n", texto.c_str());
  responder(true, "🔗 " + texto + " vinculado");
}

void paginaDesvincular() {
  uint8_t mac[6];
  int i = textoAMac(server.arg("mac"), mac) ? buscarVinculado(mac) : -1;
  if (i < 0) {
    responder(false, "Ese mando no estaba vinculado");
    return;
  }
  for (int j = i; j < numVinculados - 1; j++) memcpy(vinculados[j], vinculados[j + 1], 6);
  numVinculados--;
  guardarVinculados();
  revisarMandos();
  Serial.printf("Mando desvinculado: %s\n", macATexto(mac).c_str());
  responder(true, macATexto(mac) + " desvinculado");
}

void paginaWifiOff() {
  responder(true, "WiFi apagado. Reinicia el robot para volver a encenderlo");
  delay(500);
  server.stop();
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_OFF);
  Serial.println("WiFi apagado desde la web");
}

void iniciarWiFi() {
  WiFi.mode(WIFI_AP);
  // Nota: no usar WiFi.setSleep(false); con Bluetooth activo el ESP32 lo necesita encendido.
  WiFi.softAP(WIFI_NOMBRE, WIFI_CLAVE);

  server.on("/", paginaInicio);
  server.on("/guardar", paginaGuardar);
  server.on("/probar", paginaProbar);
  server.on("/celebrar", paginaCelebrar);
  server.on("/config", paginaConfig);
  server.on("/calibrar", paginaCalibrar);
  server.on("/logo.png", paginaLogo);
  server.on("/vincular", paginaVincular);
  server.on("/desvincular", paginaDesvincular);
  server.on("/estado", paginaEstado);
  server.on("/wifi_off", paginaWifiOff);
  // Cualquier otra dirección (incluidas las que usa el celular para revisar si hay internet)
  // se redirige a la página: así Android/iPhone la abren solos al conectarse a la red.
  server.onNotFound([]() {
    Serial.printf("Web: %s%s -> redirigido a la página\n", server.hostHeader().c_str(), server.uri().c_str());
    server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/");
    server.send(302, "text/plain", "");
  });
  server.begin();
  dns.start(53, "*", WiFi.softAPIP());

  Serial.printf("WiFi: red \"%s\", clave \"%s\", abre http://%s\n", WIFI_NOMBRE, WIFI_CLAVE,
                WiFi.softAPIP().toString().c_str());
}

// ---------------- ARDUINO ----------------

void setup() {
  Serial.begin(115200);

  // Pines de dirección del TB6612 como salidas digitales
  pinMode(AIN1, OUTPUT);
  pinMode(AIN2, OUTPUT);
  pinMode(BIN1, OUTPUT);
  pinMode(BIN2, OUTPUT);

  pinMode(LED_AZUL, OUTPUT);
  digitalWrite(LED_AZUL, LOW);

  // PWM solo en PWMA y PWMB
  configurarPWM(PWMA, CANAL_A);
  configurarPWM(PWMB, CANAL_B);

  cargarAjustes();
  cargarVinculados();
  frenar();

  Serial.printf("Firmware Bluepad32: %s\n", BP32.firmwareVersion());
  const uint8_t* addr = BP32.localBdAddress();
  Serial.printf("Direccion BT del ESP32: %02X:%02X:%02X:%02X:%02X:%02X\n",
                addr[0], addr[1], addr[2], addr[3], addr[4], addr[5]);

  BP32.setup(&onConnectedController, &onDisconnectedController);

  // Si está activado, hay que poner el mando en modo emparejamiento en cada arranque,
  // pero evita problemas de reconexión.
  if (ajustes.olvidarMandos) {
    BP32.forgetBluetoothKeys();
  }

  // Sin esto, el touchpad del DS4/DualSense aparece como un "ratón" extra
  BP32.enableVirtualDevice(false);

  iniciarWiFi();

  Serial.println("Listo. Pon el mando en modo emparejamiento (PS4: Share+PS, PS5: Create+PS)");
}

void loop() {
  dns.processNextRequest();
  server.handleClient();

  // Lee los datos de todos los mandos
  bool hayDatos = BP32.update();
  expulsarNoAutorizados();

  actualizarCelebracion();

  // Mientras dura una prueba desde la web, el mando no mueve los motores
  if (pruebaHasta != 0) {
    if ((long)(millis() - pruebaHasta) >= 0) {
      pruebaHasta = 0;
      frenar();
    }
  } else {
    if (hayDatos) {
      procesarMandos();
    }

    // Seguridad: frena si no hay mando o si dejan de llegar datos
    if (!hayMandoConectado() || millis() - ultimoDato > (unsigned long)ajustes.timeoutMs) {
      frenar();
    }
  }

  delay(10);  // Cede tiempo a otras tareas (evita que salte el watchdog)
}
