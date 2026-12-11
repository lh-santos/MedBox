#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <DHT.h>
#include <HX711.h>
#include <time.h>


/*------------------ Configuração ------------------*/

const char* WIFI_SSID = "luis";   
const char* WIFI_PASS = "print();";

const bool USA_DHT     = false; 
const bool USA_BALANCA = false;   
const char* FIREBASE_URL  = "https://medbox-iot-7d0c0-default-rtdb.firebaseio.com";
const char* FIREBASE_API_KEY = "AIzaSyDOahCPljqTdhq4NhRm-ty8EqM-9jut2fo"; 
const char* FIREBASE_EMAIL   = "Medbox.dispositivo@gmail.com";     
const char* FIREBASE_SENHA   = "123456";
const char* USUARIO_ID     = "VApzsWjVK2M1oxQWAkZ318GAaAG2";   
const char* DISPOSITIVO_ID = "medbox01";

const char* TZ_POSIX = "<-03>3";    

const uint8_t  GAVETA_UNICA = 1;
const uint8_t  TOL_MIN   = 15;    
const uint8_t  PRAZO_MIN = 60;       
const uint32_t INTERVALO_SENSOR_MS = 10000;
const uint32_t INTERVALO_ENVIO_MS  = 30000;
const uint32_t INTERVALO_MEDS_MS   = 60000;

/*------------------ Balança (configuráveis) ------------------*/


const float CAL_FATOR_PADRAO = 1.0f;
const float LIMITE_RETIRADA_G = 2.0f;
const float    ESTAB_TOL_G           = 1.0f;
const uint8_t  ESTAB_AMOSTRAS        = 10;     
const uint32_t INTERVALO_BALANCA_MS  = 100;     
const uint32_t BALANCA_TIMEOUT_MS    = 3000;    

/*------------------ Pinagem ------------------*/

const uint8_t PIN_LED    = 2;
const uint8_t PIN_BTN    = 12;
const uint8_t PIN_BUZZER = 4;
const uint8_t PIN_DHT    = 14; 
const uint8_t PIN_HX_DT  = 33;  
const uint8_t PIN_HX_SCK = 32;   
const uint8_t PIN_SERVO  = 13;   

const uint8_t SERVO_ANG_FECHADO = 0;
const uint8_t SERVO_ANG_ABERTO  = 90;

DHT dht(PIN_DHT, DHT22);
HX711 balanca;
Preferences prefs;

/*------------------ Dados em memória ------------------*/

struct Medicamento {
  char     id[24];
  char     nome[24];
  uint8_t  gaveta;        
  uint8_t  nHor;
  uint16_t hor[4];          
  uint8_t  dias;           
  bool     ativo;
  uint32_t ultimoDia[4];    
};

const uint8_t MAX_MED = 12;
Medicamento meds[MAX_MED];
uint8_t nMeds = 0;
uint8_t medsIgnorados = 0;  

enum Estado : uint8_t { PENDENTE, CONFIRMADO, ATRASADO, NAO_CONFIRMADO };
const char* ESTADO_TXT[] = {"pendente", "confirmado", "atrasado", "nao_confirmado"};

enum Metodo : uint8_t { MET_NENHUM, MET_BOTAO, MET_BALANCA };
const char* METODO_TXT[] = {"", "botao", "balanca"};

struct Ocorrencia {
  bool    usada;
  char    id[48];
  char    medId[24];
  char    nome[24];
  uint8_t gaveta;
  time_t  prog;    
  time_t  conf;            
  Estado  estado;
  Metodo  metodo;         
  bool    refValida;       
  float   pesoRef;          
  bool    pesoFinalValido;
  float   pesoFinal;        
  bool    sujo;            
  bool    alertaSujo;       
};

const uint8_t MAX_OCC = 10;
Ocorrencia occ[MAX_OCC];

float ultimaTemp = NAN, ultimaUmid = NAN;
bool  wifiBloqueado = false;
bool  ntpIniciado = false;
String linhaSerial;

/*------------------ Estado da balança ------------------*/

bool     balancaIniciada = false;   // HX711 respondeu no boot e a tara foi feita
bool     balancaViva = false;       // há leituras recentes
bool     calibrada = false;         // fator vindo de calibração salva
float    fatorCal = CAL_FATOR_PADRAO;
float    amostras[ESTAB_AMOSTRAS];   // janela circular
uint8_t  nAmostras = 0, idxAmostra = 0;
float    pesoAtual = NAN;           // média da janela (g)
bool     estavel = false;           // janela atual estável
float    pesoEstavel = NAN;         // última média considerada estável (g)
long     ultimoBruto = 0;
uint32_t ultimaLeituraBal = 0;

/*------------------ Utilitários ------------------*/

bool horaValida() { return time(nullptr) > 1700000000; }

void isoTime(time_t t, char* out, size_t n) {
  struct tm tmv;
  localtime_r(&t, &tmv);
  strftime(out, n, "%Y-%m-%dT%H:%M:%S-03:00", &tmv);
}

uint16_t hhmm(const char* s) {
  int h = 0, m = 0;
  if (!s || sscanf(s, "%d:%d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59) return 0xFFFF;
  return h * 60 + m;
}

bool fbAtivo() { return strlen(FIREBASE_URL) > 10; }

float arred1(float x) { return roundf(x * 10.0f) / 10.0f; }

/*------------------ Buzzer (compatível com núcleo 2.x e 3.x) ------------------*/

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void buzzerIniciar()        { ledcAttach(PIN_BUZZER, 2000, 8); ledcWriteTone(PIN_BUZZER, 0); }
void buzzerTom(uint32_t hz) { ledcWriteTone(PIN_BUZZER, hz); }
#else
void buzzerIniciar()        { ledcSetup(0, 2000, 8); ledcAttachPin(PIN_BUZZER, 0); ledcWriteTone(0, 0); }
void buzzerTom(uint32_t hz) { ledcWriteTone(0, hz); }
#endif

/*------------------ Servo da porta (PWM 50 Hz via LEDC, sem biblioteca extra) ------------------*/

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void servoIniciar()           { ledcAttach(PIN_SERVO, 50, 14); }
void servoDuty(uint32_t duty) { ledcWrite(PIN_SERVO, duty); }
#else
void servoIniciar()           { ledcSetup(2, 50, 14); ledcAttachPin(PIN_SERVO, 2); }   // canal 2: não divide timer com o buzzer (canal 0)
void servoDuty(uint32_t duty) { ledcWrite(2, duty); }
#endif

void servoAngulo(uint8_t ang) {
  uint32_t us = 500 + (uint32_t)ang * 2000 / 180;      // pulso de 0,5 a 2,5 ms
  servoDuty((uint64_t)us * 16383 / 20000);             // período de 20 ms, 14 bits
}

/*------------------ Agenda de medicamentos ------------------*/

void chaveUltimo(char* k, const char* id, uint16_t h) {
  uint32_t x = 5381;
  for (const char* p = id; *p; p++) x = x * 33 + (uint8_t)*p;
  snprintf(k, 16, "u%08lx%04x", (unsigned long)x, h);
}

bool addMed(Medicamento* arr, uint8_t& n, const char* id, const char* nome, uint8_t g,
            const uint16_t* hs, uint8_t nh, uint8_t dias, bool ativo) {
  if (g != GAVETA_UNICA) { medsIgnorados++; return false; }   // só a gaveta 1 existe
  if (n >= MAX_MED) return false;
  Medicamento& m = arr[n];
  memset(&m, 0, sizeof m);
  strlcpy(m.id, id, sizeof m.id);
  strlcpy(m.nome, nome, sizeof m.nome);
  m.gaveta = g;
  m.dias = dias;
  m.ativo = ativo;
  for (uint8_t i = 0; i < nh && m.nHor < 4; i++)
    if (hs[i] != 0xFFFF) m.hor[m.nHor++] = hs[i];
  for (uint8_t j = 0; j < m.nHor; j++) {
    char k[16];
    chaveUltimo(k, m.id, m.hor[j]);
    m.ultimoDia[j] = prefs.getULong(k, 0);
  }
  n++;
  return true;
}

// Agenda de demonstração (usada até chegar a primeira sincronização)
void carregarPadrao() {
  nMeds = 0;
  uint16_t a[] = {hhmm("08:00"), hhmm("20:00")};
  uint16_t b[] = {hhmm("07:30"), hhmm("13:00"), hhmm("19:30")};
  addMed(meds, nMeds, "med1", "Losartana",  1, a, 2, 0x7F, true);
  addMed(meds, nMeds, "med2", "Metformina", 1, b, 3, 0x7F, true);
}


bool aplicarJson(const String& json) {
  JsonDocument doc;
  if (deserializeJson(doc, json)) return false;
  if (!doc.is<JsonObject>()) return false;

  Medicamento novo[MAX_MED] = {};
  uint8_t nn = 0;
  medsIgnorados = 0;
  for (JsonPair kv : doc.as<JsonObject>()) {
    JsonObject o = kv.value().as<JsonObject>();
    if (o.isNull()) continue;
    uint16_t hs[4];
    uint8_t nh = 0;
    for (JsonVariant v : o["horarios"].as<JsonArray>())
      if (nh < 4) hs[nh++] = hhmm(v.as<const char*>());
    uint8_t dias = 0;
    for (JsonVariant v : o["diasSemana"].as<JsonArray>()) {
      int dia = v | -1;
      if (dia >= 0 && dia <= 6) dias |= (1 << dia);
    }
    addMed(novo, nn, kv.key().c_str(), o["nome"] | "Medicamento",
           o["gaveta"] | 0, hs, nh, dias, o["ativo"] | true);
  }
  // preserva o controle de disparos já feitos hoje
  for (uint8_t i = 0; i < nn; i++)
    for (uint8_t j = 0; j < nMeds; j++)
      if (!strcmp(novo[i].id, meds[j].id)) memcpy(novo[i].ultimoDia, meds[j].ultimoDia, sizeof novo[i].ultimoDia);
  memcpy(meds, novo, sizeof novo);
  nMeds = nn;
  return true;
}

/*------------------ Balança ------------------*/

void reiniciaJanela() {
  nAmostras = 0;
  idxAmostra = 0;
  estavel = false;
  pesoAtual = NAN;
  pesoEstavel = NAN;
}

// Após tara/calibração as referências antigas deixam de valer.
void invalidaReferencias() {
  for (uint8_t i = 0; i < MAX_OCC; i++)
    if (occ[i].usada && occ[i].estado == PENDENTE) occ[i].refValida = false;
}

const char* statusBalanca() {
  if (!balancaIniciada) return "nao_detectada";
  if (!balancaViva)     return "sem_resposta";
  if (!calibrada)       return "nao_calibrada";
  return "operacional";
}

// Lê o HX711 (sem bloquear), mantém a janela de amostras e decide se a leitura está estável.
void lerBalanca() {
  if (!balancaIniciada) return;
  static uint32_t ultimo = 0;
  uint32_t agora = millis();

  if (balancaViva && agora - ultimaLeituraBal > BALANCA_TIMEOUT_MS) {
    balancaViva = false;
    reiniciaJanela();
    Serial.println("[BALANCA] HX711 sem resposta (confira a ligacao)");
  }
  if (agora - ultimo < INTERVALO_BALANCA_MS) return;
  if (!balanca.is_ready()) return;
  ultimo = agora;

  ultimoBruto = balanca.read();
  float g = (float)(ultimoBruto - balanca.get_offset()) / fatorCal;
  ultimaLeituraBal = agora;
  if (!balancaViva) { balancaViva = true; Serial.println("[BALANCA] HX711 voltou a responder"); }

  amostras[idxAmostra] = g;
  idxAmostra = (idxAmostra + 1) % ESTAB_AMOSTRAS;
  if (nAmostras < ESTAB_AMOSTRAS) nAmostras++;
  if (nAmostras < ESTAB_AMOSTRAS) { estavel = false; return; }

  float mn = amostras[0], mx = amostras[0], soma = 0;
  for (uint8_t i = 0; i < ESTAB_AMOSTRAS; i++) {
    if (amostras[i] < mn) mn = amostras[i];
    if (amostras[i] > mx) mx = amostras[i];
    soma += amostras[i];
  }
  pesoAtual = soma / ESTAB_AMOSTRAS;
  estavel = (mx - mn) <= ESTAB_TOL_G;
  if (estavel) pesoEstavel = pesoAtual;
}

void taraManual() {
  if (!balancaIniciada || !balancaViva) { Serial.println("[BALANCA] HX711 indisponivel"); return; }
  Serial.println("[BALANCA] Tara... (plataforma deve estar vazia)");
  balanca.tare(15);
  reiniciaJanela();
  invalidaReferencias();
  Serial.println("[BALANCA] Tara concluida");
}

void calibrar(float pesoG) {
  if (!balancaIniciada || !balancaViva) { Serial.println("[BALANCA] HX711 indisponivel"); return; }
  if (!(pesoG > 0)) { Serial.println("Use: c<peso em gramas>, ex.: c100"); return; }
  Serial.printf("[BALANCA] Calibrando com %.1f g... mantenha o peso parado\n", pesoG);
  long bruto = balanca.read_average(20) - balanca.get_offset();
  float f = (float)bruto / pesoG;
  if (!isfinite(f) || fabsf(f) < 0.0001f) {
    Serial.println("[BALANCA] Leitura invalida: confira o peso sobre a plataforma e a ligacao das celulas");
    return;
  }
  fatorCal = f;
  calibrada = true;
  prefs.putFloat("calfat", f);
  reiniciaJanela();
  invalidaReferencias();
  Serial.printf("[BALANCA] Fator de calibracao = %.4f (salvo)%s\n", f,
                f < 0 ? " - negativo: provavelmente A+/A- das celulas invertidos" : "");
}

void resetCalibracao() {
  prefs.remove("calfat");
  fatorCal = CAL_FATOR_PADRAO;
  calibrada = false;
  reiniciaJanela();
  invalidaReferencias();
  Serial.println("[BALANCA] Calibracao apagada; usando fator padrao (provisorio)");
}

void mostraPeso() {
  Serial.println("---------- BALANCA ----------");
  Serial.printf("Estado: %s | fator: %.4f%s\n", statusBalanca(), fatorCal, calibrada ? "" : " (provisorio)");
  if (balancaViva) {
    Serial.printf("Bruto: %ld | offset: %ld\n", ultimoBruto, (long)balanca.get_offset());
    if (!isnan(pesoAtual)) Serial.printf("Peso: %.1f g | %s\n", pesoAtual, estavel ? "estavel" : "instavel");
    else Serial.println("Peso: aguardando amostras");
  }
  for (uint8_t i = 0; i < MAX_OCC; i++)
    if (occ[i].usada && occ[i].estado == PENDENTE && occ[i].refValida)
      Serial.printf("Referencia de %s: %.1f g (retirada em <= %.1f g)\n", occ[i].nome, occ[i].pesoRef,
                    occ[i].pesoRef - LIMITE_RETIRADA_G);
  Serial.println("-----------------------------");
}

/*------------------ Ocorrências ------------------*/

int achaOcc(const char* id) {
  for (uint8_t i = 0; i < MAX_OCC; i++)
    if (occ[i].usada && !strcmp(occ[i].id, id)) return i;
  return -1;
}

// Usa o último peso estável conhecido como referência (peso antes do alerta).
void capturaRef(Ocorrencia& o) {
  if (balancaViva && !isnan(pesoEstavel)) { o.pesoRef = pesoEstavel; o.refValida = true; }
}

Ocorrencia* criaOcc(const char* id, const char* medId, const char* nome, uint8_t g, time_t prog) {
  if (achaOcc(id) >= 0) return nullptr;        // RNF04: nunca duplicar
  for (uint8_t i = 0; i < MAX_OCC; i++) {
    if (occ[i].usada) continue;
    Ocorrencia& o = occ[i];
    memset(&o, 0, sizeof o);
    o.usada = true;
    strlcpy(o.id, id, sizeof o.id);
    strlcpy(o.medId, medId, sizeof o.medId);
    strlcpy(o.nome, nome, sizeof o.nome);
    o.gaveta = g;
    o.prog = prog;
    o.estado = PENDENTE;
    o.metodo = MET_NENHUM;
    o.sujo = true;
    capturaRef(o);
    Serial.printf("[ALERTA] Gaveta %u: %s (ocorrencia %s)\n", g, nome, id);
    if (o.refValida) Serial.printf("[BALANCA] Referencia: %.1f g\n", o.pesoRef);
    return &o;
  }
  Serial.println("[ERRO] Sem espaco para novas ocorrencias");
  return nullptr;
}

void verificaHorarios() {
  if (!horaValida()) return;
  time_t agora = time(nullptr);
  struct tm t;
  localtime_r(&agora, &t);
  uint32_t ymd = (t.tm_year + 1900) * 10000UL + (t.tm_mon + 1) * 100 + t.tm_mday;
  int nowMin = t.tm_hour * 60 + t.tm_min;

  for (uint8_t i = 0; i < nMeds; i++) {
    Medicamento& m = meds[i];
    if (!m.ativo || !(m.dias & (1 << t.tm_wday))) continue;
    for (uint8_t j = 0; j < m.nHor; j++) {
      int h = m.hor[j];
      // dispara dentro da janela do prazo (também recupera horários perdidos por queda de energia)
      if (nowMin < h || nowMin >= h + PRAZO_MIN || m.ultimoDia[j] == ymd) continue;
      char id[48];
      snprintf(id, sizeof id, "%s_%lu_%02d%02d", m.id, (unsigned long)ymd, h / 60, h % 60);
      if (achaOcc(id) < 0) {
        struct tm p = t;
        p.tm_hour = h / 60; p.tm_min = h % 60; p.tm_sec = 0;
        if (!criaOcc(id, m.id, m.nome, m.gaveta, mktime(&p))) continue;
      }
      m.ultimoDia[j] = ymd;
      char k[16];
      chaveUltimo(k, m.id, m.hor[j]);
      prefs.putULong(k, ymd);
    }
  }
}

void verificaPrazos() {
  time_t agora = time(nullptr);
  for (uint8_t i = 0; i < MAX_OCC; i++) {
    Ocorrencia& o = occ[i];
    if (!o.usada || o.estado != PENDENTE) continue;
    if (agora >= o.prog + PRAZO_MIN * 60) {
      o.estado = NAO_CONFIRMADO;
      o.sujo = true;
      o.alertaSujo = true;
      Serial.printf("[PRAZO] Gaveta %u: %s nao confirmado\n", o.gaveta, o.nome);
    }
  }
}

// Confirma uma ocorrência (por botão ou por redução de peso).
// Atenção: a confirmação por balança indica apenas redução de peso, não comprova ingestão.
void confirmaOcc(Ocorrencia* o, Metodo m) {
  o->conf = time(nullptr);
  o->estado = (o->conf - o->prog <= TOL_MIN * 60) ? CONFIRMADO : ATRASADO;
  o->metodo = m;
  if (o->refValida && balancaViva) {
    float pf = (m == MET_BALANCA && !isnan(pesoEstavel)) ? pesoEstavel : pesoAtual;
    if (!isnan(pf)) { o->pesoFinal = pf; o->pesoFinalValido = true; }
  }
  o->sujo = true;
  Serial.printf("[CONFIRMADO] Gaveta %u: %s -> %s (metodo: %s)\n", o->gaveta, o->nome,
                ESTADO_TXT[o->estado], METODO_TXT[m]);
  if (o->refValida && o->pesoFinalValido)
    Serial.printf("[BALANCA] Referencia %.1f g -> final %.1f g\n", o->pesoRef, o->pesoFinal);

  // outras ocorrências pendentes passam a usar o peso atual como nova referência
  for (uint8_t i = 0; i < MAX_OCC; i++)
    if (occ[i].usada && occ[i].estado == PENDENTE && &occ[i] != o) occ[i].refValida = false;
}

// Captura referências pendentes e detecta redução de peso válida (só com leitura estável).
void processaBalanca() {
  if (!balancaViva || !estavel || isnan(pesoEstavel)) return;

  for (uint8_t i = 0; i < MAX_OCC; i++) {
    Ocorrencia& o = occ[i];
    if (o.usada && o.estado == PENDENTE && !o.refValida) {
      o.pesoRef = pesoEstavel;
      o.refValida = true;
      Serial.printf("[BALANCA] Referencia de %s: %.1f g\n", o.nome, o.pesoRef);
    }
  }

  Ocorrencia* alvo = nullptr;                  // a mais antiga que atingiu o limite
  for (uint8_t i = 0; i < MAX_OCC; i++) {
    Ocorrencia& o = occ[i];
    if (!o.usada || o.estado != PENDENTE || !o.refValida) continue;
    if (o.pesoRef - pesoEstavel >= LIMITE_RETIRADA_G && (!alvo || o.prog < alvo->prog)) alvo = &o;
  }
  if (alvo) {
    Serial.printf("[BALANCA] Reducao de %.1f g detectada: possivel retirada\n", alvo->pesoRef - pesoEstavel);
    confirmaOcc(alvo, MET_BALANCA);
  }
}

void aoPressionar() {
  Ocorrencia* alvo = nul