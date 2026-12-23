# EngLife — Aplicação Flask (Cópia Organizada)

Cópia limpa contendo apenas os arquivos ativos da aplicação web Flask, criação do banco de dados, simulador e firmwares ESP32.

## Estrutura de Pastas

- `app.py` — Aplicação principal Flask e rotas da API (web + ESP32)
- `config.py` — Configurações da aplicação e conexão PostgreSQL
- `database.py` — Gerenciamento de conexões PostgreSQL (`psycopg` v3)
- `criar_admin.py` — Script utilitário para criar o usuário administrador inicial
- `requirements.txt` — Dependências Python
- `.env` — Variáveis de ambiente locais
- `templates/` — Todos os 17 templates HTML ativos
- `static/img/` — Logo (`englife.png`) e favicon (`englife.ico`)
- `static/js/auto_refresh.js` — Atualização automática de status em tempo real
- `banco_de_dados/Estrutura_banco_dados_alimentadores_28_05_2026.py` — Criação das 17 tabelas e índices no PostgreSQL
- `simuladores/Simula_datalogger.py` — Simulador completo de datalogger ESP32
- `firmware_esp32/esp32_alimentador/esp32_alimentador.ino` — Firmware ESP32 do alimentador (modo manual, automático e offline)
- `firmware_esp32/esp32_datalogger/Datalogger_API_18_12_2026.ino` — Firmware ESP32 do datalogger (DS18B20 + RTC + SD + fila offline + sincronização de `/conf.txt`)

## Como Executar

```bash
pip install -r requirements.txt
python app.py
```

Acesse `http://127.0.0.1:5000` (ou `http://<IP_DA_REDE>:5000` na rede local).
