# -*- coding: utf-8 -*-
"""
Simulador Completo de Datalogger ESP32 - EngLife
Emula todas as funcionalidades de datalogger suportadas por englife-auth-app/app.py:
  1. Autocadastro completo (/api/equipamento/autocadastro)
  2. Sincronização de configurações (/api/datalogger/config) - aplica intervalo_leitura dinamicamente
  3. Heartbeat periódico (/api/equipamento/heartbeat) a cada 30s (mantém status Online mesmo se intervalo > 2min)
  4. Atualização de status e firmware (/api/datalogger/status)
  5. Polling de comandos remotos (/api/equipamento/comandos) - reage a 'configurar', 'reset', 'ler'
  6. Envio de leituras em tempo real (/api/datalogger/dados)
  7. Envio de leituras em lote por endereço de sensor (/api/datalogger/leitura)
  8. Simulação de alertas de temperatura (fora dos limites)
  9. Geração de histórico retroativo (para testar gráficos e exportação CSV em Relatórios)
 10. Consulta de status no servidor (/api/equipamento/status/<mac_address>)
"""

import random
import time
from datetime import datetime, timedelta
import requests

# ============================================
# CONFIGURAÇÃO DO SIMULADOR
# ============================================
SERVER_URL = "http://127.0.0.1:5000"   # Troque para http://192.168.0.7:5000 ou URL do Render se quiser
MAC_ADDRESS = "AA:BB:CC:DD:EE:01"      # MAC do datalogger simulado
NOME_DATALOGGER = "Datalogger Demo 1"
MODELO_DATALOGGER = "ESP32 DevKit V1"
VERSAO_FIRMWARE = "2.1.0"
LOCALIZACAO_NOME = "Englife"
LOCALIZACAO_TIPO = "estufa"

SENSORES_PADRAO = [
    {
        "nome": "Sensor Temperatura Água",
        "tipo": "temperatura",
        "posicao": "agua",
        "unidade": "°C",
        "endereco": "DS18B20_agua"
    },
    {
        "nome": "Sensor Temperatura Estufa",
        "tipo": "temperatura",
        "posicao": "estufa",
        "unidade": "°C",
        "endereco": "DS18B20_estufa"
    },
    {
        "nome": "Sensor Temperatura Externa",
        "tipo": "temperatura",
        "posicao": "externa",
        "unidade": "°C",
        "endereco": "DS18B20_externa"
    }
]

INTERVALO_HEARTBEAT_S = 30   # Mantém online (timeout do backend = 120s)
INTERVALO_COMANDOS_S = 5     # Polling de comandos remotos ('configurar', 'reset', etc.)
INTERVALO_STATUS_S = 60      # Atualiza firmware e contagem de sensores ativos
INTERVALO_CONFIG_S = 60      # Sincroniza configurações periodicamente


class SimuladorDatalogger:
    def __init__(self, server_url=SERVER_URL, mac_address=MAC_ADDRESS):
        self.server_url = server_url.rstrip("/")
        self.mac_address = mac_address.strip().upper()
        self.online = False
        self.intervalo_leitura = 60
        self.sensores_ativos = list(SENSORES_PADRAO)
        self.ultimas_leituras = {
            "agua": 25.0,
            "estufa": 28.0,
            "externa": 22.0
        }
        self.tendencia = {
            "agua": 0.0,
            "estufa": 0.0,
            "externa": 0.0
        }

    # ------------------------------------------------------------------
    # GERAÇÃO DE TEMPERATURAS REALISTAS
    # ------------------------------------------------------------------
    def gerar_temperatura_realista(self, posicao, hora_do_dia):
        if posicao == "agua":
            base, amplitude, ruido = 25.0, 2.0, random.uniform(-0.3, 0.3)
            min_v, max_v = 20.0, 30.0
        elif posicao == "estufa":
            base, amplitude, ruido = 27.5, 5.5, random.uniform(-0.5, 0.5)
            min_v, max_v = 22.0, 36.0
        else:  # externa ou outros sensores
            base, amplitude, ruido = 22.0, 9.0, random.uniform(-0.8, 0.8)
            min_v, max_v = 12.0, 42.0

        fator_diario = max(0.0, min(1.0, 1.0 - abs(hora_do_dia - 14.0) / 14.0))
        self.tendencia[posicao] = max(
            -1.5, min(1.5, self.tendencia.get(posicao, 0.0) + random.uniform(-0.05, 0.05))
        )

        temperatura = base + (fator_diario * amplitude) + ruido + self.tendencia[posicao]
        return round(max(min_v, min(max_v, temperatura)), 1)

    def gerar_leituras_atuais(self, instante=None, forcar_alerta=None):
        """
        Gera dicionário {posicao: valor} para todos os sensores ativos.
        forcar_alerta: None | 'alta' | 'baixa'
        """
        dt = instante or datetime.now()
        hora_decimal = dt.hour + (dt.minute / 60.0)
        leituras = {}

        posicoes = [s.get("posicao") for s in self.sensores_ativos if s.get("posicao")]
        if not posicoes:
            posicoes = ["agua", "estufa", "externa"]

        for pos in posicoes:
            if forcar_alerta == "alta":
                valor = {"agua": 34.5, "estufa": 41.2, "externa": 44.8}.get(pos, 42.0)
            elif forcar_alerta == "baixa":
                valor = {"agua": 15.2, "estufa": 18.5, "externa": 9.8}.get(pos, 10.0)
            else:
                valor = self.gerar_temperatura_realista(pos, hora_decimal)

            leituras[pos] = valor
            self.ultimas_leituras[pos] = valor

        return leituras

    # ------------------------------------------------------------------
    # ROTAS DA API DO DATALOGGER
    # ------------------------------------------------------------------
    def testar_ping(self):
        try:
            resp = requests.get(f"{self.server_url}/api/ping", timeout=5)
            return resp.status_code == 200
        except Exception:
            return False

    def autocadastrar(self):
        """POST /api/equipamento/autocadastro"""
        print("\n" + "=" * 60)
        print("📡 REALIZANDO AUTOCADASTRO DO DATALOGGER")
        print("=" * 60)
        print(f"Servidor:    {self.server_url}")
        print(f"MAC Address: {self.mac_address}")
        print(f"Nome:        {NOME_DATALOGGER}")

        payload = {
            "identificacao": {
                "mac": self.mac_address,
                "nome": NOME_DATALOGGER,
                "tipo": "datalogger",
                "modelo": MODELO_DATALOGGER,
                "versao_firmware": VERSAO_FIRMWARE,
                "localizacao": {
                    "nome": LOCALIZACAO_NOME,
                    "tipo": LOCALIZACAO_TIPO
                },
                "sensores": SENSORES_PADRAO
            }
        }

        try:
            resp = requests.post(
                f"{self.server_url}/api/equipamento/autocadastro",
                json=payload,
                timeout=10
            )
            if resp.status_code in (200, 201):
                data = resp.json()
                print(f"✅ Autocadastro OK: {data.get('mensagem', 'Sucesso')}")
                if "equipamento" in data:
                    print(f"   ID do equipamento: {data['equipamento'].get('id')}")
                self.online = True
                return True
            print(f"❌ Erro no autocadastro ({resp.status_code}): {resp.text}")
            return False
        except requests.exceptions.ConnectionError:
            print(f"❌ Servidor inacessível em {self.server_url}")
            return False
        except Exception as e:
            print(f"❌ Erro no autocadastro: {e}")
            return False

    def obter_configuracoes(self):
        """GET /api/datalogger/config?mac_address=<MAC>"""
        try:
            resp = requests.get(
                f"{self.server_url}/api/datalogger/config",
                params={"mac_address": self.mac_address},
                timeout=5
            )
            if resp.status_code == 200:
                data = resp.json()
                cfg = data.get("config", {})
                novo_intervalo = int(cfg.get("intervalo_leitura") or self.intervalo_leitura)
                if novo_intervalo != self.intervalo_leitura:
                    print(f"🔄 Intervalo de leitura atualizado pelo servidor: {self.intervalo_leitura}s -> {novo_intervalo}s")
                self.intervalo_leitura = max(5, novo_intervalo)

                sensores = cfg.get("sensores")
                if isinstance(sensores, list) and sensores:
                    self.sensores_ativos = sensores

                print(
                    f"📋 Config sincronizada | intervalo={self.intervalo_leitura}s | "
                    f"sensores ativos={len(self.sensores_ativos)}"
                )
                return data
            print(f"⚠️ Erro ao obter configurações ({resp.status_code}): {resp.text}")
            return None
        except Exception as e:
            print(f"⚠️ Erro ao obter configurações: {e}")
            return None

    def enviar_heartbeat(self):
        """POST /api/equipamento/heartbeat"""
        try:
            resp = requests.post(
                f"{self.server_url}/api/equipamento/heartbeat",
                json={"mac": self.mac_address, "timestamp": datetime.now().isoformat()},
                timeout=5
            )
            if resp.status_code == 200:
                print(f"💓 [{datetime.now().strftime('%H:%M:%S')}] Heartbeat OK")
                return True
            print(f"⚠️ Heartbeat falhou ({resp.status_code})")
            return False
        except Exception as e:
            print(f"⚠️ Erro no heartbeat: {e}")
            return False

    def enviar_status_datalogger(self):
        """POST /api/datalogger/status (firmware e contagem de sensores ativos)"""
        try:
            resp = requests.post(
                f"{self.server_url}/api/datalogger/status",
                json={
                    "mac_address": self.mac_address,
                    "status": "online",
                    "versao_firmware": VERSAO_FIRMWARE,
                    "sensores_ativos": len(self.sensores_ativos)
                },
                timeout=5
            )
            if resp.status_code == 200:
                print(
                    f"📡 [{datetime.now().strftime('%H:%M:%S')}] Status datalogger OK "
                    f"(fw={VERSAO_FIRMWARE}, sensores={len(self.sensores_ativos)})"
                )
                return True
            print(f"⚠️ Status datalogger falhou ({resp.status_code}): {resp.text}")
            return False
        except Exception as e:
            print(f"⚠️ Erro ao enviar status datalogger: {e}")
            return False

    def consultar_status_servidor(self):
        """GET /api/equipamento/status/<mac_address>"""
        try:
            resp = requests.get(
                f"{self.server_url}/api/equipamento/status/{self.mac_address}",
                timeout=5
            )
            if resp.status_code == 200:
                eq = resp.json().get("equipamento", {})
                estado = "ONLINE" if eq.get("online") else "OFFLINE"
                print(
                    f"🔎 Status no servidor: {eq.get('nome')} | {estado} | "
                    f"Última com.: {eq.get('ultima_comunicacao')} "
                    f"({eq.get('segundos_offline', 0)}s atrás)"
                )
                return eq
            print(f"⚠️ Erro ao consultar status ({resp.status_code}): {resp.text}")
            return None
        except Exception as e:
            print(f"⚠️ Erro ao consultar status: {e}")
            return None

    def verificar_comandos_pendentes(self):
        """GET /api/equipamento/comandos?mac_address=<MAC>"""
        try:
            resp = requests.get(
                f"{self.server_url}/api/equipamento/comandos",
                params={"mac_address": self.mac_address},
                timeout=5
            )
            if resp.status_code != 200:
                return []

            comandos = resp.json().get("comandos", [])
            for item in comandos:
                cmd = (item.get("comando") or "").strip().lower()
                params = item.get("parametros") or {}
                print(f"📥 Comando recebido do servidor: '{cmd}' | params={params}")

                if cmd == "configurar":
                    print("⚙️ Recarregando configurações do datalogger...")
                    self.obter_configuracoes()
                elif cmd in ("ler", "leitura"):
                    print("📸 Executando leitura imediata sob demanda...")
                    self.enviar_dados_sensores()
                elif cmd == "reset":
                    print("🔄 Simulando reinício do ESP32...")
                    self.autocadastrar()
                    self.obter_configuracoes()
                else:
                    print(f"ℹ️ Comando '{cmd}' recebido (sem ação específica no datalogger).")
            return comandos
        except Exception as e:
            print(f"⚠️ Erro ao consultar comandos: {e}")
            return []

    def enviar_dados_sensores(self, instante=None, forcar_alerta=None):
        """POST /api/datalogger/dados (envio padrão em tempo real)"""
        dt = instante or datetime.now()
        leituras = self.gerar_leituras_atuais(instante=dt, forcar_alerta=forcar_alerta)

        payload = {
            "mac": self.mac_address,
            "timestamp": dt.strftime("%Y-%m-%d %H:%M:%S"),
            "sensores": leituras
        }

        tag_alerta = f" [ALERTA {forcar_alerta.upper()}]" if forcar_alerta else ""
        resumo = " | ".join(f"{k}: {v}°C" for k, v in leituras.items())
        print(f"📤 [{dt.strftime('%H:%M:%S')}]{tag_alerta} {resumo}")

        try:
            resp = requests.post(
                f"{self.server_url}/api/datalogger/dados",
                json=payload,
                timeout=10
            )
            if resp.status_code == 200:
                data = resp.json()
                print(f"   ✅ Gravado ({data.get('leituras_processadas', len(leituras))} leituras)")
                return True
            print(f"   ❌ Erro ({resp.status_code}): {resp.text}")
            return False
        except Exception as e:
            print(f"   ❌ Erro ao enviar dados: {e}")
            return False

    def enviar_lote_leituras(self, lista_leituras):
        """
        POST /api/datalogger/leitura (envio em lote por endereco_sensor)
        lista_leituras: [{"endereco_sensor": "...", "valor": 25.4, "timestamp": "..."}]
        """
        payload = {
            "mac_address": self.mac_address,
            "leituras": lista_leituras
        }
        try:
            resp = requests.post(
                f"{self.server_url}/api/datalogger/leitura",
                json=payload,
                timeout=15
            )
            if resp.status_code == 200:
                data = resp.json()
                print(f"✅ Lote enviado: {data.get('leituras_processadas', len(lista_leituras))} leituras")
                return True
            print(f"❌ Erro no envio em lote ({resp.status_code}): {resp.text}")
            return False
        except Exception as e:
            print(f"❌ Erro no envio em lote: {e}")
            return False

    def popular_historico_retroativo(self, horas=24, passo_minutos=30):
        """
        Popula leituras históricas nas últimas N horas via /api/datalogger/leitura
        para testar gráficos, estatísticas e exportação CSV em /relatorios.
        """
        print(f"\n📊 Gerando histórico retroativo das últimas {horas}h (a cada {passo_minutos} min)...")
        if not self.autocadastrar():
            return
        self.obter_configuracoes()

        agora = datetime.now()
        instante = agora - timedelta(hours=horas)
        lote = []

        # Mapeia posição -> endereço cadastrado no banco
        mapa_enderecos = {
            s["posicao"]: s["endereco"]
            for s in self.sensores_ativos
            if s.get("posicao") and s.get("endereco")
        }
        if not mapa_enderecos:
            mapa_enderecos = {s["posicao"]: s["endereco"] for s in SENSORES_PADRAO}

        while instante <= agora:
            leituras = self.gerar_leituras_atuais(instante=instante)
            ts_str = instante.isoformat()
            for pos, val in leituras.items():
                endereco = mapa_enderecos.get(pos)
                if endereco:
                    lote.append({
                        "endereco_sensor": endereco,
                        "valor": val,
                        "timestamp": ts_str
                    })
            instante += timedelta(minutes=passo_minutos)

        # Envia em blocos de 90 leituras
        enviados = 0
        for i in range(0, len(lote), 90):
            bloco = lote[i:i + 90]
            if self.enviar_lote_leituras(bloco):
                enviados += len(bloco)

        print(f"🎉 Histórico concluído: {enviados}/{len(lote)} leituras gravadas!")

    # ------------------------------------------------------------------
    # LOOP CONTÍNUO COMPLETO (EMULA ESP32 REAL COM TIMERS INDEPENDENTES)
    # ------------------------------------------------------------------
    def executar_continuo(self, intervalo_override=None, duracao_horas=None):
        print("\n" + "=" * 60)
        print("🚀 SIMULADOR DATALOGGER ESP32 (MODO COMPLETO)")
        print("=" * 60)
        print(f"Servidor: {self.server_url}")
        print(f"MAC:      {self.mac_address}")
        print("Pressione CTRL+C para parar")
        print("=" * 60)

        if not self.autocadastrar():
            print("❌ Falha no autocadastro. Verifique se o app.py está rodando.")
            return

        self.obter_configuracoes()
        if intervalo_override:
            self.intervalo_leitura = max(5, int(intervalo_override))
            print(f"⚙️ Intervalo inicial definido manualmente: {self.intervalo_leitura}s (pode ser alterado pelo painel)")

        self.enviar_status_datalogger()
        self.enviar_heartbeat()
        self.enviar_dados_sensores()

        inicio = datetime.now()
        fim = inicio + timedelta(hours=duracao_horas) if duracao_horas else None

        ultimo_dados = time.monotonic()
        ultimo_hb = time.monotonic()
        ultimo_cmd = time.monotonic()
        ultimo_status = time.monotonic()
        ultimo_config = time.monotonic()
        total_envios = 1

        try:
            while True:
                if fim and datetime.now() >= fim:
                    break

                agora_m = time.monotonic()

                # 1. Polling de comandos remotos (a cada 5s)
                if agora_m - ultimo_cmd >= INTERVALO_COMANDOS_S:
                    ultimo_cmd = agora_m
                    self.verificar_comandos_pendentes()

                # 2. Heartbeat (a cada 30s — mantém Online mesmo se intervalo_leitura > 120s)
                if agora_m - ultimo_hb >= INTERVALO_HEARTBEAT_S:
                    ultimo_hb = agora_m
                    self.enviar_heartbeat()

                # 3. Status/firmware do datalogger (a cada 60s)
                if agora_m - ultimo_status >= INTERVALO_STATUS_S:
                    ultimo_status = agora_m
                    self.enviar_status_datalogger()

                # 4. Sincronização de configuração (a cada 60s)
                if agora_m - ultimo_config >= INTERVALO_CONFIG_S:
                    ultimo_config = agora_m
                    self.obter_configuracoes()

                # 5. Coleta e envio de sensores respeitando intervalo_leitura do servidor
                if agora_m - ultimo_dados >= self.intervalo_leitura:
                    ultimo_dados = agora_m
                    if self.enviar_dados_sensores():
                        total_envios += 1

                time.sleep(0.5)

        except KeyboardInterrupt:
            print("\n\n👋 Simulador encerrado pelo usuário.")

        print("\n" + "=" * 60)
        print("📊 RESUMO DA SIMULAÇÃO")
        print(f"Envios de sensores realizados: {total_envios}")
        print(f"Duração: {datetime.now() - inicio}")
        print("=" * 60)


def main():
    print("=" * 60)
    print("🤖 SIMULADOR COMPLETO DE DATALOGGER ESP32 - ENGLIFE")
    print("=" * 60)
    print(f"Servidor: {SERVER_URL} | MAC: {MAC_ADDRESS}")
    print("")
    print("Opções:")
    print("1. Modo completo contínuo (autocadastro + config dinâmica + heartbeat + comandos + dados)")
    print("2. Enviar 1 leitura normal de teste")
    print("3. Simular ALERTA de temperatura ALTA (acima dos limites)")
    print("4. Simular ALERTA de temperatura BAIXA (abaixo dos limites)")
    print("5. Popular histórico retroativo (para testar gráficos/CSV em Relatórios)")
    print("6. Testar autocadastro + sincronizar config + consultar status no servidor")
    print("=" * 60)

    opcao = input("\nEscolha uma opção (1-6): ").strip()
    sim = SimuladorDatalogger()

    if opcao == "1":
        intervalo_txt = input("Intervalo inicial em segundos (Enter = usar o configurado no servidor): ").strip()
        intervalo = int(intervalo_txt) if intervalo_txt.isdigit() else None
        horas_txt = input("Duração em horas (Enter = rodar sem limite até CTRL+C): ").strip()
        horas = float(horas_txt) if horas_txt.replace(".", "", 1).isdigit() else None
        sim.executar_continuo(intervalo_override=intervalo, duracao_horas=horas)

    elif opcao == "2":
        if sim.autocadastrar():
            sim.obter_configuracoes()
            sim.enviar_status_datalogger()
            sim.enviar_dados_sensores()

    elif opcao == "3":
        if sim.autocadastrar():
            sim.obter_configuracoes()
            sim.enviar_dados_sensores(forcar_alerta="alta")

    elif opcao == "4":
        if sim.autocadastrar():
            sim.obter_configuracoes()
            sim.enviar_dados_sensores(forcar_alerta="baixa")

    elif opcao == "5":
        horas_txt = input("Quantas horas para trás gerar (padrão=24): ").strip()
        horas = int(horas_txt) if horas_txt.isdigit() else 24
        passo_txt = input("Intervalo entre pontos em minutos (padrão=30): ").strip()
        passo = int(passo_txt) if passo_txt.isdigit() else 30
        sim.popular_historico_retroativo(horas=horas, passo_minutos=passo)

    elif opcao == "6":
        if sim.autocadastrar():
            sim.obter_configuracoes()
            sim.enviar_status_datalogger()
            sim.enviar_heartbeat()
            sim.consultar_status_servidor()

    else:
        print("Opção inválida!")


if __name__ == "__main__":
    main()
