// Zumo RC controlado desde Android con la app "Bluetooth RC Controller"
// + página de configuración por WiFi
// Blubelab · Bapesu — design by John Perez - Jayden
// Placa: esp32 -> ESP32 Dev Module (core esp32 3.x; también compila con 2.x)
//
// Emparejar: en el celular, Ajustes > Bluetooth > "Zumo_RC_bapesu".
// Después, en la app: engranaje > "Connect to car" > Zumo_RC_bapesu.
//
// CONFIGURACIÓN POR WIFI:
//   1. Conéctate a la red "Zumo_RC" con la clave "zumo1234"
//   2. Abre http://192.168.4.1 en el navegador
//   3. Cambia lo que necesites y pulsa "Guardar". Queda guardado aunque apagues el robot.
//   Los ajustes de motores (invertir, intercambiar, compensación) son los mismos
//   que usa el sketch del mando PS5 (zumo_RC.ino), así que la calibración se comparte.
//
// Comandos que manda la app:
//   F adelante   B atrás   L izquierda   R derecha   S parar
//   G adelante-izq   I adelante-der   H atrás-izq   J atrás-der
//   Al soltar una flecha manda S. Cada comando termina en '\n'.
//   Botones extra: X Y Z W U V 1 2 3 4 (se asignan a funciones desde la página WiFi)

#include <BluetoothSerial.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include "logo_bapesu.h"

#if !defined(CONFIG_BT_ENABLED) || !defined(CONFIG_BLUEDROID_ENABLED)
#error "Bluetooth clásico no disponible: usá una placa ESP32 (no S2/S3/C3)"
#endif

BluetoothSerial SerialBT;

const char *NOMBRE_BT = "Zumo_RC_bapesu";

// --- WIFI (clave fija) ---
const char *WIFI_NOMBRE = "Zumo_RC";
const char *WIFI_CLAVE = "zumo1234";  // Mínimo 8 caracteres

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

// Configuración de PWM
const int FRECUENCIA = 5000;
const int RESOLUCION = 8;  // Valores de PWM de 0 a 255

// ---------------- BOTONES EXTRA DE LA APP ----------------
const int NUM_BOTONES = 11;
const char *NOMBRES_BOTONES[NUM_BOTONES] = {
  "Ninguno", "X", "Y", "Z", "W", "U", "V", "1", "2", "3", "4"
};
const char LETRAS_BOTONES[NUM_BOTONES] = {
  0, 'X', 'Y', 'Z', 'W', 'U', 'V', '1', '2', '3', '4'
};

// ---------------- AJUSTES (se cambian desde la página web) ----------------
struct Ajustes {
  bool invertirIzq = false;    // El motor izquierdo gira al revés
  bool invertirDer = false;    // El motor derecho gira al revés
  bool intercambiar = false;   // Los motores A y B están cruzados (izq <-> der)
  bool invertirGiro = false;   // L y R giran al lado contrario
  int velocidadMax = 100;      // % velocidad normal
  int velocidadTurbo = 100;    // % con turbo activado
  int velocidadLento = 40;     // % con modo lento activado
  int fuerzaDiagonal = 33;     // % de la rueda interior en las diagonales (G, I, H, J)
  // Compensación por motor (%): baja la velocidad del motor más rápido para igualarlos
  int compIzqAdelante = 100;
  int compIzqAtras = 100;
  int compDerAdelante = 100;
  int compDerAtras = 100;
  // Botón de la app asignado a cada función (índice en NOMBRES_BOTONES)
  int btnFreno = 1;      // X
  int btnTurbo = 2;      // Y
  int btnLento = 3;      // Z
  int btnCelebrar = 4;   // W
};
Ajustes ajustes;

Preferences prefs;
WebServer server(80);
DNSServer dns;  // Portal cautivo: cualquier dirección lleva a la página del robot

// Estado del control
bool turboActivo = false;
bool lentoActivo = false;
char ultimoMovimiento = 'S';
bool appConectada = false;

// Prueba de motores desde la web
unsigned long pruebaHasta = 0;

// Celebración
const unsigned long DURACION_CELEBRACION = 3000;
unsigned long celebrarHasta = 0;

// ---------------- GUARDAR / CARGAR AJUSTES ----------------
// Mismo espacio "zumo" que el sketch del mando: los ajustes de motores se comparten.
// Los botones usan claves propias ("a...") porque la app tiene otros botones.

void cargarAjustes() {
  prefs.begin("zumo", true);
  ajustes.invertirIzq = prefs.getBool("invIzq", false);
  ajustes.invertirDer = prefs.getBool("invDer", false);
  ajustes.intercambiar = prefs.getBool("swap", false);
  ajustes.invertirGiro = prefs.getBool("invGiro", false);
  ajustes.velocidadMax = prefs.getInt("velMax", 100);
  ajustes.velocidadTurbo = prefs.getInt("velTurbo", 100);
  ajustes.velocidadLento = prefs.getInt("velLento", 40);
  ajustes.fuerzaDiagonal = prefs.getInt("aDiag", 33);
  ajustes.compIzqAdelante = prefs.getInt("cIzqAd", 100);
  ajustes.compIzqAtras = prefs.getInt("cIzqAt", 100);
  ajustes.compDerAdelante = prefs.getInt("cDerAd", 100);
  ajustes.compDerAtras = prefs.getInt("cDerAt", 100);
  ajustes.btnFreno = prefs.getInt("aFreno", 1);
  ajustes.btnTurbo = prefs.getInt("aTurbo", 2);
  ajustes.btnLento = prefs.getInt("aLento", 3);
  ajustes.btnCelebrar = prefs.getInt("aCelebrar", 4);
  prefs.end();
}

void guardarAjustes() {
  prefs.begin("zumo", false);
  prefs.putBool("invIzq", ajustes.invertirIzq);
  prefs.putBool("invDer", ajustes.invertirDer);
  prefs.putBool("swap", ajustes.intercambiar);
  prefs.putBool("invGiro", ajustes.invertirGiro);
  prefs.putInt("velMax", ajustes.velocidadMax);
  prefs.putInt("velTurbo", ajustes.velocidadTurbo);
  prefs.putInt("velLento", ajustes.velocidadLento);
  prefs.putInt("aDiag", ajustes.fuerzaDiagonal);
  prefs.putInt("cIzqAd", ajustes.compIzqAdelante);
  prefs.putInt("cIzqAt", ajustes.compIzqAtras);
  prefs.putInt("cDerAd", ajustes.compDerAdelante);
  prefs.putInt("cDerAt", ajustes.compDerAtras);
  prefs.putInt("aFreno", ajustes.btnFreno);
  prefs.putInt("aTurbo", ajustes.btnTurbo);
  prefs.putInt("aLento", ajustes.btnLento);
  prefs.putInt("aCelebrar", ajustes.btnCelebrar);
  prefs.end();
}

// ---------------- PWM (compatible con core ESP32 2.x y 3.x) ----------------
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

// ---------------- CELEBRACIÓN ----------------

void empezarCelebracion() {
  celebrarHasta = millis() + DURACION_CELEBRACION;
  Serial.println("¡Celebración!");
}

// Se llama en cada vuelta de loop(): parpadea el LED azul
void actualizarCelebracion() {
  if (celebrarHasta == 0) return;
  unsigned long ahora = millis();
  if ((long)(ahora - celebrarHasta) >= 0) {
    celebrarHasta = 0;
    digitalWrite(LED_AZUL, LOW);
    return;
  }
  digitalWrite(LED_AZUL, (ahora / 100) % 2 ? HIGH : LOW);
}

// ---------------- CONTROL ----------------

// Velocidad (0-255) según el modo activo: lento tiene prioridad sobre turbo
int velocidadActual() {
  int porcentaje = ajustes.velocidadMax;
  if (lentoActivo) porcentaje = ajustes.velocidadLento;
  else if (turboActivo) porcentaje = ajustes.velocidadTurbo;
  return 255 * porcentaje / 100;
}

// Ejecuta un comando de movimiento (F B L R G I H J S)
void aplicarMovimiento(char c) {
  int v = velocidadActual();
  int medio = v * ajustes.fuerzaDiagonal / 100;  // Rueda interior en las diagonales

  // Invertir giro: cambia izquierda por derecha
  if (ajustes.invertirGiro) {
    switch (c) {
      case 'L': c = 'R'; break;
      case 'R': c = 'L'; break;
      case 'G': c = 'I'; break;
      case 'I': c = 'G'; break;
      case 'H': c = 'J'; break;
      case 'J': c = 'H'; break;
    }
  }

  switch (c) {
    case 'F': controlarMotores(v, v);        break;
    case 'B': controlarMotores(-v, -v);      break;
    case 'L': controlarMotores(-v, v);       break;  // Giro sobre su eje
    case 'R': controlarMotores(v, -v);       break;
    case 'G': controlarMotores(medio, v);    break;  // Adelante-izquierda
    case 'I': controlarMotores(v, medio);    break;  // Adelante-derecha
    case 'H': controlarMotores(-medio, -v);  break;  // Atrás-izquierda
    case 'J': controlarMotores(-v, -medio);  break;  // Atrás-derecha
    default:  frenar();                      break;  // 'S': se suelta la flecha
  }
}

// ¿El carácter recibido corresponde al botón asignado? (acepta mayúscula o minúscula)
bool esBoton(char c, int boton) {
  char letra = LETRAS_BOTONES[boton];
  return letra != 0 && (c == letra || c == tolower(letra));
}

// La app de Android solo manda un carácter al tocar un botón (no "mantenido"),
// así que turbo y lento se encienden y apagan con cada toque.
// Si la app manda minúscula (ej. 'y') al apagar un botón, se toma como "apagar".
void procesarBoton(char c) {
  bool apagar = (c >= 'a' && c <= 'z');

  if (esBoton(c, ajustes.btnFreno)) {
    ultimoMovimiento = 'S';
    frenoActivo();  // Queda frenado hasta el próximo movimiento
    Serial.println("Freno");
  } else if (esBoton(c, ajustes.btnTurbo)) {
    turboActivo = apagar ? false : !turboActivo;
    if (turboActivo) lentoActivo = false;
    Serial.printf("Turbo %s\n", turboActivo ? "ON" : "OFF");
    if (ultimoMovimiento != 'S') aplicarMovimiento(ultimoMovimiento);  // Cambia la velocidad ya
  } else if (esBoton(c, ajustes.btnLento)) {
    lentoActivo = apagar ? false : !lentoActivo;
    if (lentoActivo) turboActivo = false;
    Serial.printf("Modo lento %s\n", lentoActivo ? "ON" : "OFF");
    if (ultimoMovimiento != 'S') aplicarMovimiento(ultimoMovimiento);
  } else if (esBoton(c, ajustes.btnCelebrar)) {
    if (!apagar) empezarCelebracion();
  }
}

void procesarComando(char c) {
  if (pruebaHasta != 0) return;  // Durante una prueba desde la web se ignora la app

  switch (c) {
    case 'F': case 'B': case 'L': case 'R':
    case 'G': case 'I': case 'H': case 'J': case 'S':
      ultimoMovimiento = c;
      aplicarMovimiento(c);
      break;
    case '\n': case '\r':
      break;
    default:
      procesarBoton(c);
      break;
  }
}

// Frenado de seguridad si el celular se desconecta
void eventoBluetooth(esp_spp_cb_event_t evento, esp_spp_cb_param_t *param) {
  if (evento == ESP_SPP_SRV_OPEN_EVT) {
    Serial.println("App conectada");
    appConectada = true;
  } else if (evento == ESP_SPP_CLOSE_EVT) {
    Serial.println("App desconectada: frenando");
    appConectada = false;
    ultimoMovimiento = 'S';
    frenar();
  }
}

// ---------------- PÁGINA WEB ----------------
// La página es fija (se guarda en la flash) y pide los datos al robot en JSON:
//   /config  -> ajustes guardados        /estado -> app conectada, turbo, lento, movimiento
// Así no se arma el HTML en RAM en cada visita.

const char PAGINA[] PROGMEM = R"rawliteral(<!DOCTYPE html><html lang="es"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover"><title>Zumo RC · App</title>
<style>
:root{--bg:#0f1115;--card:#181b22;--line:#262a33;--txt:#e8eaf0;--sub:#8b93a5;--acc:#3ddc97;--red:#ff5c5c;--blue:#4c8dff;--org:#ffa53d}
*{box-sizing:border-box}body{margin:0;font-family:system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;background:var(--bg);color:var(--txt);padding-bottom:150px}
header{position:sticky;top:0;background:rgba(15,17,21,.95);padding:12px 16px;display:flex;align-items:center;justify-content:space-between;border-bottom:1px solid var(--line);z-index:5}
header h1{font-size:1.05em;margin:0;line-height:1.1}.marca{display:flex;align-items:center;gap:10px}.logo{height:26px;width:auto}.marca small{color:var(--sub);font-size:.72em;letter-spacing:.08em;text-transform:uppercase}
footer{text-align:center;color:var(--sub);font-size:.78em;padding:18px 0 8px;line-height:1.7}footer img{height:22px;opacity:.85}footer b{color:var(--txt)}
.pill{font-size:.8em;padding:4px 10px;border-radius:99px;background:var(--line)}
.pill.on{background:rgba(61,220,151,.15);color:var(--acc)}.pill.off{background:rgba(255,92,92,.12);color:var(--red)}
main{max-width:520px;margin:auto;padding:12px}.tab{display:none}.tab.act{display:block}
.card{background:var(--card);border:1px solid var(--line);border-radius:14px;padding:14px;margin-bottom:12px}
.card h2{font-size:.78em;text-transform:uppercase;letter-spacing:.07em;color:var(--sub);margin:0 0 8px}
.row{display:flex;align-items:center;justify-content:space-between;gap:10px;padding:10px 0}
.row+.row,.sl+.sl,.row+.sl,.sl+.row{border-top:1px solid var(--line)}
.hint{color:var(--sub);font-size:.82em;margin:2px 0 8px}
select{background:var(--bg);color:var(--txt);border:1px solid var(--line);border-radius:8px;padding:8px;font-size:.95em;max-width:60%}
.sl{padding:10px 0}.sl .top{display:flex;justify-content:space-between;margin-bottom:6px}.sl b{color:var(--acc);font-variant-numeric:tabular-nums}
input[type=range]{width:100%;accent-color:var(--acc)}
.sw{appearance:none;-webkit-appearance:none;width:46px;height:26px;border-radius:99px;background:var(--line);position:relative;cursor:pointer;flex:none;transition:.2s;margin:0}
.sw::after{content:"";position:absolute;top:3px;left:3px;width:20px;height:20px;border-radius:50%;background:#fff;transition:.2s}
.sw:checked{background:var(--acc)}.sw:checked::after{left:23px}
.btn{border:0;border-radius:10px;padding:12px;font-size:.95em;font-weight:600;color:#fff;background:#2b303b;cursor:pointer;width:100%}
.btn:active{opacity:.7}.btn.pri{background:var(--acc);color:#06281a}.btn.red{background:var(--red)}.btn.blue{background:var(--blue)}
.grid3{display:grid;grid-template-columns:repeat(3,1fr);gap:8px}.lbl{font-size:.8em;color:var(--sub);margin:12px 0 6px}
nav{position:fixed;bottom:0;left:0;right:0;background:var(--card);border-top:1px solid var(--line);display:flex;justify-content:space-around;padding:6px 0 calc(6px + env(safe-area-inset-bottom));z-index:5}
nav button{background:none;border:0;color:var(--sub);font-size:.72em;display:flex;flex-direction:column;align-items:center;gap:2px;padding:4px 12px;cursor:pointer}
nav button span{font-size:1.45em}nav button.act{color:var(--acc)}
#savebar{position:fixed;left:12px;right:12px;bottom:74px;max-width:496px;margin:auto;display:none;gap:8px;z-index:6}
#savebar.show{display:flex}#savebar .btn{box-shadow:0 4px 16px rgba(0,0,0,.5)}
#toast{position:fixed;top:60px;left:50%;transform:translateX(-50%);background:#2b303b;padding:10px 16px;border-radius:10px;font-size:.9em;opacity:0;transition:.3s;pointer-events:none;z-index:9;max-width:90%;text-align:center}
#toast.show{opacity:1}
.pad{display:grid;grid-template-columns:repeat(3,52px);grid-template-rows:repeat(3,52px);gap:6px;justify-content:center;margin:6px 0}
.pad div{border-radius:10px;background:var(--bg);border:1px solid var(--line);display:flex;align-items:center;justify-content:center;font-size:1.3em;color:#4a5163;transition:.1s}
.pad div.on{background:var(--acc);color:#06281a;border-color:var(--acc)}
.chips{display:flex;flex-wrap:wrap;gap:6px;justify-content:center}.chip{padding:5px 12px;border-radius:99px;font-size:.82em;background:var(--line);color:var(--sub)}
.chip.t{background:rgba(255,92,92,.15);color:var(--red)}.chip.l{background:rgba(76,141,255,.15);color:var(--blue)}
.mono{font-family:ui-monospace,Consolas,monospace;font-size:.88em;color:var(--sub)}
</style></head><body>
<header><div class="marca"><img src="/logo.png" alt="Bapesu" class="logo"><div><h1>Zumo RC</h1><small>Blubelab · App</small></div></div><span id="hdr" class="pill off">Conectando…</span></header>
<main>

<section class="tab act" id="t-inicio">
<div class="card"><h2>Estado</h2>
<div class="row"><span>App Android</span><span id="e-app">—</span></div>
<div class="row"><span>Bluetooth</span><span id="e-bt" class="mono">—</span></div></div>
<div class="card"><h2>App en vivo</h2>
<p class="hint">Se ilumina la flecha que está mandando la app.</p>
<div class="pad"><div id="p-G">↖</div><div id="p-F">↑</div><div id="p-I">↗</div><div id="p-L">←</div><div id="p-S">■</div><div id="p-R">→</div><div id="p-H">↙</div><div id="p-B">↓</div><div id="p-J">↘</div></div>
<div class="chips" id="chips"></div></div>
<div class="card"><h2>Acciones</h2><button class="btn blue" onclick="act('/celebrar')">🎉 Probar celebración</button></div>
</section>

<section class="tab" id="t-control">
<div class="card"><h2>Velocidades</h2><div id="c-vel"></div></div>
<div class="card"><h2>Botones de la app</h2><p class="hint">Turbo y modo lento se encienden con un toque y se apagan con otro.</p><div id="c-btn"></div></div>
<div class="card"><h2>Giro</h2><div id="c-giro"></div></div>
</section>

<section class="tab" id="t-motores">
<div class="card"><h2>Probar motores</h2><p class="hint">Mueve ese lado 1 s a media velocidad, ya con la compensación. Levanta el robot antes.</p>
<div class="lbl">Adelante</div><div class="grid3"><button class="btn" onclick="probar('izq')">Izq.</button><button class="btn" onclick="probar('ambos')">Ambos</button><button class="btn" onclick="probar('der')">Der.</button></div>
<div class="lbl">Atrás</div><div class="grid3"><button class="btn" onclick="probar('izq',1)">Izq.</button><button class="btn" onclick="probar('ambos',1)">Ambos</button><button class="btn" onclick="probar('der',1)">Der.</button></div></div>
<div class="card"><h2>Dirección de los motores</h2><div id="c-dir"></div></div>
<div class="card"><h2>Compensación de velocidad</h2><p class="hint">Deja en 100 el motor más lento y baja el más rápido hasta que vayan parejos.</p><div id="c-comp"></div></div>
</section>

<section class="tab" id="t-sistema">
<div class="card"><h2>Conectar la app</h2><p class="hint">1. En el celular: Ajustes › Bluetooth › empareja <b id="s-bt"></b>.<br>2. En la app: engranaje › <i>Connect to car</i> › elige el robot.</p></div>
<div class="card"><h2>Calibración compartida</h2><p class="hint">Los ajustes de motores (invertir, intercambiar, compensación y velocidades) son los mismos que usa el sketch del mando PS5.</p></div>
<div class="card"><h2>Sistema</h2><button class="btn red" onclick="wifiOff()">Apagar WiFi hasta reiniciar</button></div>
</section>
<footer><img src="/logo.png" alt="Bapesu"><br><b>Blubelab</b> · Zumo RC<br>design by <b>John Perez - Jayden</b></footer>
</main>

<div id="savebar"><button class="btn" onclick="cargar()">Descartar</button><button class="btn pri" onclick="guardar()">Guardar cambios</button></div>
<div id="toast"></div>
<nav><button class="act" data-t="inicio"><span>🏠</span>Inicio</button><button data-t="control"><span>📱</span>Control</button><button data-t="motores"><span>⚙️</span>Motores</button><button data-t="sistema"><span>🔧</span>Sistema</button></nav>

<script>
const $=id=>document.getElementById(id);
let tab='inicio';
const sl=(id,t,u,mn,mx,st)=>`<div class="sl"><div class="top"><span>${t}</span><b id="v-${id}"></b></div><input type="range" id="${id}" min="${mn}" max="${mx}" step="${st}" data-u="${u}"></div>`;
const sw=(id,t)=>`<div class="row"><span>${t}</span><input type="checkbox" class="sw" id="${id}"></div>`;
const se=(id,t)=>`<div class="row"><span>${t}</span><select id="${id}"></select></div>`;
$('c-vel').innerHTML=sl('velMax','Normal','%',10,100,5)+sl('velTurbo','Con turbo','%',10,100,5)+sl('velLento','Modo lento','%',10,100,5)+sl('diag','Rueda interior en diagonales','%',0,100,5);
$('c-btn').innerHTML=se('bFreno','🛑 Freno en seco')+se('bTurbo','🚀 Turbo')+se('bLento','🐢 Modo lento')+se('bCelebrar','🎉 Celebración');
$('c-giro').innerHTML=sw('invGiro','Invertir giro (izquierda ↔ derecha)');
$('c-dir').innerHTML=sw('invIzq','Invertir motor izquierdo')+sw('invDer','Invertir motor derecho')+sw('swap','Intercambiar izquierdo y derecho');
$('c-comp').innerHTML=sl('cIzqAd','Izquierdo adelante','%',50,100,1)+sl('cIzqAt','Izquierdo atrás','%',50,100,1)+sl('cDerAd','Derecho adelante','%',50,100,1)+sl('cDerAt','Derecho atrás','%',50,100,1);
const CAMPOS=['velMax','velTurbo','velLento','diag','bFreno','bTurbo','bLento','bCelebrar','invGiro','invIzq','invDer','swap','cIzqAd','cIzqAt','cDerAd','cDerAt'];

function upd(e){if(e.type=='range')$('v-'+e.id).textContent=e.value+(e.dataset.u?' '+e.dataset.u:'');}
function sucio(v){$('savebar').classList.toggle('show',v);}
['input','change'].forEach(ev=>document.addEventListener(ev,e=>{if(CAMPOS.includes(e.target.id)){upd(e.target);sucio(true);}}));
function toast(m){if(!m)return;const t=$('toast');t.textContent=m;t.classList.add('show');clearTimeout(t.h);t.h=setTimeout(()=>t.classList.remove('show'),2600);}
async function act(u){try{const r=await(await fetch(u)).json();toast(r.msg);return r;}catch(e){toast('Sin conexión con el robot');}}

async function cargar(){
 try{const d=await(await fetch('/config')).json();
 if(!$('bFreno').options.length)['bFreno','bTurbo','bLento','bCelebrar'].forEach(k=>d.botones.forEach((b,i)=>$(k).add(new Option(b,i))));
 CAMPOS.forEach(k=>{const e=$(k);if(e.type=='checkbox')e.checked=!!d[k];else e.value=d[k];upd(e);});
 sucio(false);}catch(e){setTimeout(cargar,1500);}
}
async function guardar(){
 const p=new URLSearchParams();
 CAMPOS.forEach(k=>{const e=$(k);if(e.type=='checkbox'){if(e.checked)p.append(k,'1');}else p.append(k,e.value);});
 const r=await act('/guardar?'+p);if(r&&r.ok)cargar();
}
function probar(m,atras){act('/probar?m='+m+(atras?'&d=atras':''));}
function wifiOff(){if(confirm('Se apaga el WiFi hasta reiniciar el robot. ¿Seguro?'))act('/wifi_off');}

document.querySelectorAll('nav button').forEach(b=>b.onclick=()=>{tab=b.dataset.t;
 document.querySelectorAll('nav button').forEach(x=>x.classList.toggle('act',x==b));
 document.querySelectorAll('.tab').forEach(s=>s.classList.toggle('act',s.id=='t-'+tab));window.scrollTo(0,0);});

async function estado(){
 try{const d=await(await fetch('/estado')).json();
 const h=$('hdr');h.className='pill '+(d.app?'on':'off');h.textContent=d.app?'📱 App conectada':'Sin app';
 $('e-app').textContent=d.app?'Conectada':'Sin conectar';$('e-bt').textContent=d.bt;$('s-bt').textContent=d.bt;
 'GFILSRHBJ'.split('').forEach(k=>$('p-'+k).classList.toggle('on',d.mov==k));
 $('chips').innerHTML=(d.turbo?'<span class="chip t">🚀 Turbo</span>':'')+(d.lento?'<span class="chip l">🐢 Lento</span>':'')+(!d.turbo&&!d.lento?'<span class="chip">Velocidad normal</span>':'');
 }catch(e){$('hdr').className='pill off';$('hdr').textContent='Sin conexión';}
}
async function bucle(){await estado();setTimeout(bucle,tab=='inicio'?300:1500);}
cargar();bucle();
</script></body></html>)rawliteral";

void paginaInicio() {
  Serial.println("Web: alguien abrió la página");
  server.send_P(200, "text/html", PAGINA);
}

// Logo de Bapesu (el navegador lo guarda en caché un día)
void paginaLogo() {
  server.sendHeader("Cache-Control", "max-age=86400");
  server.send_P(200, "image/png", (const char *)LOGO_BAPESU, LOGO_BAPESU_LEN);
}

// Respuesta corta en JSON para las acciones de la página: {"ok":true,"msg":"..."}
void responder(bool ok, const String &mensaje) {
  server.send(200, "application/json",
              String("{\"ok\":") + (ok ? "true" : "false") + ",\"msg\":\"" + mensaje + "\"}");
}

// Ajustes guardados (los usa la página para llenar los controles)
void paginaConfig() {
  String j = "{";
  j += "\"velMax\":" + String(ajustes.velocidadMax);
  j += ",\"velTurbo\":" + String(ajustes.velocidadTurbo);
  j += ",\"velLento\":" + String(ajustes.velocidadLento);
  j += ",\"diag\":" + String(ajustes.fuerzaDiagonal);
  j += ",\"bFreno\":" + String(ajustes.btnFreno);
  j += ",\"bTurbo\":" + String(ajustes.btnTurbo);
  j += ",\"bLento\":" + String(ajustes.btnLento);
  j += ",\"bCelebrar\":" + String(ajustes.btnCelebrar);
  j += ",\"invGiro\":" + String(ajustes.invertirGiro);
  j += ",\"invIzq\":" + String(ajustes.invertirIzq);
  j += ",\"invDer\":" + String(ajustes.invertirDer);
  j += ",\"swap\":" + String(ajustes.intercambiar);
  j += ",\"cIzqAd\":" + String(ajustes.compIzqAdelante);
  j += ",\"cIzqAt\":" + String(ajustes.compIzqAtras);
  j += ",\"cDerAd\":" + String(ajustes.compDerAdelante);
  j += ",\"cDerAt\":" + String(ajustes.compDerAtras);
  j += ",\"botones\":[";
  for (int i = 0; i < NUM_BOTONES; i++) {
    if (i) j += ",";
    j += String("\"") + NOMBRES_BOTONES[i] + "\"";
  }
  j += "]}";
  server.send(200, "application/json", j);
}

// Estado en vivo: app conectada, turbo, lento y último movimiento
void paginaEstado() {
  String j = String("{\"app\":") + (appConectada ? "true" : "false");
  j += String(",\"turbo\":") + (turboActivo ? "true" : "false");
  j += String(",\"lento\":") + (lentoActivo ? "true" : "false");
  j += String(",\"mov\":\"") + ultimoMovimiento + "\"";
  j += String(",\"bt\":\"") + NOMBRE_BT + "\"}";
  server.send(200, "application/json", j);
}

int argEntero(const char *nombre, int actual, int minimo, int maximo) {
  if (!server.hasArg(nombre)) return actual;
  return constrain(server.arg(nombre).toInt(), minimo, maximo);
}

void paginaGuardar() {
  ultimoMovimiento = 'S';
  frenar();
  ajustes.invertirIzq = server.hasArg("invIzq");
  ajustes.invertirDer = server.hasArg("invDer");
  ajustes.intercambiar = server.hasArg("swap");
  ajustes.invertirGiro = server.hasArg("invGiro");
  ajustes.velocidadMax = argEntero("velMax", ajustes.velocidadMax, 10, 100);
  ajustes.velocidadTurbo = argEntero("velTurbo", ajustes.velocidadTurbo, 10, 100);
  ajustes.velocidadLento = argEntero("velLento", ajustes.velocidadLento, 10, 100);
  ajustes.fuerzaDiagonal = argEntero("diag", ajustes.fuerzaDiagonal, 0, 100);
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
  int izq = (m == "izq" || m == "ambos") ? vel : 0;
  int der = (m == "der" || m == "ambos") ? vel : 0;
  ultimoMovimiento = 'S';
  pruebaHasta = millis() + 1000;
  controlarMotores(izq, der);
  responder(true, "Probando motores…");
}

void paginaCelebrar() {
  empezarCelebracion();
  responder(true, "🎉 ¡Celebración!");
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
  server.on("/estado", paginaEstado);
  server.on("/logo.png", paginaLogo);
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

// ---------------- DEPURACIÓN ----------------
// true: muestra en el Monitor Serie (115200) cada byte que manda la app.
// MOVER_MOTORES en false deja el robot quieto mientras mirás los datos.
const bool DEBUG_BT = false;
const bool MOVER_MOTORES = true;

// Muestra un paquete: cada byte como carácter, hexadecimal y decimal
void mostrarPaquete(const uint8_t *datos, int largo) {
  Serial.printf("[%7lu ms] %d byte(s): ", millis(), largo);
  for (int i = 0; i < largo; i++) {
    uint8_t b = datos[i];
    if (b >= 32 && b < 127) {
      Serial.printf("'%c'(0x%02X=%u) ", b, b, b);
    } else {
      Serial.printf("(0x%02X=%u) ", b, b);
    }
  }
  Serial.print(" | texto: \"");
  for (int i = 0; i < largo; i++) {
    uint8_t b = datos[i];
    if (b == '\n') Serial.print("\\n");
    else if (b == '\r') Serial.print("\\r");
    else if (b >= 32 && b < 127) Serial.write(b);
    else Serial.print('.');
  }
  Serial.println("\"");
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
  frenar();

  SerialBT.register_callback(eventoBluetooth);
  SerialBT.begin(NOMBRE_BT);
  Serial.printf("Bluetooth listo. Buscá \"%s\" en el celular\n", NOMBRE_BT);

  iniciarWiFi();
}

void loop() {
  dns.processNextRequest();
  server.handleClient();
  actualizarCelebracion();

  // Fin de la prueba de motores desde la web
  if (pruebaHasta != 0 && (long)(millis() - pruebaHasta) >= 0) {
    pruebaHasta = 0;
    frenar();
  }

  if (SerialBT.available()) {
    // Junta los bytes que llegan juntos en un mismo paquete
    uint8_t paquete[64];
    int largo = 0;
    unsigned long ultimo = millis();
    while (largo < (int)sizeof(paquete) && millis() - ultimo < 3) {
      if (SerialBT.available()) {
        paquete[largo++] = SerialBT.read();
        ultimo = millis();
      }
    }

    if (DEBUG_BT) mostrarPaquete(paquete, largo);

    if (MOVER_MOTORES) {
      for (int i = 0; i < largo; i++) procesarComando(paquete[i]);
    }
  }
  delay(1);
}
