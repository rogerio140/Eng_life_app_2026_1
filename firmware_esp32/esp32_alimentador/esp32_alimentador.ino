/*
 * ============================================================================
 * EngLife - Firmware Base ESP32 Alimentador Automático
 * ============================================================================
 * Integrado às rotas da API em englife-auth-app/app.py:
 *   - POST /api/equipamento/autocadastro
 *   - POST /api/equipamento/heartbeat
 *   - POST /api/equipamento/status
 *   - GET  /api/equipamento/config?mac_address=<MAC>
 *   - GET  /api/equipamento/comandos?mac_address=<MAC>
 *   - POST /api/alimentador/historico
 *
 * Bibliotecas necessárias (Arduino IDE / PlatformIO):
 *   - WiFi (nativa do core ESP32)
 *   - HTTPClient (nativa do core ESP32)
 *   - ArduinoJson (v6 ou v7 - instalar pelo Library Manager)
 * ============================================================================
 */

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <time.h>

// ============================================================================
// CONFIGURAÇÕES DO USUÁRIO (AJUSTE CONFORME SEU AMBIENTE)
// ============================================================================
const char* WIFI_SSID     = "GLAIZ_2G";
const char* WIFI_PASSWORD = "12121254";

// Endereço do servidor Flask na rede local (IP atual do seu PC no Wi-Fi)
const char* SERVER_URL = "http://192.168.0.7:5000";
//const char* SERVER_URL = "https://eng-life-app-2026-2.onrender.com";
// Identificação inicial para autocadastro
const char* DEVICE_NOME      = "Alimentador ESP32";
const char* DEVICE_MODELO    = "ESP32 DevKit";
const char* FIRMWARE_VERSAO  = "1.0.0";
const char* LOCAL_NOME       = "Tanque Principal";
const char* LOCAL_TIPO       = "laboratorio";
const char* LOCAL_DESCRICAO  = "Cadastrado automaticamente pelo ESP32";

// Pinos de Hardware
const int PINO_MOTOR = 26;      // Saída para relé/MOSFET do motor
const int PINO_LED   = 2;       // LED indicador de status (GPIO 2 = LED onboard)
const bool RELE_ATIVO_LOW = false; // true se seu módulo relé aciona em LOW

// Intervalos de comunicação (em milissegundos)
const unsigned long INTERVALO_HEARTBEAT_MS     = 30000;  // 30s (backend considera offline após 2 min)
const unsigned long INTERVALO_COMANDOS_MS      = 5000;   // 5s
const unsigned long INTERVALO_CONFIG_MS        = 60000;  // 60s
const unsigned long INTERVALO_STATUS_MS        = 60000;  // 60s
const unsigned long INTERVALO_RECONEXAO_WIFI_MS = 30000; // 30s (reconexão Wi-Fi não-bloqueante)
const unsigned long INTERVALO_AUTOCADASTRO_MS  = 15000;  // 15s entre tentativas de autocadastro

// NTP (Horário de Brasília UTC-3)
const char* NTP_SERVER = "pool.ntp.org";
const long  GMT_OFFSET_SEC = -3 * 3600;
const int   DAYLIGHT_OFFSET_SEC = 0;

// ============================================================================
// ESTADO GLOBAL DO ALIMENTADOR
// ============================================================================
String macAddress = "";
bool cadastrado = false;

// Estado do motor (controle não-bloqueante)
bool motorLigado = false;
unsigned long motorInicioMs = 0;
unsigned long motorDuracaoMs = 0;
float pesoAlimentacaoAtual = 0.0f;
String modoAlimentacaoAtual = "manual";

// Nível de ração estimado (gramas) - pode ser substituído por sensor ultrassônico/célula de carga
float nivelRacaoAtual = 0.0f;
float capacidadeRacao = 0.0f;

// Configurações sincronizadas do servidor
struct ConfigAlimentador {
  bool ativa = false;
  int inicioMinutos = 8 * 60;      // 08:00
  int fimMinutos = 18 * 60;        // 18:00
  int intervaloSegundos = 3600;    // intervalo entre alimentações (backend envia em SEGUNDOS)
  float quantidadePorVez = 50.0f;  // gramas
  String diasSemana = "1,2,3,4,5,6,7";
  float constanteA = 0.1f;         // tempo = (peso * constanteA) + constanteB
  float constanteB = 0.0f;
  int tempoAcionamentoPadraoMs = 5000; // milissegundos (backend envia ex: 1050 ms)
} configAtual;

// Timers
unsigned long ultimoHeartbeatMs = 0;
unsigned long ultimoComandosMs  = 0;
unsigned long ultimoConfigMs    = 0;
unsigned long ultimoStatusMs    = 0;
unsigned long ultimaAlimentacaoAutoMs = 0;
unsigned long ultimoLogAutoMs   = 0;
unsigned long ultimaTentativaWifiMs = 0;
unsigned long ultimaTentativaCadastroMs = 0;
bool wifiConectadoAntes = false;

Preferences prefs;

// ============================================================================
// PERSISTÊNCIA LOCAL NA MEMÓRIA FLASH (SOBREVIVE A QUEDAS DE ENERGIA/WI-FI)
// ============================================================================
void salvarConfigLocal() {
  if (!prefs.begin("englife_cfg", false)) return;
  prefs.putBool("ativa", configAtual.ativa);
  prefs.putInt("inicioMin", configAtual.inicioMinutos);
  prefs.putInt("fimMin", configAtual.fimMinutos);
  prefs.putInt("intervSeg", configAtual.intervaloSegundos);
  prefs.putFloat("qtdVez", configAtual.quantidadePorVez);
  prefs.putString("dias", configAtual.diasSemana);
  prefs.putFloat("constA", configAtual.constanteA);
  prefs.putFloat("constB", configAtual.constanteB);
  prefs.putInt("tempoMs", configAtual.tempoAcionamentoPadraoMs);
  prefs.end();
  Serial.println("[FLASH] Configuracao salva na memoria interna.");
}

void carregarConfigLocal() {
  if (!prefs.begin("englife_cfg", true)) return;
  if (prefs.isKey("ativa")) {
    configAtual.ativa = prefs.getBool("ativa", false);
    configAtual.inicioMinutos = prefs.getInt("inicioMin", 8 * 60);
    configAtual.fimMinutos = prefs.getInt("fimMin", 18 * 60);
    configAtual.intervaloSegundos = prefs.getInt("intervSeg", 3600);
    configAtual.quantidadePorVez = prefs.getFloat("qtdVez", 50.0f);
    configAtual.diasSemana = prefs.getString("dias", "1,2,3,4,5,6,7");
    configAtual.constanteA = prefs.getFloat("constA", 0.1f);
    configAtual.constanteB = prefs.getFloat("constB", 0.0f);
    configAtual.tempoAcionamentoPadraoMs = prefs.getInt("tempoMs", 5000);
    Serial.printf("[FLASH] Config carregada | ativa=%d | janela=%02d:%02d-%02d:%02d | intervalo=%ds | qtd=%.1fg\n",
                  configAtual.ativa ? 1 : 0,
                  configAtual.inicioMinutos / 60, configAtual.inicioMinutos % 60,
                  configAtual.fimMinutos / 60, configAtual.fimMinutos % 60,
                  configAtual.intervaloSegundos,
                  configAtual.quantidadePorVez);
  } else {
    Serial.println("[FLASH] Nenhuma configuracao salva ainda.");
  }
  prefs.end();
}

// ============================================================================
// CONTROLE DE HARDWARE
// ============================================================================
void setMotorHardware(bool ligar) {
  motorLigado = ligar;
  if (RELE_ATIVO_LOW) {
    digitalWrite(PINO_MOTOR, ligar ? LOW : HIGH);
  } else {
    digitalWrite(PINO_MOTOR, ligar ? HIGH : LOW);
  }
  digitalWrite(PINO_LED, ligar ? HIGH : LOW);
}

void iniciarAlimentacao(float tempoSegundos, float pesoGramas, const String& modo) {
  if (tempoSegundos <= 0.0f) {
    if (pesoGramas > 0.0f && configAtual.constanteA > 0.0f) {
      tempoSegundos = (pesoGramas * configAtual.constanteA) + configAtual.constanteB;
    } else {
      tempoSegundos = (configAtual.tempoAcionamentoPadraoMs > 120)
                        ? (configAtual.tempoAcionamentoPadraoMs / 1000.0f)
                        : (float)configAtual.tempoAcionamentoPadraoMs;
    }
  }

  // Proteção de segurança: limita acionamento contínuo a 120s
  if (tempoSegundos > 120.0f) {
    tempoSegundos = 120.0f;
  }

  if (pesoGramas <= 0.0f && configAtual.constanteA > 0.0f) {
    pesoGramas = (tempoSegundos - configAtual.constanteB) / configAtual.constanteA;
    if (pesoGramas < 0.0f) pesoGramas = 0.0f;
  }

  Serial.printf("[MOTOR] Ligando por %.2fs (%.1fg) | Modo: %s\n",
                tempoSegundos, pesoGramas, modo.c_str());

  motorInicioMs = millis();
  motorDuracaoMs = (unsigned long)(tempoSegundos * 1000.0f);
  pesoAlimentacaoAtual = pesoGramas;
  modoAlimentacaoAtual = modo;
  setMotorHardware(true);
}

void pararAlimentacao(bool registrarHistorico);

// ============================================================================
// CONEXÃO WI-FI E NTP (NÃO-BLOQUEANTE NO LOOP)
// ============================================================================
void iniciarWiFiNoBoot() {
  Serial.printf("[WIFI] Conectando a %s", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.persistent(false);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  // Aguarda até 10s apenas no boot inicial; depois nunca trava o loop
  unsigned long inicio = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - inicio < 10000) {
    delay(250);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    wifiConectadoAntes = true;
    macAddress = WiFi.macAddress();
    macAddress.toUpperCase();
    Serial.printf("[WIFI] Conectado! IP: %s | MAC: %s\n",
                  WiFi.localIP().toString().c_str(), macAddress.c_str());
    configTime(GMT_OFFSET_SEC, DAYLIGHT_OFFSET_SEC, NTP_SERVER);
  } else {
    wifiConectadoAntes = false;
    ultimaTentativaWifiMs = millis();
    Serial.println("[WIFI] Sem Wi-Fi no boot. Operando em modo offline e tentando reconectar em segundo plano.");
  }
}

void gerenciarWiFiNaoBloqueante() {
  if (WiFi.status() == WL_CONNECTED) {
    if (!wifiConectadoAntes) {
      wifiConectadoAntes = true;
      macAddress = WiFi.macAddress();
      macAddress.toUpperCase();
      Serial.printf("[WIFI] Reconectado! IP: %s | MAC: %s\n",
                    WiFi.localIP().toString().c_str(), macAddress.c_str());
      configTime(GMT_OFFSET_SEC, DAYLIGHT_OFFSET_SEC, NTP_SERVER);
    }
    return;
  }

  if (wifiConectadoAntes) {
    wifiConectadoAntes = false;
    Serial.println("[WIFI] Conexao perdida! Motor e modo automatico continuam operando normalmente.");
  }

  // Tenta reconectar em segundo plano a cada 30s sem travar o loop
  if (millis() - ultimaTentativaWifiMs >= INTERVALO_RECONEXAO_WIFI_MS) {
    ultimaTentativaWifiMs = millis();
    Serial.println("[WIFI] Tentando reconectar em segundo plano...");
    WiFi.disconnect(false, false);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  }
}

// Clientes de rede globais (evita estouro de stack ao usar HTTPS/TLS no ESP32)
WiFiClientSecure secureClient;
WiFiClient plainClient;

// ============================================================================
// COMUNICAÇÃO COM A API FLASK (SUPORTA HTTP LOCAL E HTTPS NO RENDER)
// ============================================================================
bool iniciarRequisicao(HTTPClient& http, const String& caminho, int timeoutMs = 15000) {
  String base = String(SERVER_URL);
  while (base.endsWith("/")) {
    base.remove(base.length() - 1);
  }
  String url = base + caminho;

  http.setConnectTimeout(timeoutMs);
  http.setTimeout(timeoutMs);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);

  if (url.startsWith("https://")) {
    secureClient.setInsecure(); // Necessário para HTTPS no Render sem embutir certificado raiz
    secureClient.setTimeout(timeoutMs / 1000);
    return http.begin(secureClient, url);
  }
  return http.begin(plainClient, url);
}

bool fazerAutocadastro() {
  if (WiFi.status() != WL_CONNECTED) return false;

  HTTPClient http;
  if (!iniciarRequisicao(http, "/api/equipamento/autocadastro", 20000)) {
    Serial.println("[API] Falha ao iniciar conexao de autocadastro");
    return false;
  }
  http.addHeader("Content-Type", "application/json");

  JsonDocument doc;
  JsonObject id = doc["identificacao"].to<JsonObject>();
  id["mac"] = macAddress;
  id["nome"] = DEVICE_NOME;
  id["tipo"] = "alimentador";
  id["modelo"] = DEVICE_MODELO;
  id["versao_firmware"] = FIRMWARE_VERSAO;

  JsonObject loc = id["localizacao"].to<JsonObject>();
  loc["nome"] = LOCAL_NOME;
  loc["tipo"] = LOCAL_TIPO;
  loc["descricao"] = LOCAL_DESCRICAO;

  String payload;
  serializeJson(doc, payload);

  int httpCode = http.POST(payload);
  String resposta = (httpCode > 0) ? http.getString() : http.errorToString(httpCode);
  http.end();

  Serial.printf("[API] Autocadastro HTTP %d: %s\n", httpCode, resposta.c_str());
  return (httpCode == 200 || httpCode == 201);
}

void enviarHeartbeat() {
  if (WiFi.status() != WL_CONNECTED) return;

  HTTPClient http;
  if (!iniciarRequisicao(http, "/api/equipamento/heartbeat", 15000)) {
    return;
  }
  http.addHeader("Content-Type", "application/json");

  JsonDocument doc;
  doc["mac"] = macAddress;

  String payload;
  serializeJson(doc, payload);

  int httpCode = http.POST(payload);
  if (httpCode < 0) {
    Serial.printf("[API] Heartbeat erro %d (%s)\n", httpCode, http.errorToString(httpCode).c_str());
  } else {
    Serial.printf("[API] Heartbeat HTTP %d\n", httpCode);
  }
  http.end();
}

void enviarStatus() {
  if (WiFi.status() != WL_CONNECTED) return;

  HTTPClient http;
  if (!iniciarRequisicao(http, "/api/equipamento/status", 15000)) {
    return;
  }
  http.addHeader("Content-Type", "application/json");

  JsonDocument doc;
  doc["mac"] = macAddress;
  doc["nivel_racao"] = nivelRacaoAtual;
  doc["motor_ligado"] = motorLigado;

  String payload;
  serializeJson(doc, payload);

  int httpCode = http.POST(payload);
  http.end();

  Serial.printf("[API] Status HTTP %d (racao=%.1fg, motor=%d)\n",
                httpCode, nivelRacaoAtual, motorLigado ? 1 : 0);
}

void enviarHistoricoAlimentacao(float quantidadeGramas, float tempoSegundos, const String& modo) {
  if (WiFi.status() != WL_CONNECTED) return;

  HTTPClient http;
  if (!iniciarRequisicao(http, "/api/alimentador/historico", 15000)) {
    return;
  }
  http.addHeader("Content-Type", "application/json");

  JsonDocument doc;
  doc["mac"] = macAddress;
  doc["quantidade_racao"] = quantidadeGramas;
  doc["tempo_acionamento"] = tempoSegundos;
  doc["modo"] = modo;

  String payload;
  serializeJson(doc, payload);

  int httpCode = http.POST(payload);
  http.end();

  Serial.printf("[API] Historico HTTP %d (%.1fg / %.2fs / %s)\n",
                httpCode, quantidadeGramas, tempoSegundos, modo.c_str());
}

int parseHoraParaMinutos(const char* hhmmss, int padrao) {
  if (!hhmmss) return padrao;
  int h = 0, m = 0;
  if (sscanf(hhmmss, "%d:%d", &h, &m) == 2) {
    return h * 60 + m;
  }
  return padrao;
}

void buscarConfiguracoes() {
  if (WiFi.status() != WL_CONNECTED) return;

  HTTPClient http;
  if (!iniciarRequisicao(http, "/api/equipamento/config?mac_address=" + macAddress, 15000)) {
    return;
  }

  int httpCode = http.GET();
  if (httpCode == 200) {
    String resposta = http.getString();
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, resposta);
    if (!err) {
      if (doc["alimentador"].is<JsonObject>()) {
        capacidadeRacao = doc["alimentador"]["capacidade_racao"] | capacidadeRacao;
        nivelRacaoAtual = doc["alimentador"]["nivel_racao_atual"] | nivelRacaoAtual;
      }
      if (doc["configuracao"].is<JsonObject>()) {
        JsonObject cfg = doc["configuracao"];
        bool novaAtiva = cfg["ativa"] | false;
        int novoInicio = parseHoraParaMinutos(cfg["horario_inicio"], 8 * 60);
        int novoFim = parseHoraParaMinutos(cfg["horario_fim"], 18 * 60);
        int novoIntervaloSeg = cfg["intervalo_alimentacao"] | 3600;
        float novaQtd = cfg["quantidade_por_alimentacao"] | 50.0f;
        String novosDias = String((const char*)(cfg["dias_semana"] | "1,2,3,4,5,6,7"));

        // Se o agendamento mudou ou foi reativado, reseta o timer para aplicar imediatamente
        if (novaAtiva != configAtual.ativa ||
            novoInicio != configAtual.inicioMinutos ||
            novoFim != configAtual.fimMinutos ||
            novoIntervaloSeg != configAtual.intervaloSegundos) {
          ultimaAlimentacaoAutoMs = 0;
        }

        configAtual.ativa = novaAtiva;
        configAtual.inicioMinutos = novoInicio;
        configAtual.fimMinutos = novoFim;
        configAtual.intervaloSegundos = novoIntervaloSeg;
        configAtual.quantidadePorVez = novaQtd;
        configAtual.diasSemana = novosDias;
      }
      if (doc["calibracao"].is<JsonObject>()) {
        JsonObject cal = doc["calibracao"];
        configAtual.constanteA = cal["constante_a"] | 0.1f;
        configAtual.constanteB = cal["constante_b"] | 0.0f;
        configAtual.tempoAcionamentoPadraoMs = cal["tempo_acionamento"] | 5000;
      }
      Serial.printf("[API] Config sincronizada | ativa=%d | janela=%02d:%02d-%02d:%02d | intervalo=%ds | qtd=%.1fg\n",
                    configAtual.ativa ? 1 : 0,
                    configAtual.inicioMinutos / 60, configAtual.inicioMinutos % 60,
                    configAtual.fimMinutos / 60, configAtual.fimMinutos % 60,
                    configAtual.intervaloSegundos,
                    configAtual.quantidadePorVez);
      salvarConfigLocal();
    }
  } else {
    Serial.printf("[API] Erro ao buscar config: HTTP %d\n", httpCode);
  }
  http.end();
}

void processarComando(const String& comando, JsonObject parametros) {
  Serial.printf("[CMD] Executando comando: %s\n", comando.c_str());

  if (comando == "alimentar") {
    float tempo = parametros["tempo"] | 0.0f;
    float peso  = parametros["peso"]  | 0.0f;
    iniciarAlimentacao(tempo, peso, "manual");
  } else if (comando == "parar") {
    pararAlimentacao(false);
  } else if (comando == "calibrar") {
    float tempo1 = parametros["tempo1"] | 5.0f;
    Serial.printf("[CMD] Calibracao solicitada (tempo1=%.2fs)\n", tempo1);
    iniciarAlimentacao(tempo1, 0.0f, "calibracao");
  } else if (comando == "configurar") {
    buscarConfiguracoes();
  } else if (comando == "reset") {
    Serial.println("[CMD] Reiniciando ESP32...");
    delay(500);
    ESP.restart();
  } else {
    Serial.printf("[CMD] Comando desconhecido: %s\n", comando.c_str());
  }
}

void buscarComandosPendentes() {
  if (WiFi.status() != WL_CONNECTED) return;

  HTTPClient http;
  if (!iniciarRequisicao(http, "/api/equipamento/comandos?mac_address=" + macAddress, 15000)) {
    return;
  }

  int httpCode = http.GET();
  if (httpCode == 200) {
    String resposta = http.getString();
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, resposta);
    if (!err && doc["comandos"].is<JsonArray>()) {
      JsonArray comandos = doc["comandos"].as<JsonArray>();
      for (JsonObject item : comandos) {
        String cmd = item["comando"] | "";
        JsonObject params = item["parametros"].as<JsonObject>();
        if (cmd.length() > 0) {
          processarComando(cmd, params);
        }
      }
    }
  }
  http.end();
}

void pararAlimentacao(bool registrarHistorico) {
  if (!motorLigado) return;

  unsigned long decorridoMs = millis() - motorInicioMs;
  float tempoRealSeg = decorridoMs / 1000.0f;

  setMotorHardware(false);
  Serial.printf("[MOTOR] Desligado após %.2fs\n", tempoRealSeg);

  if (registrarHistorico && modoAlimentacaoAtual != "calibracao") {
    if (nivelRacaoAtual >= pesoAlimentacaoAtual) {
      nivelRacaoAtual -= pesoAlimentacaoAtual;
    } else {
      nivelRacaoAtual = 0.0f;
    }
    enviarHistoricoAlimentacao(pesoAlimentacaoAtual, tempoRealSeg, modoAlimentacaoAtual);
    enviarStatus();
  }
}

// ============================================================================
// AGENDAMENTO AUTOMÁTICO
// ============================================================================
void verificarAgendamentoAutomatico() {
  if (motorLigado) return;

  bool logarAgora = (millis() - ultimoLogAutoMs >= 15000);
  if (logarAgora) ultimoLogAutoMs = millis();

  if (!configAtual.ativa) {
    if (logarAgora) Serial.println("[AUTO] Modo automatico DESATIVADO (ativa=false no servidor)");
    return;
  }
  if (configAtual.intervaloSegundos <= 0) {
    if (logarAgora) Serial.println("[AUTO] Intervalo invalido (<= 0s)");
    return;
  }

  struct tm timeinfo;
  if (!getLocalTime(&timeinfo, 100)) {
    if (logarAgora) Serial.println("[AUTO] Aguardando sincronizacao de horario NTP...");
    return;
  }

  // Verifica dia da semana (tm_wday: 0=Dom..6=Sab -> converte para 1=Seg..7=Dom)
  int diaSemana = (timeinfo.tm_wday == 0) ? 7 : timeinfo.tm_wday;
  if (configAtual.diasSemana.indexOf(String(diaSemana)) == -1) {
    if (logarAgora) {
      Serial.printf("[AUTO] Dia %d fora dos dias configurados (%s)\n",
                    diaSemana, configAtual.diasSemana.c_str());
    }
    return;
  }

  int minutosAgora = timeinfo.tm_hour * 60 + timeinfo.tm_min;
  if (minutosAgora < configAtual.inicioMinutos || minutosAgora > configAtual.fimMinutos) {
    if (logarAgora) {
      Serial.printf("[AUTO] Fora da janela (%02d:%02d | config: %02d:%02d-%02d:%02d)\n",
                    timeinfo.tm_hour, timeinfo.tm_min,
                    configAtual.inicioMinutos / 60, configAtual.inicioMinutos % 60,
                    configAtual.fimMinutos / 60, configAtual.fimMinutos % 60);
    }
    return;
  }

  unsigned long intervaloMs = (unsigned long)configAtual.intervaloSegundos * 1000UL;
  if (ultimaAlimentacaoAutoMs == 0 || (millis() - ultimaAlimentacaoAutoMs) >= intervaloMs) {
    ultimaAlimentacaoAutoMs = millis();
    Serial.printf("[AUTO] Disparando alimentacao automatica (%02d:%02d:%02d | %.1fg | intervalo=%ds)\n",
                  timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec,
                  configAtual.quantidadePorVez, configAtual.intervaloSegundos);
    iniciarAlimentacao(0.0f, configAtual.quantidadePorVez, "automatico");
  }
}

// ============================================================================
// SETUP E LOOP PRINCIPAL
// ============================================================================
void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("\n=== EngLife ESP32 Alimentador ===");
  Serial.printf("[CFG] Servidor: %s\n", SERVER_URL);
  Serial.flush();

  pinMode(PINO_MOTOR, OUTPUT);
  pinMode(PINO_LED, OUTPUT);
  setMotorHardware(false);

  // Carrega a última configuração salva na Flash antes mesmo do Wi-Fi
  carregarConfigLocal();

  iniciarWiFiNoBoot();

  if (WiFi.status() == WL_CONNECTED) {
    cadastrado = fazerAutocadastro();
    buscarConfiguracoes();
    enviarHeartbeat();
    enviarStatus();
  }
}

void loop() {
  unsigned long agora = millis();

  // 1. PRIORIDADE MÁXIMA: desliga o motor no tempo exato (independente de Wi-Fi)
  if (motorLigado && (agora - motorInicioMs >= motorDuracaoMs)) {
    pararAlimentacao(true);
  }

  // 2. PRIORIDADE ALTA: agendamento automático roda mesmo sem Wi-Fi ou sem servidor
  verificarAgendamentoAutomatico();

  // 3. Gerencia Wi-Fi sem travar o loop
  gerenciarWiFiNaoBloqueante();
  if (WiFi.status() != WL_CONNECTED) {
    return;
  }

  // 4. Garante autocadastro sem travar em loop contínuo (tenta a cada 15s)
  if (!cadastrado && (agora - ultimaTentativaCadastroMs >= INTERVALO_AUTOCADASTRO_MS)) {
    ultimaTentativaCadastroMs = agora;
    cadastrado = fazerAutocadastro();
  }

  // 5. Heartbeat periódico
  if (agora - ultimoHeartbeatMs >= INTERVALO_HEARTBEAT_MS) {
    ultimoHeartbeatMs = agora;
    enviarHeartbeat();
  }

  // 6. Polling de comandos remotos
  if (agora - ultimoComandosMs >= INTERVALO_COMANDOS_MS) {
    ultimoComandosMs = agora;
    buscarComandosPendentes();
  }

  // 7. Sincronização de configurações e calibração
  if (agora - ultimoConfigMs >= INTERVALO_CONFIG_MS) {
    ultimoConfigMs = agora;
    buscarConfiguracoes();
  }

  // 8. Envio periódico de status
  if (agora - ultimoStatusMs >= INTERVALO_STATUS_MS) {
    ultimoStatusMs = agora;
    enviarStatus();
  }
}
