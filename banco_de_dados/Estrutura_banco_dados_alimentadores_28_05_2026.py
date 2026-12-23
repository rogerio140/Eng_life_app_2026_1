# -*- coding: utf-8 -*-
"""
Created on Thu Apr 16 11:16:51 2026
@author: roger

Script para criação do banco de dados EngLife
"""

import psycopg2
from psycopg2 import sql
import hashlib
import secrets
from datetime import datetime
'''
DB_CONFIG = {
    "host": "100.111.89.45",
    "port": "5432",
    "database": "englife_db",
    "user": "englife_user",
    "password": "449140",
    "sslmode": "disable"
}
'''
DB_CONFIG = {
    "host": "dpg-da2dthrm8hqs73emp9og-a.virginia-postgres.render.com",
    "port": "5432",
    "database": "englife_db",
    "user": "englife",
    "password": "WSXCkriE7Mpr5EEafkR5PWtgVk4pxp9M",
    "sslmode": "require"
}

# Função de hash para senhas
def hash_password(senha, salt=None):
    """Gera hash da senha usando salt"""
    if salt is None:
        salt = secrets.token_hex(16)
    
    senha_salt = senha + salt
    senha_hash = hashlib.sha256(senha_salt.encode()).hexdigest()
    return senha_hash, salt

def create_tables():
    """Cria todas as tabelas do sistema"""
    
    conn = None
    try:
        print(f"Conectando ao banco de dados {DB_CONFIG['database']}...")
        conn = psycopg2.connect(**DB_CONFIG)
        conn.autocommit = False
        cur = conn.cursor()
        
        print("✅ Conexão estabelecida com sucesso!")
        
        # ===================================================
        # 1. TABELA DE USUÁRIOS
        # ===================================================
        print("\n1. Criando tabela 'usuarios'...")
        cur.execute("""
            CREATE TABLE IF NOT EXISTS usuarios (
                id SERIAL PRIMARY KEY,
                nome VARCHAR(100) NOT NULL,
                email VARCHAR(100) UNIQUE NOT NULL,
                senha_hash VARCHAR(255) NOT NULL,
                salt VARCHAR(64) NOT NULL,
                tipo VARCHAR(20) NOT NULL DEFAULT 'usuario' CHECK (tipo IN ('admin', 'usuario')),
                ativo BOOLEAN NOT NULL DEFAULT TRUE,
                created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                updated_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP
            );
        """)
        print("✅ Tabela 'usuarios' criada com sucesso!")
        
        # ===================================================
        # 2. TABELA DE LOCALIZAÇÕES
        # ===================================================
        print("\n2. Criando tabela 'localizacoes'...")
        cur.execute("""
            CREATE TABLE IF NOT EXISTS localizacoes (
                id SERIAL PRIMARY KEY,
                nome VARCHAR(100) NOT NULL UNIQUE,
                descricao TEXT,
                tipo VARCHAR(50) NOT NULL DEFAULT 'estufa' CHECK (tipo IN ('estufa', 'salao', 'laboratorio', 'outro')),
                created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                updated_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP
            );
        """)
        print("✅ Tabela 'localizacoes' criada com sucesso!")
        
        # ===================================================
        # 3. TABELA DE ASSOCIAÇÃO USUÁRIO-LOCALIZAÇÃO
        # ===================================================
        print("\n3. Criando tabela 'usuario_localizacao'...")
        cur.execute("""
            CREATE TABLE IF NOT EXISTS usuario_localizacao (
                id SERIAL PRIMARY KEY,
                usuario_id INTEGER NOT NULL REFERENCES usuarios(id) ON DELETE CASCADE,
                localizacao_id INTEGER NOT NULL REFERENCES localizacoes(id) ON DELETE CASCADE,
                created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                UNIQUE(usuario_id, localizacao_id)
            );
        """)
        print("✅ Tabela 'usuario_localizacao' criada com sucesso!")
        
        # ===================================================
        # 4. TABELA DE DISPOSITIVOS
        # ===================================================
        print("\n4. Criando tabela 'dispositivos'...")
        cur.execute("""
            CREATE TABLE IF NOT EXISTS dispositivos (
                id SERIAL PRIMARY KEY,
                localizacao_id INTEGER REFERENCES localizacoes(id) ON DELETE SET NULL,
                nome VARCHAR(100) NOT NULL,
                descricao TEXT,
                mac_address VARCHAR(17) UNIQUE NOT NULL,
                ip_address VARCHAR(45),
                tipo VARCHAR(20) NOT NULL CHECK (tipo IN ('alimentador', 'datalogger', 'outro')),
                modelo VARCHAR(50),
                versao_firmware VARCHAR(20),
                online BOOLEAN DEFAULT FALSE,
                ultima_comunicacao TIMESTAMP,
                created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                updated_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP
            );
        """)
        print("✅ Tabela 'dispositivos' criada com sucesso!")
        
        # ===================================================
        # 5. TABELA DE ALIMENTADORES
        # ===================================================
        print("\n5. Criando tabela 'alimentadores'...")
        cur.execute("""
            CREATE TABLE IF NOT EXISTS alimentadores (
                id SERIAL PRIMARY KEY,
                dispositivo_id INTEGER UNIQUE NOT NULL REFERENCES dispositivos(id) ON DELETE CASCADE,
                capacidade_racao DECIMAL(10,2) DEFAULT 0.00,
                vazao_media DECIMAL(10,2) DEFAULT 0.00,
                nivel_racao_atual DECIMAL(10,2) DEFAULT 0.00,
                motor_ligado BOOLEAN DEFAULT FALSE,
                created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                updated_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP
            );
        """)
        print("✅ Tabela 'alimentadores' criada com sucesso!")
        
        # ===================================================
        # 6. TABELA DE DATALOGGERS
        # ===================================================
        print("\n6. Criando tabela 'dataloggers'...")
        cur.execute("""
            CREATE TABLE IF NOT EXISTS dataloggers (
                id SERIAL PRIMARY KEY,
                dispositivo_id INTEGER UNIQUE NOT NULL REFERENCES dispositivos(id) ON DELETE CASCADE,
                quantidade_sensores INTEGER DEFAULT 0,
                intervalo_leitura INTEGER DEFAULT 60,
                created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                updated_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP
            );
        """)
        print("✅ Tabela 'dataloggers' criada com sucesso!")
        
        # ===================================================
        # 7. TABELA DE SENSORES
        # ===================================================
        print("\n7. Criando tabela 'sensores'...")
        cur.execute("""
            CREATE TABLE IF NOT EXISTS sensores (
                id SERIAL PRIMARY KEY,
                datalogger_id INTEGER NOT NULL REFERENCES dataloggers(id) ON DELETE CASCADE,
                nome VARCHAR(100) NOT NULL,
                tipo VARCHAR(50) NOT NULL CHECK (tipo IN ('temperatura', 'umidade', 'luminosidade', 'pressao', 'outro')),
                unidade VARCHAR(20),
                posicao VARCHAR(50) CHECK (posicao IN ('agua', 'estufa', 'externa', 'solo', 'ar')),
                endereco VARCHAR(100) UNIQUE,
                ativo BOOLEAN DEFAULT TRUE,
                created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                updated_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                UNIQUE(datalogger_id, posicao)
            );
        """)
        print("✅ Tabela 'sensores' criada com sucesso!")
        
        # ===================================================
        # 8. TABELA DE LEITURAS DE SENSORES
        # ===================================================
        print("\n8. Criando tabela 'leituras_sensores'...")
        cur.execute("""
            CREATE TABLE IF NOT EXISTS leituras_sensores (
                id SERIAL PRIMARY KEY,
                sensor_id INTEGER NOT NULL REFERENCES sensores(id) ON DELETE CASCADE,
                valor DECIMAL(10,4) NOT NULL,
                timestamp TIMESTAMP NOT NULL,
                created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP
            );
        """)
        print("✅ Tabela 'leituras_sensores' criada com sucesso!")
        
        # ===================================================
        # 9. TABELA DE HISTÓRICO DE ALIMENTAÇÃO
        # ===================================================
        print("\n9. Criando tabela 'historico_alimentacao'...")
        cur.execute("""
            CREATE TABLE IF NOT EXISTS historico_alimentacao (
                id SERIAL PRIMARY KEY,
                alimentador_id INTEGER NOT NULL REFERENCES alimentadores(id) ON DELETE CASCADE,
                quantidade_racao DECIMAL(10,2) NOT NULL,
                tempo_acionamento DECIMAL(10,2) NOT NULL,
                timestamp TIMESTAMP NOT NULL,
                modo VARCHAR(20) DEFAULT 'automatico' CHECK (modo IN ('automatico', 'manual', 'programado')),
                created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP
            );
        """)
        print("✅ Tabela 'historico_alimentacao' criada com sucesso!")
        
        # ===================================================
        # 10. TABELA DE CONFIGURAÇÃO DE ALIMENTADORES
        # ===================================================
        print("\n10. Criando tabela 'config_alimentadores'...")
        cur.execute("""
            CREATE TABLE IF NOT EXISTS config_alimentadores (
                id SERIAL PRIMARY KEY,
                alimentador_id INTEGER UNIQUE NOT NULL REFERENCES alimentadores(id) ON DELETE CASCADE,
                ativa BOOLEAN DEFAULT FALSE,
                horario_inicio TIME DEFAULT '08:00:00',
                horario_fim TIME DEFAULT '18:00:00',
                intervalo_alimentacao INTEGER DEFAULT 3600,
                quantidade_por_alimentacao DECIMAL(10,2) DEFAULT 15.00,
                dias_semana VARCHAR(50) DEFAULT '1,2,3,4,5,6,7',
                created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                updated_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP
            );
        """)
        print("✅ Tabela 'config_alimentadores' criada com sucesso!")
        
        # ===================================================
        # 11. TABELA DE CALIBRAÇÃO DE ALIMENTADORES
        # ===================================================
        print("\n11. Criando tabela 'calibracao_alimentadores'...")
        cur.execute("""
            CREATE TABLE IF NOT EXISTS calibracao_alimentadores (
                id SERIAL PRIMARY KEY,
                alimentador_id INTEGER UNIQUE NOT NULL REFERENCES alimentadores(id) ON DELETE CASCADE,
                constante_a DECIMAL(10,4) DEFAULT 0.1050,
                constante_b DECIMAL(10,4) DEFAULT 0.0000,
                tempo_acionamento INTEGER DEFAULT 1050,
                calibrado_em TIMESTAMP,
                created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                updated_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP
            );
        """)
        print("✅ Tabela 'calibracao_alimentadores' criada com sucesso!")
        
        # ===================================================
        # 12. TABELA DE LIMITES DE TEMPERATURA
        # ===================================================
        print("\n12. Criando tabela 'limites_temperatura'...")
        cur.execute("""
            CREATE TABLE IF NOT EXISTS limites_temperatura (
                id SERIAL PRIMARY KEY,
                localizacao_id INTEGER NOT NULL REFERENCES localizacoes(id) ON DELETE CASCADE,
                tipo_sensor VARCHAR(50) NOT NULL CHECK (tipo_sensor IN ('agua', 'estufa', 'externa', 'solo', 'ar')),
                maximo DECIMAL(5,2) NOT NULL,
                minimo DECIMAL(5,2) NOT NULL,
                created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                updated_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                UNIQUE(localizacao_id, tipo_sensor)
            );
        """)
        print("✅ Tabela 'limites_temperatura' criada com sucesso!")
        
        # ===================================================
        # 13. TABELA DE ALERTAS
        # ===================================================
        print("\n13. Criando tabela 'alertas'...")
        cur.execute("""
            CREATE TABLE IF NOT EXISTS alertas (
                id SERIAL PRIMARY KEY,
                dispositivo_id INTEGER REFERENCES dispositivos(id) ON DELETE CASCADE,
                localizacao_id INTEGER REFERENCES localizacoes(id) ON DELETE SET NULL,
                tipo VARCHAR(50) NOT NULL CHECK (tipo IN ('temperatura', 'comunicacao', 'racao', 'sensor', 'outro')),
                severidade VARCHAR(20) NOT NULL CHECK (severidade IN ('baixo', 'medio', 'alto', 'critico')),
                mensagem TEXT NOT NULL,
                resolvido BOOLEAN DEFAULT FALSE,
                timestamp TIMESTAMP NOT NULL,
                created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP
            );
        """)
        print("✅ Tabela 'alertas' criada com sucesso!")
        
        # ===================================================
        # 14. TABELA DE ASSOCIAÇÃO ALIMENTADOR-DATALOGGER
        # ===================================================
        print("\n14. Criando tabela 'alimentador_datalogger'...")
        cur.execute("""
            CREATE TABLE IF NOT EXISTS alimentador_datalogger (
                id SERIAL PRIMARY KEY,
                alimentador_id INTEGER UNIQUE NOT NULL REFERENCES alimentadores(id) ON DELETE CASCADE,
                datalogger_id INTEGER NOT NULL REFERENCES dataloggers(id) ON DELETE CASCADE,
                created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP
            );
        """)
        print("✅ Tabela 'alimentador_datalogger' criada com sucesso!")
        
        # ===================================================
        # 15. TABELA DE COMANDOS PENDENTES (PARA ESP32)
        # ===================================================
        print("\n15. Criando tabela 'comandos_pendentes'...")
        cur.execute("""
            CREATE TABLE IF NOT EXISTS comandos_pendentes (
                id SERIAL PRIMARY KEY,
                mac_address VARCHAR(17) NOT NULL,
                comando VARCHAR(50) NOT NULL,
                parametros JSONB DEFAULT '{}',
                executado BOOLEAN DEFAULT FALSE,
                criado_em TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                executado_em TIMESTAMP,
                criado_por INTEGER REFERENCES usuarios(id) ON DELETE SET NULL
            );
        """)
        print("✅ Tabela 'comandos_pendentes' criada com sucesso!")
        
        # ===================================================
        # 16. TABELA DE LOGS DO SISTEMA
        # ===================================================
        print("\n16. Criando tabela 'logs_sistema'...")
        cur.execute("""
            CREATE TABLE IF NOT EXISTS logs_sistema (
                id SERIAL PRIMARY KEY,
                usuario_id INTEGER REFERENCES usuarios(id) ON DELETE SET NULL,
                acao VARCHAR(100) NOT NULL,
                descricao TEXT,
                ip_address VARCHAR(45),
                user_agent TEXT,
                created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP
            );
        """)
        print("✅ Tabela 'logs_sistema' criada com sucesso!")
        
        # ===================================================
        # 17. TABELA DE HISTÓRICO DE STATUS
        # ===================================================
        print("\n17. Criando tabela 'historico_status'...")
        cur.execute("""
            CREATE TABLE IF NOT EXISTS historico_status (
                id SERIAL PRIMARY KEY,
                dispositivo_id INTEGER NOT NULL REFERENCES dispositivos(id) ON DELETE CASCADE,
                nivel_racao DECIMAL(10,2),
                motor_ligado BOOLEAN DEFAULT FALSE,
                timestamp TIMESTAMP DEFAULT CURRENT_TIMESTAMP
            );
        """)
        print("✅ Tabela 'historico_status' criada com sucesso!")
        
        # Commit antes de criar índices
        conn.commit()
        
        # ===================================================
        # 18. CRIAÇÃO DE ÍNDICES
        # ===================================================
        print("\n18. Criando índices para otimização...")
        
        # Índices para dispositivos
        indices = [
            "CREATE INDEX IF NOT EXISTS idx_dispositivos_mac ON dispositivos(mac_address);",
            "CREATE INDEX IF NOT EXISTS idx_dispositivos_tipo ON dispositivos(tipo);",
            "CREATE INDEX IF NOT EXISTS idx_dispositivos_online ON dispositivos(online);",
            "CREATE INDEX IF NOT EXISTS idx_dispositivos_localizacao ON dispositivos(localizacao_id);",
            "CREATE INDEX IF NOT EXISTS idx_dispositivos_ultima_comunicacao ON dispositivos(ultima_comunicacao);",
            
            # Índices para leituras_sensores
            "CREATE INDEX IF NOT EXISTS idx_leituras_timestamp ON leituras_sensores(timestamp);",
            "CREATE INDEX IF NOT EXISTS idx_leituras_sensor_timestamp ON leituras_sensores(sensor_id, timestamp);",
            
            # Índices para histórico_alimentacao
            "CREATE INDEX IF NOT EXISTS idx_historico_timestamp ON historico_alimentacao(timestamp);",
            "CREATE INDEX IF NOT EXISTS idx_historico_alimentador ON historico_alimentacao(alimentador_id, timestamp);",
            "CREATE INDEX IF NOT EXISTS idx_historico_modo ON historico_alimentacao(modo);",
            
            # Índices para alertas
            "CREATE INDEX IF NOT EXISTS idx_alertas_timestamp ON alertas(timestamp);",
            "CREATE INDEX IF NOT EXISTS idx_alertas_dispositivo ON alertas(dispositivo_id, resolvido);",
            "CREATE INDEX IF NOT EXISTS idx_alertas_localizacao_tipo ON alertas(localizacao_id, tipo);",
            
            # Índices para logs_sistema
            "CREATE INDEX IF NOT EXISTS idx_logs_created_at ON logs_sistema(created_at);",
            "CREATE INDEX IF NOT EXISTS idx_logs_usuario_acao ON logs_sistema(usuario_id, acao);",
            
            # Índices para comandos_pendentes
            "CREATE INDEX IF NOT EXISTS idx_comandos_mac ON comandos_pendentes(mac_address, executado);",
            "CREATE INDEX IF NOT EXISTS idx_comandos_executado ON comandos_pendentes(executado);",
            
            # Índices para historico_status
            "CREATE INDEX IF NOT EXISTS idx_historico_status_dispositivo ON historico_status(dispositivo_id, timestamp);"
        ]
        
        for idx in indices:
            try:
                cur.execute(idx)
            except Exception as e:
                print(f"⚠️ Aviso ao criar índice: {e}")
        
        print("✅ Índices criados com sucesso!")
        
        # ===================================================
        # 19. TRIGGERS E FUNÇÕES
        # ===================================================
        print("\n19. Criando triggers e funções...")
        
        # Função para atualizar updated_at
        cur.execute("""
            CREATE OR REPLACE FUNCTION update_updated_at_column()
            RETURNS TRIGGER AS $$
            BEGIN
                NEW.updated_at = CURRENT_TIMESTAMP;
                RETURN NEW;
            END;
            $$ language 'plpgsql';
        """)
        
        # Triggers para tabelas com updated_at
        tables_with_updated_at = [
            'usuarios', 'localizacoes', 'dispositivos', 'alimentadores',
            'dataloggers', 'sensores', 'config_alimentadores', 
            'calibracao_alimentadores', 'limites_temperatura'
        ]
        
        for table in tables_with_updated_at:
            try:
                cur.execute(f"DROP TRIGGER IF EXISTS update_{table}_updated_at ON {table}")
                cur.execute(f"""
                    CREATE TRIGGER update_{table}_updated_at
                    BEFORE UPDATE ON {table}
                    FOR EACH ROW
                    EXECUTE FUNCTION update_updated_at_column();
                """)
                print(f"✅ Trigger para tabela '{table}' criada com sucesso!")
            except Exception as e:
                print(f"⚠️ Aviso ao criar trigger para '{table}': {e}")
        
        # Função para atualizar ultima_comunicacao automaticamente
        cur.execute("""
            CREATE OR REPLACE FUNCTION update_ultima_comunicacao()
            RETURNS TRIGGER AS $$
            BEGIN
                NEW.ultima_comunicacao = CURRENT_TIMESTAMP;
                NEW.online = true;
                RETURN NEW;
            END;
            $$ language 'plpgsql';
        """)
        
        # Trigger para dispositivos
        cur.execute("DROP TRIGGER IF EXISTS update_dispositivo_comunicacao ON dispositivos")
        cur.execute("""
            CREATE TRIGGER update_dispositivo_comunicacao
            BEFORE UPDATE OF online ON dispositivos
            FOR EACH ROW
            WHEN (NEW.online = true AND OLD.online = false)
            EXECUTE FUNCTION update_ultima_comunicacao();
        """)
        
        print("✅ Triggers criadas com sucesso!")
        
        # Commit final
        conn.commit()
        
        print("\n" + "="*60)
        print("✅ TODAS AS TABELAS, ÍNDICES E TRIGGERS FORAM CRIADAS COM SUCESSO!")
        print("="*60)
        
        return True
        
    except psycopg2.Error as e:
        print(f"\n❌ ERRO ao criar tabelas: {e}")
        if conn:
            conn.rollback()
        return False
        
    finally:
        if conn:
            cur.close()
            conn.close()
            print("\n📊 Conexão com o banco de dados encerrada.")

def insert_admin_user():
    """Insere o usuário administrador padrão e localização principal"""
    
    conn = None
    try:
        print("\n" + "="*60)
        print("INSERINDO USUÁRIO ADMINISTRADOR PADRÃO")
        print("="*60)
        
        conn = psycopg2.connect(**DB_CONFIG)
        cur = conn.cursor()
        
        # Verificar se o usuário admin já existe
        cur.execute("SELECT id FROM usuarios WHERE email = 'admin@englife.com'")
        if cur.fetchone():
            print("⚠️ Usuário admin@englife.com já existe. Pulando inserção.")
            return True
        
        # Gerar hash da senha
        senha_hash, salt = hash_password("449140")
        
        # Inserir usuário administrador
        cur.execute("""
            INSERT INTO usuarios (nome, email, senha_hash, salt, tipo, ativo)
            VALUES (%s, %s, %s, %s, %s, %s)
            RETURNING id
        """, ('Administrador', 'admin@englife.com', senha_hash, salt, 'admin', True))
        
        admin_id = cur.fetchone()[0]
        print(f"✅ Usuário administrador inserido com ID: {admin_id}")
        
        # Inserir uma localização padrão
        cur.execute("""
            INSERT INTO localizacoes (nome, descricao, tipo)
            VALUES (%s, %s, %s)
            ON CONFLICT (nome) DO NOTHING
            RETURNING id
        """, ('Localização Principal', 'Localização padrão do sistema', 'estufa'))
        
        result = cur.fetchone()
        if result:
            localizacao_id = result[0]
            print(f"✅ Localização principal criada com ID: {localizacao_id}")
            
            # Associar admin à localização
            cur.execute("""
                INSERT INTO usuario_localizacao (usuario_id, localizacao_id)
                VALUES (%s, %s)
                ON CONFLICT (usuario_id, localizacao_id) DO NOTHING
            """, (admin_id, localizacao_id))
            print("✅ Admin associado à localização principal")
            
            # Criar limites de temperatura padrão
            limites_padrao = [
                ('agua', 30.0, 20.0),
                ('estufa', 35.0, 25.0),
                ('externa', 40.0, 15.0),
                ('solo', 30.0, 18.0),
                ('ar', 28.0, 22.0)
            ]
            
            for tipo_sensor, maximo, minimo in limites_padrao:
                cur.execute("""
                    INSERT INTO limites_temperatura (localizacao_id, tipo_sensor, maximo, minimo)
                    VALUES (%s, %s, %s, %s)
                    ON CONFLICT (localizacao_id, tipo_sensor) DO NOTHING
                """, (localizacao_id, tipo_sensor, maximo, minimo))
            
            print("✅ Limites de temperatura padrão criados")
        
        conn.commit()
        
        print("\n" + "="*60)
        print("✅ CONFIGURAÇÃO INICIAL CONCLUÍDA!")
        print("="*60)
        print(f"   Email: admin@englife.com")
        print(f"   Senha: 449140")
        print(f"   Localização padrão: 'Localização Principal'")
        
        return True
        
    except psycopg2.Error as e:
        print(f"\n❌ ERRO ao inserir usuário administrador: {e}")
        if conn:
            conn.rollback()
        return False
        
    finally:
        if conn:
            cur.close()
            conn.close()

def show_database_summary():
    """Mostra um resumo do banco de dados criado"""
    
    conn = None
    try:
        print("\n" + "="*60)
        print("RESUMO DO BANCO DE DADOS")
        print("="*60)
        
        conn = psycopg2.connect(**DB_CONFIG)
        cur = conn.cursor()
        
        # Contar registros em cada tabela
        tables = [
            'usuarios', 'localizacoes', 'usuario_localizacao', 
            'dispositivos', 'alimentadores', 'dataloggers',
            'sensores', 'leituras_sensores', 'historico_alimentacao',
            'config_alimentadores', 'calibracao_alimentadores',
            'limites_temperatura', 'alertas', 'alimentador_datalogger', 
            'comandos_pendentes', 'logs_sistema', 'historico_status'
        ]
        
        print("\n📊 Quantidade de registros por tabela:")
        print("-" * 40)
        
        for table in tables:
            try:
                cur.execute(f"SELECT COUNT(*) FROM {table}")
                count = cur.fetchone()[0]
                print(f"{table:25} | {count:5} registros")
            except Exception as e:
                print(f"{table:25} | (tabela não encontrada)")
        
        print("\n👤 Usuários cadastrados:")
        print("-" * 40)
        cur.execute("SELECT nome, email, tipo, ativo FROM usuarios ORDER BY tipo, nome")
        for nome, email, tipo, ativo in cur.fetchall():
            status = "✅ Ativo" if ativo else "❌ Inativo"
            print(f"• {nome:20} | {email:25} | {tipo:10} | {status}")
        
        print("\n📍 Localizações cadastradas:")
        print("-" * 40)
        cur.execute("SELECT nome, tipo, descricao FROM localizacoes ORDER BY nome")
        for nome, tipo, desc in cur.fetchall():
            print(f"• {nome:20} | {tipo:12} | {desc[:30] if desc else 'Sem descrição'}")
        
        cur.close()
        
    except psycopg2.Error as e:
        print(f"\n❌ ERRO ao gerar resumo: {e}")
        
    finally:
        if conn:
            conn.close()

def main():
    """Função principal"""
    
    print("="*60)
    print("CRIAÇÃO DO BANCO DE DADOS ENGLIFE")
    print("="*60)
    print(f"Host: {DB_CONFIG['host']}")
    print(f"Banco: {DB_CONFIG['database']}")
    print(f"Usuário: {DB_CONFIG['user']}")
    print("="*60)
    
    try:
        # 1. Criar todas as tabelas
        if not create_tables():
            print("\n❌ Falha ao criar tabelas. Encerrando.")
            return
        
        # 2. Inserir usuário administrador e configurações básicas
        insert_admin_user()
        
        # 3. Mostrar resumo do banco
        show_database_summary()
        
        print("\n" + "="*60)
        print("✅ CONFIGURAÇÃO DO BANCO DE DADOS CONCLUÍDA!")
        print("="*60)
        print("\n📋 Credenciais para login:")
        print("   Administrador: admin@englife.com / 449140")
        print("\n🔧 Próximos passos:")
        print("   1. Execute a API: python app.py")
        print("   2. Cadastre os dataloggers e alimentadores via interface web")
        print("   3. Configure o ESP32 com o código fornecido")
        print("   4. Acesse: http://localhost:5000")
        print("="*60)
        
    except KeyboardInterrupt:
        print("\n\n⏹️ Operação interrompida pelo usuário.")
    except Exception as e:
        print(f"\n❌ Erro inesperado: {e}")

if __name__ == "__main__":
    main()