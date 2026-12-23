/*
 * ============================================================
 *  Datalogger ESP32 — EngLife
 *  Baseado em englife-auth-app/Simula_datalogger.py e app.py:
 *  - Coleta temperatura de 3 sensores DS18B20 (água/estufa/externa)
 *  - Grava localmente no cartão SD (com RTC DS1307 + NTP)
 *  - Autocadastro (/api/equipamento/autocadastro)
 *  - Sincronização dinâmica de config (/api/datalogger/config)
 *  - Polling de comandos remotos (/api/equipamento/comandos)
 *  - Heartbeat a cada 30s (/api/equipamento/heartbeat)
 *  - Status e firmware (/api/datalogger/status)
 *  - Envio de leituras (/api/datalogger/dados)
 *  - Suporte a HTTP local e HTTPS (Render) + Wi-Fi não-bloqueante
 * ============================================================
 */

#include <SD.h>
#include <SPI.h>
#include <RTClib.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "FS.h"
#include <TimeLib.h>

// ============================================
// CONFIGURAÇÃO DO SERVIDOR E IDENTIFICAÇÃO
// ============================================
String serverUrl            = "http://192.168.0.7:5000";   // Pode ser sobrescrito via SERVER_URL= no /conf.txt
String macAddress           = "AA:BB:CC:DD:EE:01";         // Se vazio "", usa WiFi.macAddress() automaticamente
String nomeDatalogger       = "Datalogger EngLife 1";      // Sincronizado com banco e /conf.txt
const char* MODELO_DEVICE   = "ESP32 DevKit V1";
const char* VERSAO_FIRMWARE = "2.1.0";
String localNome            = "Englife";                   // Sincronizado com banco e /conf.txt
String localTipo            = "estufa";                    // Sincronizado com banco e /conf.txt

// Limites de temperatura sincronizados entre banco e /conf.txt
float limAguaMin = 20.0f,    limAguaMax = 30.0f;
float limEstufaMin = 25.0f,  limEstufaMax = 35.0f;
float limExternaMin = 15.0f, limExternaMax = 40.0f;

// ============================================
// PINOS (HARDWARE)
// ============================================
const int chipSelect      = 5;   // CS do módulo SD
#define ONE_WIRE_BUS1     14     // Sensor água
#define ONE_WIRE_BUS2     27     // Sensor estufa
#define ONE_WIRE_BUS3     26     // Sensor externa
#define LED_PIN           17     // LED de status
#define LED_ERRO_SD_PIN   33     // LED de erro do SD

// ============================================
// OBJETOS GLOBAIS
// ============================================
File myFile;
RTC_DS1307 rtc;

OneWire oneWire1(ONE_WIRE_BUS1);
OneWire oneWire2(ONE_WIRE_BUS2);
OneWire oneWire3(ONE_WIRE_BUS3);

DallasTemperature sensor1(&oneWire1);
DallasTemperature sensor2(&oneWire2);
DallasTemperature sensor3(&oneWire3);

// Clientes HTTP/HTTPS globais (evita estouro de stack no ESP32)
WiFiClientSecure secureClient;
WiFiClient plainClient;

// ============================================
// VARIÁVEIS GLOBAIS E TEMPORIZADORES
// ============================================
String wifiSSID     = "";
String wifiPassword = "";

unsigned long intervaloMinutos         = 1;     // Padrão local do conf.txt (min)
unsigned long intervaloLeituraSegundos = 60;    // Aplicado na rotina principal (atualizado pelo servidor)
String nomeArquivo     = "/datalog.txt";
const char* ARQ_PENDENTES = "/pendentes.txt";
const char* ARQ_PEND_TMP  = "/pendentes.tmp";

bool cadastrado = false;
bool wifiConectadoAntes = false;
int sensoresAtivosContagem = 3;

// Intervalos fixos da rotina principal (ms)
const unsigned long INTERVALO_COMANDOS_MS       = 5000;   // 5s  - polling de comandos ('configurar', 'ler', 'reset')
const unsigned long INTERVALO_SYNC_PENDENTES_MS = 10000;  // 10s - reenvio gradual da fila offline (/pendentes.txt)
const unsigned long INTERVALO_HEARTBEAT_MS      = 30000;  // 30s - mantém Online (timeout do backend = 120s)
const unsigned long INTERVALO_STATUS_MS         = 60000;  // 60s - envia firmware e sensores ativos
const unsigned long INTERVALO_CONFIG_MS         = 60000;  // 60s - sincroniza intervalo_leitura
const unsigned long INTERVALO_RECONEXAO_WIFI_MS = 30000;  // 30s - reconexão Wi-Fi não-bloqueante
const unsigned long INTERVALO_AUTOCADASTRO_MS   = 15000;  // 15s - retry de autocadastro
const int MAX_PENDENTES_POR_CICLO               = 5;      // Envia até 5 registros por ciclo sem travar o loop

DateTime ultimaColeta;
unsigned long ultimoHeartbeatMs         = 0;
unsigned long ultimoComandosMs          = 0;
unsigned long ultimoStatusMs            = 0;
unsigned long ultimoConfigMs            = 0;
unsigned long ultimoSyncPendentesMs     = 0;
unsigned long ultimaTentativaWifiMs     = 0;
unsigned long ultimaTentativaCadastroMs = 0;

// --- NTP ---
const char* ntpServer          = "pool.ntp.org";
const long  gmtOffset_sec      = -3 * 3600;  // Horário de Brasília
const int   daylightOffset_sec = 0;

// ============================================
// UTILITÁRIOS DE TEMPO
// ============================================
void atualizarRTCviaNTP() {
    Serial.println("[NTP] Sincronizando hora via NTP...");
    configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);
    struct tm timeinfo;
    if (getLocalTime(&timeinfo, 5000)) {
        rtc.adjust(DateTime(
            timeinfo.tm_year + 1900,
            timeinfo.tm_mon + 1,
            timeinfo.tm_mday,
            timeinfo.tm_hour,
            timeinfo.tm_min,
            timeinfo.tm_sec
        ));
        Serial.println("[NTP] RTC atualizado com sucesso.");
    } else {
        Serial.println("[NTP] Erro ao obter hora via NTP (mantendo hora do RTC).");
    }
}

String obterDataHora() {
    DateTime agora = rtc.now();
    char buffer[24];
    sprintf(buffer, "%02d/%02d/%04d\t%02d:%02d:%02d",
            agora.day(), agora.month(), agora.year(),
            agora.hour(), agora.minute(), agora.second());
    return String(buffer);
}

String obterTimestampServidor() {
    DateTime agora = rtc.now();
    char buffer[24];
    sprintf(buffer, "%04d-%02d-%02d %02d:%02d:%02d",
            agora.year(), agora.month(), agora.day(),
            agora.hour(), agora.minute(), agora.second());
    return String(buffer);
}

bool passouTempo(DateTime referencia, unsigned long segundos) {
    DateTime agora = rtc.now();
    TimeSpan diff = agora - referencia;
    return diff.totalseconds() >= (long)segundos;
}

// ============================================
// CARTÃO SD
// ============================================
bool inicializarSD(int tentativasMax) {
    for (int tentativa = 1; tentativa <= tentativasMax; tentativa++) {
        if (SD.begin(chipSelect)) {
            Serial.println("[SD] Cartão SD inicializado com sucesso!");
            digitalWrite(LED_ERRO_SD_PIN, LOW);
            return true;
        } else {
            digitalWrite(LED_ERRO_SD_PIN, HIGH);
            Serial.printf("[SD] Erro ao inicializar SD. Tentativa %d/%d\n", tentativa, tentativasMax);
            delay(1000);
        }
    }
    Serial.println("[SD] Falha ao inicializar SD após múltiplas tentativas.");
    return false;
}

bool criarArquivo(const String& nome) {
    if (SD.exists(nome)) return false;
    myFile = SD.open(nome, FILE_WRITE);
    if (myFile) {
        myFile.close();
        return true;
    }
    return false;
}

bool escreverArquivo(const String& nome, const String& conteudo) {
    myFile = SD.open(nome, FILE_APPEND);
    if (myFile) {
        myFile.println(conteudo);
        myFile.close();
        return true;
    }
    return false;
}

void carregarConfiguracoesSD() {
    myFile = SD.open("/conf.txt");
    if (!myFile) {
        Serial.println("[SD] /conf.txt não encontrado. Usando padrões.");
        return;
    }
    while (myFile.available()) {
        String linha = myFile.readStringUntil('\n');
        linha.trim();
        if (linha.startsWith("INTERVALO=")) {
            long val = linha.substring(10).toInt();
            if (val > 0) {
                intervaloMinutos = (unsigned long)val;
                intervaloLeituraSegundos = intervaloMinutos * 60;
            }
        } else if (linha.startsWith("INTERVALO_ENVIO=")) {
            long val = linha.substring(16).toInt();
            if (val >= 5) {
                intervaloLeituraSegundos = (unsigned long)val;
            }
        } else if (linha.startsWith("ARQUIVO=")) {
            nomeArquivo = linha.substring(8);
            nomeArquivo.trim();
            if (!nomeArquivo.endsWith(".txt")) nomeArquivo += ".txt";
            if (!nomeArquivo.startsWith("/")) nomeArquivo = "/" + nomeArquivo;
        } else if (linha.startsWith("WIFI_SSID=")) {
            wifiSSID = linha.substring(10);
            wifiSSID.trim();
        } else if (linha.startsWith("WIFI_PASSWORD=")) {
            wifiPassword = linha.substring(14);
            wifiPassword.trim();
        } else if (linha.startsWith("SERVER_URL=")) {
            String u = linha.substring(11);
            u.trim();
            if (u.length() > 0) serverUrl = u;
        } else if (linha.startsWith("MAC_ADDRESS=")) {
            String m = linha.substring(12);
            m.trim();
            m.toUpperCase();
            if (m.length() > 0) macAddress = m;
        } else if (linha.startsWith("NOME=")) {
            String n = linha.substring(5);
            n.trim();
            if (n.length() > 0) nomeDatalogger = n;
        } else if (linha.startsWith("LOCAL_NOME=")) {
            String ln = linha.substring(11);
            ln.trim();
            if (ln.length() > 0) localNome = ln;
        } else if (linha.startsWith("LOCAL_TIPO=")) {
            String lt = linha.substring(11);
            lt.trim();
            if (lt.length() > 0) localTipo = lt;
        } else if (linha.startsWith("LIM_AGUA_MIN=")) {
            limAguaMin = linha.substring(13).toFloat();
        } else if (linha.startsWith("LIM_AGUA_MAX=")) {
            limAguaMax = linha.substring(13).toFloat();
        } else if (linha.startsWith("LIM_ESTUFA_MIN=")) {
            limEstufaMin = linha.substring(15).toFloat();
        } else if (linha.startsWith("LIM_ESTUFA_MAX=")) {
            limEstufaMax = linha.substring(15).toFloat();
        } else if (linha.startsWith("LIM_EXTERNA_MIN=")) {
            limExternaMin = linha.substring(16).toFloat();
        } else if (linha.startsWith("LIM_EXTERNA_MAX=")) {
            limExternaMax = linha.substring(16).toFloat();
        }
    }
    myFile.close();
    Serial.printf("[SD] Config carregada | nome=%s | intervalo=%lus | arquivo=%s | SSID=%s | server=%s\n",
                  nomeDatalogger.c_str(), intervaloLeituraSegundos, nomeArquivo.c_str(), wifiSSID.c_str(), serverUrl.c_str());
}

void salvarConfiguracoesSD() {
    const char* tmpCfg = "/conf.tmp";
    if (SD.exists(tmpCfg)) SD.remove(tmpCfg);

    File f = SD.open(tmpCfg, FILE_WRITE);
    if (!f) {
        Serial.println("[SD] Erro ao abrir /conf.tmp para atualizar configurações.");
        return;
    }

    unsigned long intervMin = max(1UL, intervaloLeituraSegundos / 60UL);
    f.println("WIFI_SSID=" + wifiSSID);
    f.println("WIFI_PASSWORD=" + wifiPassword);
    f.println("SERVER_URL=" + serverUrl);
    f.println("MAC_ADDRESS=" + macAddress);
    f.println("NOME=" + nomeDatalogger);
    f.println("LOCAL_NOME=" + localNome);
    f.println("LOCAL_TIPO=" + localTipo);
    f.println("ARQUIVO=" + nomeArquivo);
    f.println("INTERVALO=" + String(intervMin));
    f.println("INTERVALO_ENVIO=" + String(intervaloLeituraSegundos));
    f.println("LIM_AGUA_MIN=" + String(limAguaMin, 1));
    f.println("LIM_AGUA_MAX=" + String(limAguaMax, 1));
    f.println("LIM_ESTUFA_MIN=" + String(limEstufaMin, 1));
    f.println("LIM_ESTUFA_MAX=" + String(limEstufaMax, 1));
    f.println("LIM_EXTERNA_MIN=" + String(limExternaMin, 1));
    f.println("LIM_EXTERNA_MAX=" + String(limExternaMax, 1));
    f.close();

    if (SD.exists("/conf.txt")) SD.remove("/conf.txt");
    SD.rename(tmpCfg, "/conf.txt");
    Serial.println("[SD] /conf.txt atualizado com as configurações mais recentes!");
}

// ============================================
// SENSORES DS18B20
// ============================================
void inicializarSensores() {
    sensor1.begin();
    sensor2.begin();
    sensor3.begin();
    pinMode(LED_PIN, OUTPUT);
    digitalWrite(LED_PIN, LOW);
}

float lerSensorTemperatura(DallasTemperature& sensor) {
    sensor.requestTemperatures();
    return sensor.getTempCByIndex(0);
}

// ============================================
// WI-FI NÃO-BLOQUEANTE
// ============================================
void definirMacSeNecessario() {
    if (macAddress.length() == 0) {
        macAddress = WiFi.macAddress();
    }
    macAddress.trim();
    macAddress.toUpperCase();
}

void iniciarWiFiNoBoot() {
    if (wifiSSID.length() == 0 || wifiPassword.length() == 0) {
        Serial.println("[WIFI] Wi-Fi não configurado no /conf.txt (operando somente em SD).");
        return;
    }

    Serial.printf("[WIFI] Conectando a %s", wifiSSID.c_str());
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.persistent(false);
    WiFi.begin(wifiSSID.c_str(), wifiPassword.c_str());

    unsigned long inicio = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - inicio < 10000) {
        delay(250);
        Serial.print(".");
    }
    Serial.println();

    definirMacSeNecessario();

    if (WiFi.status() == WL_CONNECTED) {
        wifiConectadoAntes = true;
        Serial.printf("[WIFI] Conectado! IP: %s | MAC: %s\n",
                      WiFi.localIP().toString().c_str(), macAddress.c_str());
    } else {
        wifiConectadoAntes = false;
        ultimaTentativaWifiMs = millis();
        Serial.println("[WIFI] Sem Wi-Fi no boot. Coleta no SD continua e reconexão rodará em segundo plano.");
    }
}

void gerenciarWiFiNaoBloqueante() {
    if (wifiSSID.length() == 0 || wifiPassword.length() == 0) return;

    if (WiFi.status() == WL_CONNECTED) {
        if (!wifiConectadoAntes) {
            wifiConectadoAntes = true;
            definirMacSeNecessario();
            Serial.printf("[WIFI] Reconectado! IP: %s | MAC: %s\n",
                          WiFi.localIP().toString().c_str(), macAddress.c_str());
            atualizarRTCviaNTP();
        }
        return;
    }

    if (wifiConectadoAntes) {
        wifiConectadoAntes = false;
        Serial.println("[WIFI] Conexão perdida! Coleta local no cartão SD continua operando normalmente.");
    }

    if (millis() - ultimaTentativaWifiMs >= INTERVALO_RECONEXAO_WIFI_MS) {
        ultimaTentativaWifiMs = millis();
        Serial.println("[WIFI] Tentando reconectar em segundo plano...");
        WiFi.disconnect(false, false);
        WiFi.begin(wifiSSID.c_str(), wifiPassword.c_str());
    }
}

// ============================================
// COMUNICAÇÃO HTTP/HTTPS — API DO SIMULADOR
// ============================================
bool iniciarRequisicao(HTTPClient& http, const String& caminho, int timeoutMs = 15000) {
    String base = serverUrl;
    while (base.endsWith("/")) {
        base.remove(base.length() - 1);
    }
    String url = base + caminho;

    http.setConnectTimeout(timeoutMs);
    http.setTimeout(timeoutMs);
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);

    if (url.startsWith("https://")) {
        secureClient.setInsecure();
        secureClient.setTimeout(timeoutMs / 1000);
        return http.begin(secureClient, url);
    }
    return http.begin(plainClient, url);
}

bool postJSON(const String& endpoint, const String& jsonBody, int timeoutMs = 15000) {
    if (WiFi.status() != WL_CONNECTED) return false;

    HTTPClient http;
    if (!iniciarRequisicao(http, endpoint, timeoutMs)) {
        Serial.println("[API] Falha ao iniciar conexão: " + endpoint);
        return false;
    }
    http.addHeader("Content-Type", "application/json");

    int code = http.POST(jsonBody);
    String resposta = (code > 0) ? http.getString() : http.errorToString(code);
    http.end();

    if (code == 200 || code == 201) {
        Serial.printf("[API] POST OK [%d] %s\n", code, endpoint.c_str());
        return true;
    }
    Serial.printf("[API] POST FALHOU [%d] %s -> %s\n", code, endpoint.c_str(), resposta.c_str());
    return false;
}

bool autocadastrar() {
    JsonDocument doc;
    JsonObject id = doc["identificacao"].to<JsonObject>();
    id["mac"] = macAddress;
    id["nome"] = nomeDatalogger;
    id["tipo"] = "datalogger";
    id["modelo"] = MODELO_DEVICE;
    id["versao_firmware"] = VERSAO_FIRMWARE;

    JsonObject loc = id["localizacao"].to<JsonObject>();
    loc["nome"] = localNome;
    loc["tipo"] = localTipo;

    JsonArray sensores = id["sensores"].to<JsonArray>();
    JsonObject s1 = sensores.add<JsonObject>();
    s1["nome"] = "Sensor Temperatura Água";
    s1["tipo"] = "temperatura";
    s1["posicao"] = "agua";
    s1["unidade"] = "°C";
    s1["endereco"] = "DS18B20_agua";

    JsonObject s2 = sensores.add<JsonObject>();
    s2["nome"] = "Sensor Temperatura Estufa";
    s2["tipo"] = "temperatura";
    s2["posicao"] = "estufa";
    s2["unidade"] = "°C";
    s2["endereco"] = "DS18B20_estufa";

    JsonObject s3 = sensores.add<JsonObject>();
    s3["nome"] = "Sensor Temperatura Externa";
    s3["tipo"] = "temperatura";
    s3["posicao"] = "externa";
    s3["unidade"] = "°C";
    s3["endereco"] = "DS18B20_externa";

    String payload;
    serializeJson(doc, payload);
    return postJSON("/api/equipamento/autocadastro", payload, 20000);
}

void obterConfiguracoesServidor() {
    if (WiFi.status() != WL_CONNECTED) return;

    HTTPClient http;
    if (!iniciarRequisicao(http, "/api/datalogger/config?mac_address=" + macAddress, 15000)) {
        return;
    }

    int code = http.GET();
    if (code == 200) {
        String resposta = http.getString();
        JsonDocument doc;
        if (!deserializeJson(doc, resposta) && doc["config"].is<JsonObject>()) {
            JsonObject cfg = doc["config"];
            bool mudou = false;

            unsigned long novoIntervalo = cfg["intervalo_leitura"] | intervaloLeituraSegundos;
            if (novoIntervalo < 5) novoIntervalo = 5;
            if (novoIntervalo != intervaloLeituraSegundos) {
                Serial.printf("[API] Intervalo atualizado pelo banco: %lus -> %lus\n",
                              intervaloLeituraSegundos, novoIntervalo);
                intervaloLeituraSegundos = novoIntervalo;
                mudou = true;
            }

            String novoNome = String((const char*)(cfg["nome"] | ""));
            novoNome.trim();
            if (novoNome.length() > 0 && novoNome != nomeDatalogger) {
                nomeDatalogger = novoNome;
                mudou = true;
            }

            String novoLocalNome = String((const char*)(cfg["localizacao_nome"] | ""));
            novoLocalNome.trim();
            if (novoLocalNome.length() > 0 && novoLocalNome != localNome) {
                localNome = novoLocalNome;
                mudou = true;
            }

            String novoLocalTipo = String((const char*)(cfg["localizacao_tipo"] | ""));
            novoLocalTipo.trim();
            if (novoLocalTipo.length() > 0 && novoLocalTipo != localTipo) {
                localTipo = novoLocalTipo;
                mudou = true;
            }

            if (cfg["limites"].is<JsonObject>()) {
                JsonObject lim = cfg["limites"];
                if (lim["agua"].is<JsonObject>()) {
                    float mn = lim["agua"]["min"] | limAguaMin;
                    float mx = lim["agua"]["max"] | limAguaMax;
                    if (mn != limAguaMin || mx != limAguaMax) { limAguaMin = mn; limAguaMax = mx; mudou = true; }
                }
                if (lim["estufa"].is<JsonObject>()) {
                    float mn = lim["estufa"]["min"] | limEstufaMin;
                    float mx = lim["estufa"]["max"] | limEstufaMax;
                    if (mn != limEstufaMin || mx != limEstufaMax) { limEstufaMin = mn; limEstufaMax = mx; mudou = true; }
                }
                if (lim["externa"].is<JsonObject>()) {
                    float mn = lim["externa"]["min"] | limExternaMin;
                    float mx = lim["externa"]["max"] | limExternaMax;
                    if (mn != limExternaMin || mx != limExternaMax) { limExternaMin = mn; limExternaMax = mx; mudou = true; }
                }
            }

            Serial.printf("[API] Config sincronizada | nome=%s | intervalo=%lus\n",
                          nomeDatalogger.c_str(), intervaloLeituraSegundos);

            // Se houve qualquer alteração no banco de dados, atualiza o /conf.txt no cartão SD
            if (mudou) {
                salvarConfiguracoesSD();
            }
        }
    } else {
        Serial.printf("[API] Erro ao obter config [%d]\n", code);
    }
    http.end();
}

bool enviarHeartbeat() {
    JsonDocument doc;
    doc["mac"] = macAddress;
    doc["timestamp"] = obterTimestampServidor();

    String payload;
    serializeJson(doc, payload);
    return postJSON("/api/equipamento/heartbeat", payload, 10000);
}

bool enviarStatusDatalogger(bool sincronizarConfigComBanco = false) {
    JsonDocument doc;
    doc["mac_address"] = macAddress;
    doc["status"] = "online";
    doc["versao_firmware"] = VERSAO_FIRMWARE;
    doc["sensores_ativos"] = sensoresAtivosContagem;

    // Ao conectar no boot, envia as configurações locais do /conf.txt para atualizar o banco
    if (sincronizarConfigComBanco) {
        doc["intervalo_leitura"] = intervaloLeituraSegundos;
        doc["nome"] = nomeDatalogger;
    }

    String payload;
    serializeJson(doc, payload);
    return postJSON("/api/datalogger/status", payload, 10000);
}

bool enviarDadosSensores(float tempAgua, float tempEstufa, float tempExterna, const String& timestampOverride = "") {
    JsonDocument doc;
    doc["mac"] = macAddress;
    doc["timestamp"] = (timestampOverride.length() > 0) ? timestampOverride : obterTimestampServidor();

    JsonObject sensores = doc["sensores"].to<JsonObject>();
    int validos = 0;

    if (tempAgua > -50.0f) {
        sensores["agua"] = roundf(tempAgua * 100.0f) / 100.0f;
        validos++;
    }
    if (tempEstufa > -50.0f) {
        sensores["estufa"] = roundf(tempEstufa * 100.0f) / 100.0f;
        validos++;
    }
    if (tempExterna > -50.0f) {
        sensores["externa"] = roundf(tempExterna * 100.0f) / 100.0f;
        validos++;
    }

    sensoresAtivosContagem = validos;
    if (validos == 0) {
        Serial.println("[SENSORES] Nenhuma leitura válida para enviar à API.");
        return false;
    }

    String payload;
    serializeJson(doc, payload);
    return postJSON("/api/datalogger/dados", payload, 15000);
}

// ============================================
// FILA OFFLINE NO CARTÃO SD (STORE-AND-FORWARD)
// ============================================
void enfileirarPendenteSD(const String& timestampStr, float tempAgua, float tempEstufa, float tempExterna) {
    char linha[96];
    sprintf(linha, "%s;%.2f;%.2f;%.2f",
            timestampStr.c_str(), tempAgua, tempEstufa, tempExterna);
    if (escreverArquivo(ARQ_PENDENTES, String(linha))) {
        Serial.println("[FILA] Leitura salva em /pendentes.txt para reenvio posterior.");
    } else {
        Serial.println("[FILA] Erro ao gravar em /pendentes.txt.");
    }
}

void sincronizarPendentesSD() {
    if (WiFi.status() != WL_CONNECTED || !cadastrado) return;
    if (!SD.exists(ARQ_PENDENTES)) return;

    File origem = SD.open(ARQ_PENDENTES, FILE_READ);
    if (!origem) return;

    if (SD.exists(ARQ_PEND_TMP)) {
        SD.remove(ARQ_PEND_TMP);
    }
    File destino = SD.open(ARQ_PEND_TMP, FILE_WRITE);
    if (!destino) {
        origem.close();
        return;
    }

    int enviados = 0;
    int restantes = 0;
    bool falhaConexao = false;

    while (origem.available()) {
        String linha = origem.readStringUntil('\n');
        linha.trim();
        if (linha.length() == 0) continue;

        // Se já atingiu o limite do ciclo ou houve erro de conexão, preserva o restante na fila
        if (falhaConexao || enviados >= MAX_PENDENTES_POR_CICLO) {
            destino.println(linha);
            restantes++;
            continue;
        }

        // Parse: YYYY-MM-DD HH:MM:SS;agua;estufa;externa
        int p1 = linha.indexOf(';');
        int p2 = (p1 > 0) ? linha.indexOf(';', p1 + 1) : -1;
        int p3 = (p2 > 0) ? linha.indexOf(';', p2 + 1) : -1;
        if (p1 < 0 || p2 < 0 || p3 < 0) {
            continue; // Linha corrompida, descarta
        }

        String ts = linha.substring(0, p1);
        float a   = linha.substring(p1 + 1, p2).toFloat();
        float e   = linha.substring(p2 + 1, p3).toFloat();
        float x   = linha.substring(p3 + 1).toFloat();

        if (enviarDadosSensores(a, e, x, ts)) {
            enviados++;
        } else {
            // Mantém a linha que falhou para tentar novamente depois
            destino.println(linha);
            restantes++;
            falhaConexao = true;
        }
    }

    origem.close();
    destino.close();

    SD.remove(ARQ_PENDENTES);
    if (restantes > 0) {
        SD.rename(ARQ_PEND_TMP, ARQ_PENDENTES);
        Serial.printf("[SYNC] Reenviados: %d | Ainda pendentes na fila: %d\n", enviados, restantes);
    } else {
        SD.remove(ARQ_PEND_TMP);
        if (enviados > 0) {
            Serial.printf("[SYNC] Todos os %d registros pendentes foram sincronizados!\n", enviados);
        }
    }
}

void registrarLeituras();

bool verificarComandosPendentes() {
    if (WiFi.status() != WL_CONNECTED) return false;

    bool recebeuConfigurar = false;
    HTTPClient http;
    if (!iniciarRequisicao(http, "/api/equipamento/comandos?mac_address=" + macAddress, 10000)) {
        return false;
    }

    int code = http.GET();
    if (code == 200) {
        String resposta = http.getString();
        JsonDocument doc;
        if (!deserializeJson(doc, resposta) && doc["comandos"].is<JsonArray>()) {
            JsonArray comandos = doc["comandos"].as<JsonArray>();
            for (JsonObject item : comandos) {
                String cmd = item["comando"] | "";
                cmd.trim();
                cmd.toLowerCase();
                if (cmd.length() == 0) continue;

                Serial.printf("[CMD] Comando recebido: %s\n", cmd.c_str());
                if (cmd == "configurar") {
                    recebeuConfigurar = true;
                    obterConfiguracoesServidor();
                } else if (cmd == "ler" || cmd == "leitura") {
                    registrarLeituras();
                    ultimaColeta = rtc.now();
                } else if (cmd == "reset") {
                    Serial.println("[CMD] Reiniciando ESP32...");
                    delay(500);
                    ESP.restart();
                }
            }
        }
    }
    http.end();
    return recebeuConfigurar;
}

// ============================================
// COLETA LOCAL (SD) + ENVIO PARA API
// ============================================
void registrarLeituras() {
    String dataHora = obterDataHora();

    float tempAgua    = lerSensorTemperatura(sensor1);
    float tempEstufa  = lerSensorTemperatura(sensor2);
    float tempExterna = lerSensorTemperatura(sensor3);

    // DS18B20 retorna -127 em erro de leitura (mantém -999 no SD para diagnóstico)
    float sdAgua    = (tempAgua    < -50.0f) ? -999.0f : tempAgua;
    float sdEstufa  = (tempEstufa  < -50.0f) ? -999.0f : tempEstufa;
    float sdExterna = (tempExterna < -50.0f) ? -999.0f : tempExterna;

    char registroBuffer[96];
    sprintf(registroBuffer, "%s\t%.2f\t%.2f\t%.2f",
            dataHora.c_str(), sdAgua, sdEstufa, sdExterna);
    String registro = String(registroBuffer);

    if (escreverArquivo(nomeArquivo, registro)) {
        Serial.println("[SD] Registro gravado: " + registro);
        digitalWrite(LED_PIN, HIGH);
        delay(100);
        digitalWrite(LED_PIN, LOW);
    } else {
        Serial.println("[SD] Falha ao gravar no SD.");
    }

    // Envia apenas sensores válidos para o servidor; se offline ou falhar, enfileira no SD
    String tsAtual = obterTimestampServidor();
    bool temSensorValido = (tempAgua > -50.0f || tempEstufa > -50.0f || tempExterna > -50.0f);
    if (temSensorValido) {
        bool enviado = false;
        if (WiFi.status() == WL_CONNECTED && cadastrado) {
            enviado = enviarDadosSensores(tempAgua, tempEstufa, tempExterna, tsAtual);
        }
        if (!enviado) {
            enfileirarPendenteSD(tsAtual, sdAgua, sdEstufa, sdExterna);
        }
    }
}

// ============================================
// SETUP
// ============================================
void setup() {
    Serial.begin(115200);
    delay(1500);
    Serial.println("\n=== EngLife Datalogger ESP32 ===");

    pinMode(LED_ERRO_SD_PIN, OUTPUT);
    digitalWrite(LED_ERRO_SD_PIN, LOW);

    // 1. RTC
    if (!rtc.begin()) {
        Serial.println("[RTC] RTC não inicializado.");
        while (1);
    }
    if (!rtc.isrunning()) {
        Serial.println("[RTC] RTC parado — ajustando com data de compilação.");
        rtc.adjust(DateTime(F(__DATE__), F(__TIME__)));
    }

    // 2. Cartão SD
    if (!inicializarSD(5)) {
        Serial.println("[SD] SD falhou. Reinicie.");
        while (1);
    }

    carregarConfiguracoesSD();
    inicializarSensores();

    // 3. Arquivo de dados no SD
    if (!SD.exists(nomeArquivo)) {
        if (criarArquivo(nomeArquivo)) {
            const String cabecalho = "Data\tHora\tTemp_Água\tTemp_Estufa\tTemp_Externa";
            escreverArquivo(nomeArquivo, cabecalho);
        } else {
            Serial.println("[SD] Falha ao criar arquivo.");
            while (1);
        }
    }

    // 4. Wi-Fi + NTP + Sincronização bidirecional (SD <-> Banco)
    iniciarWiFiNoBoot();
    if (WiFi.status() == WL_CONNECTED) {
        atualizarRTCviaNTP();
        cadastrado = autocadastrar();
        // Se houve alteração pendente no painel web, o banco atualiza o SD;
        // caso contrário, o dispositivo atualiza o banco com as configs do /conf.txt
        bool mudouNoPainel = verificarComandosPendentes();
        if (!mudouNoPainel) {
            enviarStatusDatalogger(true);
            obterConfiguracoesServidor();
        } else {
            enviarStatusDatalogger(false);
        }
        enviarHeartbeat();
        sincronizarPendentesSD();
    }

    // 5. Descarta a primeira leitura do DS18B20 (power-on 85°C)
    Serial.println("[SENSORES] Descartando primeira leitura...");
    lerSensorTemperatura(sensor1);
    lerSensorTemperatura(sensor2);
    lerSensorTemperatura(sensor3);
    delay(1000);

    // 6. Primeira coleta válida
    registrarLeituras();

    // 7. Inicializa temporizadores da rotina principal
    ultimaColeta    = rtc.now();
    unsigned long agoraMs = millis();
    ultimoHeartbeatMs     = agoraMs;
    ultimoComandosMs      = agoraMs;
    ultimoStatusMs        = agoraMs;
    ultimoConfigMs        = agoraMs;
    ultimoSyncPendentesMs = agoraMs;

    Serial.printf("[CFG] Servidor: %s | MAC: %s | Intervalo: %lus\n",
                  serverUrl.c_str(), macAddress.c_str(), intervaloLeituraSegundos);
    Serial.println("Setup concluído.");
}

// ============================================
// LOOP — ROTINA PRINCIPAL (ESPELHO DO SIMULADOR)
// ============================================
void loop() {
    unsigned long agoraMs = millis();

    // 1. PRIORIDADE MÁXIMA: Coleta local (DS18B20 -> SD -> API se online)
    //    Respeita intervaloLeituraSegundos sincronizado do servidor (ou conf.txt)
    if (passouTempo(ultimaColeta, intervaloLeituraSegundos)) {
        Serial.println("\n[COLETA] Iniciando leitura dos sensores...");
        registrarLeituras();
        ultimaColeta = rtc.now();
    }

    // 2. Gerencia Wi-Fi sem travar a coleta no SD
    gerenciarWiFiNaoBloqueante();
    if (WiFi.status() != WL_CONNECTED) {
        delay(200);
        return;
    }

    // 3. Garante autocadastro caso tenha falhado no boot (tenta a cada 15s)
    if (!cadastrado && (agoraMs - ultimaTentativaCadastroMs >= INTERVALO_AUTOCADASTRO_MS)) {
        ultimaTentativaCadastroMs = agoraMs;
        cadastrado = autocadastrar();
        if (cadastrado) {
            obterConfiguracoesServidor();
        }
    }

    // 4. Polling de comandos remotos a cada 5s ('configurar', 'ler', 'reset')
    if (agoraMs - ultimoComandosMs >= INTERVALO_COMANDOS_MS) {
        ultimoComandosMs = agoraMs;
        verificarComandosPendentes();
    }

    // 5. Heartbeat a cada 30s (mantém Online mesmo se intervaloLeituraSegundos > 120s)
    if (agoraMs - ultimoHeartbeatMs >= INTERVALO_HEARTBEAT_MS) {
        ultimoHeartbeatMs = agoraMs;
        enviarHeartbeat();
    }

    // 6. Status e firmware do datalogger a cada 60s
    if (agoraMs - ultimoStatusMs >= INTERVALO_STATUS_MS) {
        ultimoStatusMs = agoraMs;
        enviarStatusDatalogger();
    }

    // 7. Sincronização periódica de configurações a cada 60s
    if (agoraMs - ultimoConfigMs >= INTERVALO_CONFIG_MS) {
        ultimoConfigMs = agoraMs;
        obterConfiguracoesServidor();
    }

    // 8. Reenvio automático da fila offline (/pendentes.txt) a cada 10s
    if (agoraMs - ultimoSyncPendentesMs >= INTERVALO_SYNC_PENDENTES_MS) {
        ultimoSyncPendentesMs = agoraMs;
        sincronizarPendentesSD();
    }

    delay(100);
}
