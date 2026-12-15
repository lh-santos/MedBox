//Codigo certo

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <DHT.h>
#include <HX711.h>
#include <time.h>

/*------------------ Configuração ------------------*/

const char* WIFI_SSID = "luis";   // rede 2.4 GHz (o ESP32 não conecta em 5 GHz)
const char* WIFI_PASS = "print();";

// Componentes ainda NÃO montados: deixe false. Mude para true quando ligar cada um.
const bool USA_DHT = true;   // sensor DHT22 (pino em PIN_DHT)
const bool USA_BALANCA = false;   // balança HX711 (pinos em PIN_HX_DT / PIN_HX_SCK)

const char* FIREBASE_URL  = "https://medbox-iot-7d0c0-default-rtdb.firebaseio.com";
// Login do dispositivo (as regras exigem auth.uid === uid do usuário).
// Use o MESMO e-mail/senha com que você entra no dashboard (as regras só liberam o próprio usuário).
const char* FIREBASE_API_KEY = "AIzaSyDOahCPljqTdhq4NhRm-ty8EqM-9jut2fo";   // apiKey web do projeto
const char* FIREBASE_EMAIL   = "Medbox.dispositivo@gmail.com";     // mesmo login usado no dashboard
const char* FIREBASE_SENHA   = "123456";
const char* USUARIO_ID     = "VApzsWjVK2M1oxQWAkZ318GAaAG2";   // substituído pelo UID real após o login
const char* DISPOSITIVO_ID = "medbox01";

// Telegram: aviso ao responsável quando uma dose NÃO é confirmada no prazo (e quando é confirmada).
// Preencha no seu computador (o token é uma senha: nunca cole em conversas nem publique no GitHub).
const char* TELEGRAM_TOKEN   = "8848156950:AAH_laltXtJpwIcO87sgtCeb3cvZmM5KE-4";
const char* TELEGRAM_CHAT_ID = "8948133289";
const bool  TELEGRAM_INCLUI_NOME = true;   // false = mensagem sem o nome do remédio (mais privada)
const uint32_t TELEGRAM_RETRY_MS = 30000;  // nova tentativa se o envio falhar

const char* TZ_POSIX = "<-03>3";         // UTC-3 (Brasília/Bahia)

const uint8_t  GAVETA_UNICA = 1;         // somente medicamentos da gaveta 1 são considerados
const uint8_t  TOL_MIN   = 15;           // até aqui a confirmação é "confirmado"; depois, "atrasado" (teste rápido: 2)
const uint8_t  PRAZO_MIN = 60;           // após isso, "nao_confirmado" (teste rápido: 5)
const uint32_t INTERVALO_SENSOR_MS = 10000;
const uint32_t INTERVALO_ENVIO_MS  = 30000;
const uint32_t INTERVALO_MEDS_MS   = 60000;

/*------------------ Balança (configuráveis) ------------------*/

// PROVISÓRIO: com 1.0 a leitura "em gramas" é na verdade o valor bruto do HX711.
// Calibre com o comando c<gramas> (ver instruções no topo do arquivo).
const float CAL_FATOR_PADRAO = 1.0f;

// Redução mínima de peso (em gramas) em relação à referência para considerar uma retirada.
const float LIMITE_RETIRADA_G = 2.0f;

// Estabilidade: a leitura só é considerada estável quando as últimas ESTAB_AMOSTRAS
// amostras variam, no máximo, ESTAB_TOL_G (maior - menor).
const float    ESTAB_TOL_G           = 1.0f;
const uint8_t  ESTAB_AMOSTRAS        = 10;      // 10 amostras x 100 ms = ~1 s
const uint32_t INTERVALO_BALANCA_MS  = 100;     // HX711 padrão: ~10 leituras por segundo
const uint32_t BALANCA_TIMEOUT_MS    = 3000;    // sem leitura por este tempo = sem resposta

/*------------------ Pinagem ------------------*/

// Montagem real: botão D12 + GND | LED D2 (com resistor 220 ohm) + GND | buzzer D4 + GND
const uint8_t PIN_LED    = 2;
const uint8_t PIN_BTN    = 12;
const uint8_t PIN_BUZZER = 4;
const uint8_t PIN_DHT    = 14;   // provisório: só vale quando USA_DHT = true
const uint8_t PIN_HX_DT  = 33;   // HX711 DT / DOUT
const uint8_t PIN_HX_SCK = 32;   // HX711 SCK / CLK
const uint8_t PIN_SERVO  = 13;   // sinal do servo da porta (não use 34: só entrada)

// Ângulos do servo: ajuste ao seu mecanismo (use os comandos a e f no Serial para testar)
const uint8_t SERVO_ANG_FECHADO = 0;
const uint8_t SERVO_ANG_ABERTO  = 90;

DHT dht(PIN_DHT, DHT11);
HX711 balanca;
Preferences prefs;

/*------------------ Dados em memória ------------------*/

struct Medicamento {
  char     id[24];
  char     nome[24];
  uint8_t  gaveta;          // sempre 1 (outras são ignoradas)
  uint8_t  nHor;
  uint16_t hor[4];          // minutos desde 00:00
  uint8_t  dias;            // bit0 = domingo ... bit6 = sábado
  bool     ativo;
  uint32_t ultimoDia[4];    // AAAAMMDD do último disparo de cada horário (evita duplicar)
};

const uint8_t MAX_MED = 12;
Medicamento meds[MAX_MED];
uint8_t nMeds = 0;
uint8_t medsIgnorados = 0;  // medicamentos de outras gavetas descartados na última carga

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
  time_t  prog;             // horário programado
  time_t  conf;             // horário da confirmação (0 = sem)
  Estado  estado;
  Metodo  metodo;           // como foi confirmada
  bool    refValida;        // existe peso de referência
  float   pesoRef;          // peso (g) quando o alerta começou
  bool    pesoFinalValido;
  float   pesoFinal;        // peso (g) na confirmação
  bool    sujo;             // histórico ainda não enviado ao Firebase
  bool    alertaSujo;       // alerta ainda não enviado ao Firebase
  bool    telegramSujo;     // aviso de "não confirmado" ainda não enviado ao Telegram
  bool    estoqueSujo;      // desconto do estoque ainda não enviado ao Firebase
  uint32_t telegramUltima;  // millis() da última tentativa (0 = nunca)

  bool     telegramConfSujo;     // aviso de confirmação ainda não enviado
  uint32_t telegramConfUltima;   // millis() da última tentativa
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

bool telegramAtivo() {
  return strlen(TELEGRAM_TOKEN) > 20 && strcmp(TELEGRAM_TOKEN, "COLE_O_TOKEN_NOVO_AQUI") != 0 &&
         strlen(TELEGRAM_CHAT_ID) > 3 && strcmp(TELEGRAM_CHAT_ID, "COLE_O_CHAT_ID_AQUI") != 0;
}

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

// Chave de memória (NVS) do último dia em que um horário foi disparado.
// Evita repetir o alerta (e sobrescrever o histórico) depois de reiniciar o ESP32.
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

// Lê o JSON de /medicamentos do Firebase e troca a agenda local.
// Estrutura: { medId: { nome, gaveta, horarios:["08:00"], diasSemana:[0..6], ativo } }
// Medicamentos de gavetas diferentes de 1 são descartados.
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
      o.telegramSujo = telegramAtivo();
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
  o->telegramConfSujo = telegramAtivo();
  if (o->refValida && balancaViva) {
    float pf = (m == MET_BALANCA && !isnan(pesoEstavel)) ? pesoEstavel : pesoAtual;
    if (!isnan(pf)) { o->pesoFinal = pf; o->pesoFinalValido = true; }
  }
  o->sujo = true;
  o->estoqueSujo = (m == MET_BOTAO);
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
  Ocorrencia* alvo = nullptr;                  // confirma a ocorrência pendente mais antiga
  for (uint8_t i = 0; i < MAX_OCC; i++)
    if (occ[i].usada && occ[i].estado == PENDENTE && (!alvo || occ[i].prog < alvo->prog))
      alvo = &occ[i];
  if (!alvo) {
    Serial.println("[BOTAO] Nenhuma ocorrencia pendente (ignorado)");
    return;
  }
  confirmaOcc(alvo, MET_BOTAO);
}

void lerBotao() {
  static bool nivel = true;
  static uint32_t quando = 0;
  bool lido = digitalRead(PIN_BTN);
  if (lido != nivel && millis() - quando > 40) {   // antirruído (debounce)
    quando = millis();
    nivel = lido;
    if (!lido) aoPressionar();
  }
}

/*------------------ LED e buzzer ------------------*/

void atualizaSaidas() {
  bool alerta = false;
  for (uint8_t i = 0; i < MAX_OCC; i++)
    if (occ[i].usada && occ[i].estado == PENDENTE) { alerta = true; break; }

  bool pisca = (millis() / 250) % 2;
  digitalWrite(PIN_LED, alerta && pisca);

  static bool somLigado = false;
  bool deveSoar = alerta && (millis() % 1000 < 200);
  if (deveSoar != somLigado) { buzzerTom(deveSoar ? 2000 : 0); somLigado = deveSoar; }

  // Porta: abre enquanto houver ocorrência pendente; fecha ao confirmar (botão/balança) ou no prazo
  static int8_t portaAberta = -1;
  if ((int8_t)alerta != portaAberta) {
    portaAberta = alerta;
    servoAngulo(alerta ? SERVO_ANG_ABERTO : SERVO_ANG_FECHADO);
    Serial.println(alerta ? "[PORTA] Abrindo" : "[PORTA] Fechando");
  }
}

/*------------------ Sensor DHT11 ------------------*/

void lerSensor() {
  if (!USA_DHT) return;
  static uint32_t ultimo = 0;
  if (millis() - ultimo < INTERVALO_SENSOR_MS && ultimo != 0) return;
  ultimo = millis();
  float t = dht.readTemperature(), u = dht.readHumidity();
  if (isnan(t) || isnan(u)) { Serial.println("[DHT11] Falha na leitura"); return; }
  ultimaTemp = t; ultimaUmid = u;
  Serial.printf("[DHT11] %.1f C | %.0f %%\n", t, u);
}

/*------------------ Wi-Fi, hora e Firebase ------------------*/

const char* textoStatusWifi(wl_status_t status) {
  switch (status) {
    case WL_IDLE_STATUS:     return "ocioso";
    case WL_NO_SSID_AVAIL:   return "rede nao encontrada";
    case WL_SCAN_COMPLETED:  return "busca concluida";
    case WL_CONNECTED:       return "conectado";
    case WL_CONNECT_FAILED:  return "falha na autenticacao/conexao";
    case WL_CONNECTION_LOST: return "conexao perdida";
    case WL_DISCONNECTED:    return "desconectado";
    default:                 return "status desconhecido";
  }
}

void listarRedesWifi() {
  Serial.println("\n[WIFI] Procurando redes proximas...");

  int quantidade = WiFi.scanNetworks();

  if (quantidade < 0) {
    Serial.printf("[WIFI] Falha na busca: %d\n", quantidade);
    return;
  }

  bool encontrou = false;

  for (int i = 0; i < quantidade; i++) {
    String nomeRede = WiFi.SSID(i);
    nomeRede.trim();

    Serial.printf("[WIFI] Rede: '%s' | Sinal: %d dBm\n",
                  nomeRede.c_str(), WiFi.RSSI(i));

    if (nomeRede.equals(String(WIFI_SSID))) {
      encontrou = true;
    }
  }

  Serial.printf("[WIFI] SSID configurado: '%s'\n", WIFI_SSID);

  Serial.println(encontrou
    ? "[WIFI] Rede configurada encontrada!"
    : "[WIFI] Rede configurada NAO encontrada!");

  WiFi.scanDelete();
}

bool wifiIniciado = false;   // volta a false para forçar nova conexão (comando w)

void gerenciaWifi() {
  static wl_status_t ultimoStatus = (wl_status_t)255;

  if (wifiBloqueado) return;

  if (!wifiIniciado) {
    wifiIniciado = true;
    Serial.printf("[WIFI] Iniciando conexao com '%s'...\n", WIFI_SSID);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
  }

  wl_status_t status = WiFi.status();
  if (status != ultimoStatus) {
    Serial.printf("[WIFI] Status: %d (%s)\n", (int)status, textoStatusWifi(status));
    ultimoStatus = status;
  }

  if (status == WL_CONNECTED && !ntpIniciado) {
    configTzTime(TZ_POSIX, "pool.ntp.org", "time.google.com");
    ntpIniciado = true;
    Serial.println("[WIFI] Conectado. Sincronizando hora...");
    Serial.print("[WIFI] IP: ");
    Serial.println(WiFi.localIP());
    Serial.print("[WIFI] Sinal: ");
    Serial.print(WiFi.RSSI());
    Serial.println(" dBm");
  }
}

String idToken;                 // token do Firebase Auth (vale ~1 h)
String usuarioId = USUARIO_ID;  // atualizado com o UID devolvido pelo login
uint32_t tokenExpira = 0;       // millis() em que o token deve ser renovado

bool credenciaisPreenchidas() {
  return strlen(FIREBASE_EMAIL) > 3 && strcmp(FIREBASE_EMAIL, "SEU_EMAIL_AQUI") != 0 &&
         strlen(FIREBASE_SENHA) > 0 && strcmp(FIREBASE_SENHA, "SUA_SENHA_AQUI") != 0;
}

// Faz login por e-mail/senha (REST do Firebase Auth) e guarda o idToken.
bool autenticar() {
  static uint32_t ultimaTentativa = 0;
  static bool avisou = false;
  if (!credenciaisPreenchidas()) {
    if (!avisou) { avisou = true; Serial.println("[AUTH] Preencha FIREBASE_EMAIL e FIREBASE_SENHA no codigo"); }
    return false;
  }
  if (ultimaTentativa && millis() - ultimaTentativa < 15000) return false;
  ultimaTentativa = millis();

  WiFiClientSecure cli;
  cli.setInsecure();                           // simulação; em produção valide o certificado
  HTTPClient http;
  http.setTimeout(6000);
  String url = String("https://identitytoolkit.googleapis.com/v1/accounts:signInWithPassword?key=") + FIREBASE_API_KEY;
  if (!http.begin(cli, url)) return false;
  http.addHeader("Content-Type", "application/json");
  JsonDocument req;
  req["email"] = FIREBASE_EMAIL;
  req["password"] = FIREBASE_SENHA;
  req["returnSecureToken"] = true;
  String corpo;
  serializeJson(req, corpo);
  int code = http.POST(corpo);
  String resp = code > 0 ? http.getString() : HTTPClient::errorToString(code);
  http.end();

  if (code != 200) {
    JsonDocument e;
    String msg = resp.substring(0, 100);
    if (!deserializeJson(e, resp)) msg = String(e["error"]["message"] | "erro");
    Serial.printf("[AUTH] Falha no login (%d): %s\n", code, msg.c_str());
    return false;
  }
  JsonDocument r;
  if (deserializeJson(r, resp)) return false;
  idToken = String(r["idToken"] | "");
  usuarioId = String(r["localId"] | USUARIO_ID);
  uint32_t seg = String(r["expiresIn"] | "3600").toInt();
  tokenExpira = millis() + (seg > 600 ? seg - 300 : seg / 2) * 1000UL;
  Serial.printf("[AUTH] Login ok. UID: %s\n", usuarioId.c_str());
  return idToken.length() > 0;
}

bool tokenValido() { return idToken.length() && (int32_t)(tokenExpira - millis()) > 0; }

int fbRequest(const char* metodo, const String& caminho, const String& corpo, String* resposta = nullptr) {
  if (!fbAtivo() || WiFi.status() != WL_CONNECTED) return -1;
  if (!tokenValido() && !autenticar()) return -1;
  String url = String(FIREBASE_URL) + "/MedBox/usuarios/" + usuarioId + caminho + ".json?auth=" + idToken;
  WiFiClientSecure cli;
  cli.setInsecure();                           // simulação; em produção valide o certificado
  HTTPClient http;
  http.setTimeout(4000);
  if (!http.begin(cli, url)) return -1;
  http.addHeader("Content-Type", "application/json");
  int code = http.sendRequest(metodo, corpo);
  if (resposta && code > 0) *resposta = http.getString();
  if (code == 401) idToken = "";               // força novo login na próxima tentativa
  if (code < 200 || code >= 300) {             // diagnóstico: mostra por que o Firebase recusou
    static uint32_t ultimoLog = 0;
    if (millis() - ultimoLog > 5000) {
      ultimoLog = millis();
      String det = code > 0 ? http.getString() : HTTPClient::errorToString(code);
      if (det.length() > 120) det = det.substring(0, 120);
      Serial.printf("[FIREBASE] %s %s -> %d %s\n", metodo, caminho.c_str(), code, det.c_str());
    }
  }
  http.end();
  return code;
}

bool ok(int code) { return code >= 200 && code < 300; }

bool descontarEstoque(const Ocorrencia& o) {
  if (WiFi.status() != WL_CONNECTED) return false;
  if (!tokenValido() && !autenticar()) return false;

  for (uint8_t tentativa = 0; tentativa < 3; tentativa++) {
    WiFiClientSecure cli;
    cli.setInsecure();

    HTTPClient http;
    http.setTimeout(6000);

    String url = String(FIREBASE_URL) +
      "/MedBox/usuarios/" + usuarioId +
      "/medicamentos/" + String(o.medId) +
      ".json?auth=" + idToken;

    if (!http.begin(cli, url)) return false;

    const char* headers[] = {"ETag"};
    http.collectHeaders(headers, 1);
    http.addHeader("X-Firebase-ETag", "true");

    int code = http.GET();
    String resposta = code > 0 ? http.getString() : "";
    String etag = http.header("ETag");
    http.end();

    if (code != 200 || etag.length() == 0) {
      Serial.printf("[ESTOQUE] Falha ao ler medicamento: %d\n", code);
      return false;
    }

    JsonDocument doc;
    if (deserializeJson(doc, resposta) || doc.isNull()) {
      Serial.println("[ESTOQUE] Medicamento nao encontrado no Firebase");
      return false;
    }

    JsonObject processadas =
      doc["confirmacoesProcessadas"].as<JsonObject>();

    if (!processadas.isNull() && processadas[o.id] == true) {
      Serial.printf("[ESTOQUE] Ocorrencia %s ja descontada\n", o.id);
      return true;
    }

    int quantidade = doc["quantidadeAtual"] | -1;

    if (quantidade < 0) {
      Serial.println("[ESTOQUE] quantidadeAtual nao encontrada");
      return false;
    }

    if (quantidade > 0) {
      doc["quantidadeAtual"] = quantidade - 1;
    } else {
      Serial.println("[ESTOQUE] Estoque ja esta zerado");
    }

    doc["confirmacoesProcessadas"][o.id] = true;

    String corpo;
    serializeJson(doc, corpo);

    if (!http.begin(cli, url)) return false;

    http.addHeader("Content-Type", "application/json");
    http.addHeader("If-Match", etag);

    code = http.PUT(corpo);
    http.end();

    if (code == 200) {
      Serial.printf("[ESTOQUE] %s: %d -> %d\n",
                    o.nome, quantidade,
                    quantidade > 0 ? quantidade - 1 : 0);
      return true;
    }

    if (code != 412) {
      Serial.printf("[ESTOQUE] Falha ao atualizar: %d\n", code);
      return false;
    }

    Serial.println("[ESTOQUE] Conflito de atualizacao; tentando novamente");
  }

  return false;
}

String jsonHistorico(const Ocorrencia& o) {
  JsonDocument d;
  char b[32];
  d["medicamentoId"] = String(o.medId);
  d["nome"] = String(o.nome);
  d["gaveta"] = o.gaveta;
  isoTime(o.prog, b, sizeof b);
  d["horarioProgramado"] = String(b);
  if (o.conf) { isoTime(o.conf, b, sizeof b); d["horarioConfirmacao"] = String(b); }
  else d["horarioConfirmacao"] = nullptr;
  d["status"] = String(ESTADO_TXT[o.estado]);
  if (o.metodo != MET_NENHUM) d["metodoConfirmacao"] = String(METODO_TXT[o.metodo]);
  else d["metodoConfirmacao"] = nullptr;
  if (o.refValida) d["pesoReferencia"] = arred1(o.pesoRef);
  else d["pesoReferencia"] = nullptr;
  if (o.pesoFinalValido) d["pesoFinal"] = arred1(o.pesoFinal);
  else d["pesoFinal"] = nullptr;
  String s;
  serializeJson(d, s);
  return s;
}

String jsonAlerta(const Ocorrencia& o) {
  JsonDocument d;
  char b[32], msg[96];
  struct tm p;
  localtime_r(&o.prog, &p);
  snprintf(msg, sizeof msg, "Gaveta %u: %s das %02d:%02d não foi confirmado.", o.gaveta, o.nome, p.tm_hour, p.tm_min);
  isoTime(time(nullptr), b, sizeof b);
  d["tipo"] = "nao_confirmado";
  d["mensagem"] = String(msg);
  d["data"] = String(b);
  d["visualizado"] = false;
  String s;
  serializeJson(d, s);
  return s;
}

String textoTelegram(const Ocorrencia& o) {
  struct tm p;
  localtime_r(&o.prog, &p);
  char msg[128];
  if (TELEGRAM_INCLUI_NOME)
    snprintf(msg, sizeof msg, "⚠️ MedBox: a dose de %s das %02d:%02d não foi confirmada.", o.nome, p.tm_hour, p.tm_min);
  else
    snprintf(msg, sizeof msg, "⚠️ MedBox: uma dose das %02d:%02d não foi confirmada.", p.tm_hour, p.tm_min);
  return String(msg);
}

String textoConfirmacao(const Ocorrencia& o) {
  struct tm c, p;
  localtime_r(&o.conf, &c);
  localtime_r(&o.prog, &p);
  char hc[8], hp[8];
  snprintf(hc, sizeof hc, "%02d:%02d", c.tm_hour, c.tm_min);
  snprintf(hp, sizeof hp, "%02d:%02d", p.tm_hour, p.tm_min);
  String msg = "✅ MedBox: ";
  msg += TELEGRAM_INCLUI_NOME ? (String("o remédio ") + o.nome) : String("o remédio");
  msg += (o.metodo == MET_BALANCA) ? " foi retirado às " : " foi confirmado às ";
  msg += hc;
  if (o.metodo == MET_BOTAO) msg += " (pelo botão)";
  if (o.estado == ATRASADO) msg += String(" - com atraso, previsto para ") + hp;
  msg += ".";
  return msg;
}

// Envia uma mensagem pelo bot do Telegram. Retorna true se o Telegram aceitou (HTTP 200).
bool enviarTelegram(const String& texto) {
  if (!telegramAtivo() || WiFi.status() != WL_CONNECTED) return false;
  WiFiClientSecure cli;
  cli.setInsecure();                           // em produção valide o certificado
  HTTPClient http;
  http.setTimeout(6000);
  String url = String("https://api.telegram.org/bot") + TELEGRAM_TOKEN + "/sendMessage";
  if (!http.begin(cli, url)) return false;
  http.addHeader("Content-Type", "application/json");
  JsonDocument d;
  d["chat_id"] = TELEGRAM_CHAT_ID;
  d["text"] = texto;
  String corpo;
  serializeJson(d, corpo);
  int code = http.POST(corpo);
  if (code != 200) {
    String det = code > 0 ? http.getString() : HTTPClient::errorToString(code);
    if (det.length() > 100) det = det.substring(0, 100);
    Serial.printf("[TELEGRAM] Falha (%d): %s\n", code, det.c_str());   // o token não é impresso
  } else {
    Serial.println("[TELEGRAM] Mensagem enviada");
  }
  http.end();
  return code == 200;
}

String jsonDispositivo() {
  JsonDocument d;
  char b[32];
  isoTime(time(nullptr), b, sizeof b);
  d["online"] = true;
  d["ultimaAtualizacao"] = String(b);
  if (!isnan(ultimaTemp)) {
    d["sensores"]["temperatura"] = ultimaTemp;
    d["sensores"]["umidade"] = ultimaUmid;
  }
  if (balancaViva && !isnan(pesoAtual)) d["sensores"]["peso"] = arred1(pesoAtual);   // gramas
  String s;
  serializeJson(d, s);
  return s;
}

// Mantém o card da gaveta 1 do dashboard atualizado (gavetas/1/balanca).
String jsonGaveta() {
  JsonDocument d;
  char b[32];
  isoTime(time(nullptr), b, sizeof b);
  d["hardwareConectado"] = true;
  d["balanca"]["status"] = String(statusBalanca());
  if (balancaViva && !isnan(pesoAtual)) d["balanca"]["peso"] = arred1(pesoAtual);
  else d["balanca"]["peso"] = nullptr;
  d["balanca"]["estavel"] = estavel;
  d["balanca"]["ultimaAtualizacao"] = String(b);
  String s;
  serializeJson(d, s);
  return s;
}

// Envia os avisos pendentes ao Telegram, independente do Firebase.
void enviaTelegramPendente() {
  if (WiFi.status() != WL_CONNECTED) return;
  for (uint8_t i = 0; i < MAX_OCC; i++) {
    Ocorrencia& o = occ[i];
    if (!o.usada) continue;
    if (o.telegramSujo && (o.telegramUltima == 0 || millis() - o.telegramUltima > TELEGRAM_RETRY_MS)) {
      o.telegramUltima = millis() | 1;
      if (enviarTelegram(textoTelegram(o))) o.telegramSujo = false;
      return;                                // uma mensagem por vez
    }
    if (o.telegramConfSujo && (o.telegramConfUltima == 0 || millis() - o.telegramConfUltima > TELEGRAM_RETRY_MS)) {
      o.telegramConfUltima = millis() | 1;
      if (enviarTelegram(textoConfirmacao(o))) o.telegramConfSujo = false;
      return;
    }
  }
}

// Envia uma pendência por vez. PUT com o ID da ocorrência é idempotente (sem duplicar, RNF04).
void sincronizar() {
  static uint32_t ultimoEnvio = 0, ultimoSensor = 0, ultimoMeds = 0;
  static uint8_t faseStatus = 0;               // 0 = nada, 1 = enviar dispositivo, 2 = enviar gaveta

  if (!fbAtivo()) {                            // modo 100% local
    for (uint8_t i = 0; i < MAX_OCC; i++) { occ[i].sujo = false; occ[i].alertaSujo = false; occ[i].estoqueSujo = false; }
  } else if (WiFi.status() == WL_CONNECTED && millis() - ultimoEnvio > 300) {
    ultimoEnvio = millis();
    bool enviou = false;
    for (uint8_t i = 0; i < MAX_OCC && !enviou; i++) {
      Ocorrencia& o = occ[i];
      if (!o.usada) continue;
      if (o.sujo) {
        if (ok(fbRequest("PUT", String("/historico/") + o.id, jsonHistorico(o)))) o.sujo = false;
        enviou = true;
      } else if (o.estoqueSujo) {
        if (descontarEstoque(o)) o.estoqueSujo = false;
        enviou = true;
      } else if (o.alertaSujo) {
        if (ok(fbRequest("PUT", String("/alertas/") + o.id, jsonAlerta(o)))) o.alertaSujo = false;
        enviou = true;
      } else if (o.telegramSujo && (o.telegramUltima == 0 || millis() - o.telegramUltima > TELEGRAM_RETRY_MS)) {
        o.telegramUltima = millis() | 1;
        if (enviarTelegram(textoTelegram(o))) o.telegramSujo = false;
        enviou = true;
      }
    }
    if (!enviou && faseStatus == 0 && millis() - ultimoSensor > INTERVALO_ENVIO_MS) {
      ultimoSensor = millis();
      faseStatus = 1;
    }
    if (!enviou && faseStatus == 1) {
      fbRequest("PATCH", String("/dispositivos/") + DISPOSITIVO_ID, jsonDispositivo());
      faseStatus = 2;
      enviou = true;
    } else if (!enviou && faseStatus == 2) {
      fbRequest("PATCH", String("/gavetas/") + GAVETA_UNICA, jsonGaveta());
      faseStatus = 0;
      enviou = true;
    }
    if (!enviou && millis() - ultimoMeds > INTERVALO_MEDS_MS) {
      ultimoMeds = millis();
      String resp;
      if (ok(fbRequest("GET", "/medicamentos", "", &resp)) && resp.length() > 2 && resp != "null" && aplicarJson(resp)) {
        if (resp.length() < 3900) prefs.putString("meds", resp);   // guarda para funcionar sem internet
        Serial.printf("[SYNC] %u medicamento(s) sincronizado(s)", nMeds);
        if (medsIgnorados) Serial.printf(" | %u ignorado(s) (gaveta diferente de 1)", medsIgnorados);
        Serial.println();
      }
    }
  }

  for (uint8_t i = 0; i < MAX_OCC; i++)        // libera ocorrências finalizadas e já enviadas
    if (occ[i].usada && occ[i].estado != PENDENTE &&
        !occ[i].sujo && !occ[i].alertaSujo && !occ[i].estoqueSujo &&
        !occ[i].telegramSujo && !occ[i].telegramConfSujo)
      occ[i].usada = false;
}

/*------------------ Comandos pelo Serial ------------------*/

void mostraStatus() {
  struct tm t;
  time_t agora = time(nullptr);
  localtime_r(&agora, &t);
  Serial.println("---------- STATUS ----------");
  if (horaValida()) Serial.printf("Hora: %02d:%02d:%02d\n", t.tm_hour, t.tm_min, t.tm_sec);
  else Serial.println("Hora: ainda nao sincronizada");
  Serial.printf("Wi-Fi: %s%s | Firebase: %s\n", WiFi.status() == WL_CONNECTED ? "conectado" : "desconectado",
                wifiBloqueado ? " (desligado pelo comando w)" : "", fbAtivo() ? "ativo" : "desligado (modo local)");
  for (uint8_t i = 0; i < nMeds; i++) {
    Serial.printf("  Gaveta %u: %s  [", meds[i].gaveta, meds[i].nome);
    for (uint8_t j = 0; j < meds[i].nHor; j++) Serial.printf("%s%02d:%02d", j ? " " : "", meds[i].hor[j] / 60, meds[i].hor[j] % 60);
    Serial.printf("]%s\n", meds[i].ativo ? "" : " (inativo)");
  }
  for (uint8_t i = 0; i < MAX_OCC; i++)
    if (occ[i].usada) Serial.printf("  Ocorrencia %s: %s\n", occ[i].id, ESTADO_TXT[occ[i].estado]);
  if (!isnan(ultimaTemp)) Serial.printf("Ambiente: %.1f C, %.0f %%\n", ultimaTemp, ultimaUmid);
  if (balancaViva && !isnan(pesoAtual)) Serial.printf("Balanca: %.1f g (%s) | %s\n", pesoAtual, estavel ? "estavel" : "instavel", statusBalanca());
  else Serial.printf("Balanca: %s\n", statusBalanca());
  Serial.println("----------------------------");
}

void tratarComando(const String& c) {
  if (c == "t1") {
    char id[48];
    snprintf(id, sizeof id, "teste_g1_%lu", (unsigned long)millis());
    criaOcc(id, "teste", "Teste de alarme", GAVETA_UNICA, time(nullptr));
  } else if (c == "s") {
    mostraStatus();
  } else if (c == "p") {
    mostraPeso();
  } else if (c == "z") {
    taraManual();
  } else if (c == "cr") {
    resetCalibracao();
  } else if (c.length() > 1 && c[0] == 'c') {
    calibrar(c.substring(1).toFloat());
  } else if (c == "tg") {
    if (!telegramAtivo()) Serial.println("[TELEGRAM] Preencha TELEGRAM_TOKEN e TELEGRAM_CHAT_ID no codigo");
    else enviarTelegram("✅ Teste do MedBox: o Telegram esta funcionando.");
  } else if (c == "a") {
    servoAngulo(SERVO_ANG_ABERTO);
    Serial.println("[PORTA] Aberta (teste manual)");
  } else if (c == "f") {
    servoAngulo(SERVO_ANG_FECHADO);
    Serial.println("[PORTA] Fechada (teste manual)");
  } else if (c == "w") {
    wifiBloqueado = !wifiBloqueado;

    if (wifiBloqueado) {
      WiFi.disconnect(true);
      ntpIniciado = false;
      Serial.println("[WIFI] Desligado (teste sem internet)");
    } else {
      WiFi.mode(WIFI_STA);
      WiFi.setAutoReconnect(true);
      wifiIniciado = false;          // gerenciaWifi() inicia a conexão de novo
      Serial.println("[WIFI] Religando...");
    }
  } else {
    Serial.println("Comandos: t1 | tg | s | p | z | c<gramas> | cr | a | f | w");
  }
}

void lerSerial() {
  while (Serial.available()) {
    char ch = Serial.read();
    if (ch == '\n' || ch == '\r') {
      if (linhaSerial.length()) tratarComando(linhaSerial);
      linhaSerial = "";
    } else if (linhaSerial.length() < 16) {
      linhaSerial += ch;
    }
  }
}

/*------------------ setup / loop ------------------*/

void setup() {
  Serial.begin(115200);
  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, LOW);
  pinMode(PIN_BTN, INPUT_PULLUP);
  buzzerIniciar();
  servoIniciar();
  servoAngulo(SERVO_ANG_FECHADO);
  if (USA_DHT) dht.begin();
  Serial.println("\nMedBox IoT iniciando (montagem real)...");

  digitalWrite(PIN_LED, HIGH); delay(300); digitalWrite(PIN_LED, LOW);   // teste do LED (T01)

  prefs.begin("medbox", false);

  // Balança: fator salvo (se houver) + tara com a plataforma vazia
  float salvoFator = prefs.getFloat("calfat", 0.0f);
  if (isfinite(salvoFator) && fabsf(salvoFator) > 0.0001f) { fatorCal = salvoFator; calibrada = true; }
  if (!USA_BALANCA) {
    Serial.println("Balanca desativada (USA_BALANCA = false). Funcionando so com o botao.");
  } else {
  balanca.begin(PIN_HX_DT, PIN_HX_SCK);
  if (balanca.wait_ready_timeout(2000)) {
    Serial.println("Balanca: fazendo tara (plataforma deve estar VAZIA)...");
    balanca.tare(15);
    balancaIniciada = true;
    balancaViva = true;
    ultimaLeituraBal = millis();
    Serial.printf("Balanca: tara concluida | fator %.4f%s\n", fatorCal, calibrada ? " (calibrado)" : " (PROVISORIO - use c<gramas>)");
  } else {
    Serial.println("Balanca: HX711 nao encontrado. Confira DT/SCK/VCC/GND. Funcionando so com o botao.");
  }
  }

  String salvo = prefs.getString("meds", "");
  carregarPadrao();
  if (salvo.length() && aplicarJson(salvo)) Serial.println("Agenda carregada da memoria local");
  else Serial.println("Usando agenda de demonstracao");

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.persistent(false);
  listarRedesWifi();
  Serial.printf("[WIFI] Rede configurada: %s\n", WIFI_SSID);
  Serial.println("[WIFI] A conexao sera iniciada pelo gerenciaWifi().");
  Serial.println("Comandos: t1 | tg | s | p | z | c<gramas> | cr | a | f | w");
}

void loop() {
  gerenciaWifi();
  lerSerial();
  lerBotao();
  lerBalanca();
  verificaHorarios();
  processaBalanca();
  verificaPrazos();
  atualizaSaidas();
  lerSensor();
  sincronizar();
  enviaTelegramPendente();
}